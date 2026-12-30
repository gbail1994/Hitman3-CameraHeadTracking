// HeadTrack: turns 47's neck and head to follow the camera. F6 toggles it.
#include <Windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "IPluginInterface.h"
#include "Logging.h"
#include "Globals.h"
#include "Glacier/ZEntity.h"
#include "Glacier/ZPhysics.h"
#include "Glacier/ZMorpheme.h"
#include "Glacier/ZHitman5.h"
#include "Glacier/ZGameTime.h"
#include "Glacier/SGameUpdateEvent.h"
#include "Glacier/ZGameLoopManager.h"
#include "Glacier/ZSpatialEntity.h"
#include "Glacier/ZRender.h"
#include "Glacier/ZCameraEntity.h"
#include "Functions.h"

struct PoseRotation { float x, y, z, w; };

static PoseRotation CombineRotations(const PoseRotation& a, const PoseRotation& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z
    };
}

static bool ReadSafe(uintptr_t p_Address, void* p_Out, size_t p_Size) {
    SIZE_T s_Done = 0;
    return p_Address > 0x10000 &&
        ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(p_Address), p_Out, p_Size, &s_Done) &&
        s_Done == p_Size;
}

class HeadProbe : public IPluginInterface {
public:
    void OnEngineInitialized() override {
        Register();
        // The game announces entering and leaving cover as "pins". Listen for them.
        Hooks::SignalOutputPin->AddDetour(this, &HeadProbe::OnOutputPin);
        Hooks::SignalInputPin->AddDetour(this, &HeadProbe::OnInputPin);
    }
    ~HeadProbe() override { Unregister(); }

    void OnDrawMenu() override {
        if (ImGui::Button("HEAD TRACK")) m_Show = !m_Show;
    }

    void OnDrawUI(bool p_HasFocus) override {
        const bool s_Down = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
        if (s_Down && !m_WasDown) m_Enabled = !m_Enabled;
        m_WasDown = s_Down;

        if (!p_HasFocus || !m_Show) return;

        if (ImGui::Begin("Head tracking", &m_Show, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Checkbox("Enabled (F6)", &m_Enabled);
            ImGui::SliderFloat("Max turn", &m_MaxYaw, 30.f, 90.f, "%.0f");
            ImGui::SliderFloat("Max tilt", &m_MaxPitch, 0.f, 45.f, "%.0f");
            ImGui::SliderFloat("Hold side past", &m_HoldSide, 90.f, 175.f, "%.0f");
            ImGui::SliderFloat("Tilt offset", &m_PitchOffset, -30.f, 30.f, "%.0f");
            ImGui::SliderFloat("Speed", &m_Speed, 2.f, 20.f, "%.0f");
            ImGui::Checkbox("Invert left/right", &m_InvertYaw);
            ImGui::Checkbox("Invert up/down", &m_InvertPitch);
            ImGui::Text("Camera: turn %.0f, tilt %.0f", m_CameraYaw, m_CameraPitch);
            ImGui::Text("%s", m_Status);

        }
        ImGui::End();
    }

private:
    struct Bone {
        int index;
        uintptr_t lastAddress;
        PoseRotation base, lastWritten;
    };

    // Pin IDs from the SDK's Pins.h.
    void CheckCoverPin(uint32_t p_PinId) {
        switch (p_PinId) {
            case 1487201008u: // OnHeroEnterCover
            case 1496738344u: // HitmanInCoverBegin
                m_InCover = true;
                break;
            case 1515904216u: // OnHeroLeaveCover
            case 677263008u:  // HitmanInCoverEnd
                m_InCover = false;
                break;
        }
    }

    DECLARE_PLUGIN_DETOUR(HeadProbe, bool, OnOutputPin, ZEntityRef, uint32_t, const ZObjectRef&);
    DECLARE_PLUGIN_DETOUR(HeadProbe, bool, OnInputPin, ZEntityRef, uint32_t, const ZObjectRef&);

    void Register() {
        if (m_Registered || !Globals::GameLoopManager) return;
        const ZMemberDelegate<HeadProbe, void(const SGameUpdateEvent&)> s_Delegate(this, &HeadProbe::OnFrameUpdate);
        Globals::GameLoopManager->RegisterFrameUpdate(s_Delegate, 50, EUpdateMode::eUpdatePlayMode);
        m_Registered = true;
    }

    void Unregister() {
        if (!m_Registered) return;
        const ZMemberDelegate<HeadProbe, void(const SGameUpdateEvent&)> s_Delegate(this, &HeadProbe::OnFrameUpdate);
        Globals::GameLoopManager->UnregisterFrameUpdate(s_Delegate, 50, EUpdateMode::eUpdatePlayMode);
        m_Registered = false;
    }

    // Camera direction relative to 47's body, in degrees. Positive = his right / up.
    bool CameraAngles(const ZEntityRef& p_Player) {
        if (!Globals::CameraManager) return false;

        TEntityRef<IRenderDestinationEntity> s_Destination;
        Functions::ZCameraManager_GetActiveRenderDestinationEntity->Call(Globals::CameraManager, &s_Destination);
        if (!s_Destination.m_pInterfaceRef) return false;

        auto* s_Source = s_Destination.m_pInterfaceRef->GetSource();
        if (!s_Source) return false;

        auto* s_Camera = s_Source->QueryInterface<ZCameraEntity>();
        auto* s_Body = p_Player.QueryInterface<ZSpatialEntity>();
        if (!s_Camera || !s_Body) return false;

        const SMatrix s_View = s_Camera->GetObjectToWorldMatrix();
        const SMatrix s_World = s_Body->GetObjectToWorldMatrix();

        // Cameras look down their negative Z axis. The world is Z-up and 47 faces along his negative Y axis.
        const float x = -s_View.ZAxis.x, y = -s_View.ZAxis.y, z = -s_View.ZAxis.z;
        const float s_Forward = -(x * s_World.YAxis.x + y * s_World.YAxis.y + z * s_World.YAxis.z);
        const float s_Right = -(x * s_World.XAxis.x + y * s_World.XAxis.y + z * s_World.XAxis.z);

        m_CameraYaw = std::atan2(s_Right, s_Forward) * 180.f / 3.14159265f;
        m_CameraPitch = std::asin(std::clamp(z, -1.f, 1.f)) * 180.f / 3.14159265f;
        return true;
    }

    void OnFrameUpdate(const SGameUpdateEvent&) {
        const auto s_Now = std::chrono::steady_clock::now();
        const float s_Delta = std::min(std::chrono::duration<float>(s_Now - m_LastTime).count(), 0.1f);
        m_LastTime = s_Now;

        const auto s_Player = SDK()->GetLocalPlayer();
        if (!s_Player || !s_Player.m_pInterfaceRef->m_pMorphemeEntity) { m_Status = "No player"; return; }

        // A new level or loaded save gives a new player object, so forget the old cover state.
        if (s_Player.m_pInterfaceRef != m_LastPlayer) {
            m_LastPlayer = s_Player.m_pInterfaceRef;
            m_InCover = false;
        }
        const bool s_Active = m_Enabled && !m_InCover;

        float s_Yaw = 0.f, s_Pitch = 0.f;
        const bool s_HaveCamera = CameraAngles(s_Player.m_entityRef);

        if (s_Active && s_HaveCamera) {
            float s_Turn = m_InvertYaw ? -m_CameraYaw : m_CameraYaw;

            // With the camera in front of him, stay on the side he was already looking to.
            if (std::fabs(s_Turn) > m_HoldSide && std::fabs(m_Yaw) > 1.f)
                s_Turn = std::copysign(std::fabs(s_Turn), m_Yaw);

            s_Yaw = std::clamp(s_Turn, -m_MaxYaw, m_MaxYaw);
            const float s_Raw = (m_InvertPitch ? -m_CameraPitch : m_CameraPitch) + m_PitchOffset;
            s_Pitch = std::clamp(s_Raw, -m_MaxPitch, m_MaxPitch);
        }

        const float s_Blend = 1.f - std::exp(-s_Delta * m_Speed);
        m_Yaw += (s_Yaw - m_Yaw) * s_Blend;
        m_Pitch += (s_Pitch - m_Pitch) * s_Blend;
        m_Weight += ((s_Active ? 1.f : 0.f) - m_Weight) * s_Blend;

        // Once fully eased out, stop touching the pose.
        if (!s_Active && m_Weight < 0.01f) { m_Status = m_Enabled ? "Paused (cover)" : "Off"; return; }

        auto* s_Morpheme = static_cast<ZMorphemeEntity*>(s_Player.m_pInterfaceRef->m_pMorphemeEntity.m_pInterfaceRef);
        const auto s_Network = reinterpret_cast<uintptr_t>(s_Morpheme->m_pMorphemeNetworkInstance);

        uintptr_t s_Output = 0, s_Pose = 0;
        if (!ReadSafe(s_Network + 0x18, &s_Output, 8) || !ReadSafe(s_Output + 0x110, &s_Pose, 8)) {
            m_Status = "Pose pointer not readable";
            return;
        }

        // The game stores each rotation inverted. The parent chain of the neck is 0-1-2-3-4-9.
        PoseRotation s_Parent{ 0.f, 0.f, 0.f, 1.f };
        for (const int i : { 0, 1, 2, 3, 4, 9 }) {
            PoseRotation s_Stored{};
            if (!ReadSafe(s_Pose + static_cast<uintptr_t>(i) * 32, &s_Stored, sizeof(s_Stored))) return;
            s_Parent = CombineRotations(s_Parent, Inverted(s_Stored));
        }

        // Where the animation itself points his head, e.g. about 22 degrees down when crouched.
        if (!ReadBase(s_Pose, m_Neck) || !ReadBase(s_Pose, m_Head)) return;
        const PoseRotation s_Head = CombineRotations(
            CombineRotations(s_Parent, Inverted(m_Neck.base)), Inverted(m_Head.base));
        const float s_Up = 2.f * (s_Head.y * s_Head.z + s_Head.w * s_Head.x);
        const float s_Gaze = std::asin(std::clamp(s_Up, -1.f, 1.f)) * 180.f / 3.14159265f;

        // Cancel that out so level camera means level head.
        const float s_Tilt = m_Pitch - m_Weight * std::clamp(s_Gaze, -45.f, 45.f);
        const PoseRotation s_NeckLook = Look(m_Yaw * 0.4f, s_Tilt * 0.4f);
        const PoseRotation s_FullLook = Look(m_Yaw, s_Tilt);

        if (!Turn(s_Pose, m_Neck, s_Parent, s_NeckLook)) return;

        // The head gets whatever the neck didn't already do.
        Turn(s_Pose, m_Head, CombineRotations(s_Parent, Inverted(m_Neck.base)),
            CombineRotations(Inverted(s_NeckLook), s_FullLook));
        m_Status = s_HaveCamera ? "Tracking" : "No camera found";
    }

    static PoseRotation Inverted(const PoseRotation& q) { return { -q.x, -q.y, -q.z, q.w }; }

    // Rotation relative to 47's body: tilt about his side axis, then turn about the vertical.
    static PoseRotation Look(float p_Yaw, float p_Pitch) {
        const float s_HalfYaw = -p_Yaw * 3.14159265f / 360.f;
        const float s_HalfPitch = -p_Pitch * 3.14159265f / 360.f;
        return CombineRotations(
            { 0.f, 0.f, std::sin(s_HalfYaw), std::cos(s_HalfYaw) },
            { std::sin(s_HalfPitch), 0.f, 0.f, std::cos(s_HalfPitch) });
    }

    // Fetches the bone's rotation as the game animated it, without our change.
    bool ReadBase(uintptr_t p_Pose, Bone& p_Bone) {
        const uintptr_t s_Address = p_Pose + static_cast<uintptr_t>(p_Bone.index) * 32;
        PoseRotation s_Current{};
        if (!ReadSafe(s_Address, &s_Current, sizeof(s_Current))) return false;

        const float s_Length = s_Current.x * s_Current.x + s_Current.y * s_Current.y +
            s_Current.z * s_Current.z + s_Current.w * s_Current.w;
        if (!(std::fabs(s_Length - 1.f) < 0.01f)) return false;

        // If our last write is still there, rotate from the original again so it doesn't spin.
        if (s_Address != p_Bone.lastAddress ||
            std::memcmp(&s_Current, &p_Bone.lastWritten, sizeof(PoseRotation)) != 0)
            p_Bone.base = s_Current;
        return true;
    }

    bool Turn(uintptr_t p_Pose, Bone& p_Bone, const PoseRotation& p_Parent, const PoseRotation& p_Look) {
        if (!ReadBase(p_Pose, p_Bone)) return false;
        const uintptr_t s_Address = p_Pose + static_cast<uintptr_t>(p_Bone.index) * 32;

        // Convert the body-relative rotation into this bone's parent space.
        const PoseRotation s_Local =
            CombineRotations(CombineRotations(Inverted(p_Parent), Inverted(p_Look)), p_Parent);
        const PoseRotation s_New = CombineRotations(p_Bone.base, s_Local);

        SIZE_T s_Done = 0;
        WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(s_Address), &s_New, sizeof(s_New), &s_Done);
        p_Bone.lastAddress = s_Address;
        p_Bone.lastWritten = s_New;
        return true;
    }

    std::atomic<bool> m_InCover{ false };
    const void* m_LastPlayer = nullptr;
    Bone m_Neck{ 10, 0, {}, {} };
    Bone m_Head{ 11, 0, {}, {} };
    bool m_Show = true;
    bool m_Enabled = true;
    bool m_WasDown = false;
    bool m_Registered = false;
    bool m_InvertYaw = false;
    bool m_InvertPitch = false;
    float m_MaxYaw = 70.f;
    float m_MaxPitch = 40.f;
    float m_HoldSide = 135.f;
    float m_PitchOffset = 0.f;
    float m_Speed = 7.f;
    float m_Yaw = 0.f, m_Pitch = 0.f;
    float m_Weight = 0.f;
    float m_CameraYaw = 0.f, m_CameraPitch = 0.f;
    const char* m_Status = "Waiting";
    std::chrono::steady_clock::time_point m_LastTime = std::chrono::steady_clock::now();
};

DEFINE_PLUGIN_DETOUR(HeadProbe, bool, OnOutputPin, ZEntityRef p_Entity, uint32_t p_PinId, const ZObjectRef& p_Data) {
    CheckCoverPin(p_PinId);
    return HookResult<bool>(HookAction::Continue()); // Let the game carry on as normal.
}

DEFINE_PLUGIN_DETOUR(HeadProbe, bool, OnInputPin, ZEntityRef p_Entity, uint32_t p_PinId, const ZObjectRef& p_Data) {
    CheckCoverPin(p_PinId);
    return HookResult<bool>(HookAction::Continue());
}

DECLARE_ZHM_PLUGIN(HeadProbe)
DEFINE_ZHM_PLUGIN(HeadProbe)

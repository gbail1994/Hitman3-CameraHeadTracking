# Agent 47 Head Tracking

A HITMAN 3 mod that turns 47's head to follow the camera. It switches off while he is in cover. F6 toggles it.

This is head movement in the game only. It does not use a webcam or TrackIR.

## Install

1. Install [ZHMModSDK](https://github.com/OrfeasZ/ZHMModSDK).
2. Extract the release archive into `HITMAN 3\Retail`.
3. Start the game and tick the mod in the mod list (`~` opens it).

Panel settings reset each time the game starts.

## Build

You need Visual Studio with C++, CMake and the ZHMModSDK DevPkg.

    cmake -S . -B build -DZHM_SDK=<path to DevPkg-ZHMModSDK>
    cmake --build build --config Release

Rename `build\Release\HeadProbe.dll` to `HeadTracking.dll`.

## License

GPL v3. See `LICENSE`.

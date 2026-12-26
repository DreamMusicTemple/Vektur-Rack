# Vektur Rack

A modular virtual studio for iPad and iPhone. It has a tested audio engine, a routing
graph, 55 devices, 149 factory presets, a song timeline, project saving and a browser version you can play. The iPad app is a plain test screen for now; it and the AUv3 plug-in run in the iPad simulator but not yet on a real device.

## Layout

| Folder | Contents |
| --- | --- |
| `core/include/vektur` | Public headers. `Device.h` is the device contract; `vektur.h` is the C interface used by Swift |
| `core/src` | Rack model, graph compiler, renderer, engine |
| `core/devices` | Devices, grouped by kind. `Dsp.h` holds the shared building blocks |
| `tests` | Engine tests, device tests, real-time safety test, C interface test |
| `tools` | Demo renderer and benchmark |
| `web` | Browser rack: the same engine compiled to WebAssembly |
| `apple` | iOS app and AUv3 shells (XcodeGen project) |

## Build and test the core (Linux or macOS)

    cmake -S . -B build && cmake --build build
    ctest --test-dir build --output-on-failure
    build/demo demo.wav
    build/demo2 demo2.wav
    build/bench

Add `-DVEKTUR_SANITIZE=address,undefined` or `-DVEKTUR_SANITIZE=thread` for checked builds.

`build/device_tests inst.vortex` sweeps one device. `build/device_tests --quick` skips the two long sweeps.

## Build the browser rack

    pip install ziglang
    web/build.sh
    cd web/dist && python3 -m http.server

## Build the iOS app (Mac with Xcode)

    brew install xcodegen
    cd apple && xcodegen && open VekturRack.xcodeproj

Set your team. The app identifier is `APP_ID` in `project.yml`. Pushing to GitHub also runs
`.github/workflows/ci.yml`, which archives the app and tests it in an iPad simulator.

## Engine rules

- `render()` never allocates, locks or waits.
- Every method in `Engine.h` states which thread may call it.
- Call `pump()` about 60 times a second. It publishes queued edits and frees old graphs.
- Edits made during a fade are merged and published when the fade ends (8 ms by default).
- Device type, parameter and port IDs are permanent. Never renumber them.
- One cable per socket. The cable that closes a loop is delayed by exactly 64 samples.

## Add a device

Write a `Processor`, describe it in a `DeviceDesc`, and register both. See `Gain` in
`core/devices/UtilityDevices.cpp`. Handle partial blocks through `ctx.offset` and `ctx.frames`.
`device_tests` then checks it automatically: output is stable and independent of buffer size, players leave
no stuck notes, and every control changes the output. Give a device `sections = 2` when it has halves that
must run independently, as AUDIO BAY does.

To put the app on an iPad through TestFlight, follow [docs/APPLE-SETUP.md](docs/APPLE-SETUP.md).

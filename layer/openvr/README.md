# bhaptics OpenVR haptics shim (PoC)

**STATUS: EXPERIMENTAL.** This is an API shim, not a SteamVR driver. It is
opt-in and mainly useful for **unmodded OpenVR games**; games with native
bHaptics support (including Dungeons of Eternity) should keep using their own
SDK integration.

## What it is

A drop-in `openvr_api.dll` / `libopenvr_api.so` replacement that forwards every
OpenVR call to the real runtime and wraps two haptic entry points:

- `IVRSystem::TriggerHapticPulse`
- `IVRInput::TriggerHapticVibrationAction`

Each vibration is mirrored to the bhaptics-linux daemon as an OSC 1.0 packet
over UDP to `127.0.0.1:9001` (the daemon's existing OSC bridge):

```
/vest/tap  <side: "left"|"right"|"both">  <amp: float 0..1>  <ms: int32>
```

The original OpenVR call is always made first. A missing daemon, failed UDP
send, or unsupported interface version can never change the game's behaviour.

## Build & test

```sh
make                 # Linux libbhaptics_openvr.so
make test            # mock-backend harness (no daemon or headset needed)
make windows         # Windows openvr_api.dll (needs x86_64-w64-mingw32-gcc)
```

If mingw is not installed, Zig can cross-compile the DLL:

```sh
make windows WINCC="zig cc -target x86_64-windows-gnu"
```

The harness verifies both interfaces, OSC encoding, call-through and
left/right mapping against `mock_openvr.c`.

## Linux (native OpenVR apps)

Load the shim before the real `libopenvr_api.so`:

```sh
LD_PRELOAD=/path/to/libbhaptics_openvr.so ./your-openvr-game
```

The shim resolves the real library with `RTLD_NEXT` first, then
`libopenvr_api.so`. It only wraps `IVRSystem_026` and `IVRInput_011`; other
interface versions are passed through untouched.

## Windows / Proton (opt-in)

For a Windows game under Proton, install the DLL next to the game's real
OpenVR DLL and rename the real one:

```sh
./install-proton.sh "/path/to/game/DoE_Data/Plugins/x86_64/openvr_api.dll"
```

This backs up the real DLL as `openvr_api_real.dll`, drops the shim in as
`openvr_api.dll`, and prints how to undo it (`--uninstall`). Some games load
OpenVR from the SteamVR runtime instead; in that case set a per-game
`WINEDLLOVERRIDES=openvr_api=n,b` launch option and place the shim where the
game searches first.

The shim looks for the real DLL in this order:

1. `$BHAPTICS_OPENVR_REAL`
2. `openvr_api_real.dll` next to the shim
3. `openvr_api_real.dll` on the DLL search path

## Environment

| Variable | Meaning |
| --- | --- |
| `BHAPTICS_OPENVR_LOG=1` | log negotiation/OSC errors to stderr |
| `BHAPTICS_OPENVR_PORT=<port>` | daemon OSC port (default `9001`) |
| `BHAPTICS_OPENVR_REAL=<path>` | explicit real OpenVR library |
| `DISABLE_BHAPTICS_OPENVR=1` | pass through without wrapping (troubleshooting) |

## Limitations

- Targets `IVRSystem_026` + `IVRInput_011`; older/newer interface versions are
  not wrapped (logged only).
- `IVRInput` side mapping uses `ulRestrictToDevice` → origin → device. Games
  that do not restrict the vibration to a device fall back to `both`.
- A game with native bHaptics support will receive **both** its own haptics and
  the shim's mirrored taps. Use this only for games that lack support.
- This is not a SteamVR driver and does not hook apps already running outside
  the shim's process.
- Windows DLL builds need mingw or Zig; the repo's CI only runs the Linux
  harness.

## License

GPL-3.0-or-later, matching bhaptics-linux. The vendored OpenVR C API header is
BSD-3-Clause (see `vendor/openvr/NOTICE`).

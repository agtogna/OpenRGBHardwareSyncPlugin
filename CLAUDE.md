# CLAUDE.md

OpenRGB plugin (Qt, C++17) that colors RGB zones from hardware measures. License: GPL-2.0-or-later (`LICENSE`, `THIRD_PARTY.md`). Some source files start with a UTF-8 BOM: keep it as the first bytes when editing them.

## Layout

- `OpenRGBHardwareSyncPlugin.*` – plugin entry, owns `HardwareMeasure* hm` and the page; shows the "cannot load" tab with Retry when no source is available.
- `HardwareMeasure.*` – sensor sources. Windows: `InitEndpoint` (WinHTTP client, poll thread, `/metrics_compact` + `/metrics_layout`, fallback to `/metrics`). Optional LHWM fallback (`InitLHWM`, only with `HWSYNC_LHWM`). Linux: lm-sensors (`HWSYNC_LMSENSORS`), `/proc`, NVIDIA, load averages.
- `MetricsParser.h`, `CompactFrame.h` – header-only, no Qt/Windows; unit tested.
- `MeasureEntry.*` – one tab: measure thread (`Tick`), LED thread (`UpdateLEDsThread`), profile `ToJson`/`FromJson`.
- `MeasureColor.*` – value to color mapping. `ControllerZone*` – zones, `matches()` finds a saved zone again.
- `HardwareSyncMainPage.*` – tabs, live readings, sensor source settings (Windows).
- `OpenRGB/` is a git submodule; `dependencies/` is vendored third-party code. Do not edit either.

## Conventions that matter

- **No data is NaN, never 0.** `GetMeasure()` returns `NaN` when a sensor is gone, unreadable or stale. Display with `FormatMeasure()` ("n/a"); `MeasureColor::GetColor` holds the last color on non-finite values.
- **Sensors have stable `Identifier`s** (`HardwareFeature::Identifier`), saved as `hardware_identifier` in profiles. Look sensors up with `HardwareMeasure::FindFeature`. Profiles without an identifier fall back to the saved combo indices. Never save an empty identifier.
- **Metrics schema:** only `freenode_schema_version 2` is accepted (`SUPPORTED_SCHEMA_VERSION`). The contract is in `../fancontrolPromServer/METRICS_SCHEMA.md`; endpoint port 9117, sensors keyed by `chip` + `sensor` labels, `/metrics_layout` keys carry a display `label` label that is not part of the sensor key. A layout is checked with `LayoutId(lines) == id` when it is stored, not on every join.
- **Threads:** `HardwareList` is not locked; `Retry()` and init run on the UI thread only. Park LED threads before a rescan frees controllers.
- **Upstream sync:** keep diffs against upstream small. Third-party sources are switched with qmake `CONFIG` flags and `#ifdef`s, not deleted (see below).

## Build options (qmake CONFIG)

| Flag | Default | Effect |
|---|---|---|
| `with_lhwm` | off | Windows: LibreHardwareMonitor fallback (`HWSYNC_LHWM`, links `dependencies/lhwm-cpp-wrapper`, needs C++/CLI, `-EHa`, `mscoree.lib` from the NETFX SDK). |
| `no_lmsensors` | lm-sensors on | Linux: build without `libsensors-cpp` (`HWSYNC_LMSENSORS` off). |

Both Windows configurations (default and `CONFIG+=with_lhwm`) must compile before a change is done. Linux builds are not available in the usual dev environment; guard changes with care.

## Build and test (Windows)

- Toolchain: MSVC Build Tools 2022 and Qt 6.8.3 `msvc2022_64`, to match the OpenRGB release in use (a Qt 6.12 build will not load in it). Run from a `vcvars64.bat` shell with `vswhere` on PATH; for `with_lhwm` also add `Windows Kits\NETFXSDK\4.8.1\Lib\um\x64` to `LIB`.
- Out-of-tree: `qmake ..\openRGBHWPlugin\OpenRGBHardwareSyncPlugin.pro -spec win32-msvc CONFIG+=release` in a sibling build dir, then `nmake -f Makefile.Release`. The Qt build is slow (about a minute per file): run it in a visible terminal and log to a file instead of streaming output. `qmake` leaves an untracked `OpenRGBHardwareSyncPlugin.json` in the repo.
- Parser test (no Qt): `cl /nologo /EHsc /std:c++17 /I. tests\metrics_parser_test.cpp` and run it; it prints `all passed`.
- Do not copy the DLL into `C:\Program Files\OpenRGB\plugins` (needs admin, and OpenRGB must be closed) without asking.

## Git

Conventional Commits (`type(scope): summary`). Commit only when asked. `master` mirrors `upstream/master`; work happens on feature branches.

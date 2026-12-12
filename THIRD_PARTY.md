# Licensing

This plugin is licensed under the **GNU General Public License, version 2 or (at your option) any later
version** (`GPL-2.0-or-later`). The full text of version 2 is in [`LICENSE`](LICENSE). The plugin entry point files carry an
`SPDX-License-Identifier: GPL-2.0-or-later` line.

## Third-party components

| Component | Where | License | Notes |
|-----------|-------|---------|-------|
| OpenRGB | `OpenRGB/` (git submodule) | GPL-2.0 | The plugin builds against and links OpenRGB; this is why the plugin must stay GPL-compatible. |
| nlohmann/json | included through OpenRGB | MIT | Header-only JSON library. |
| sensors-c++ (libsensors-cpp) | `dependencies/libsensors-cpp/` | LGPL-2.1-or-later | By Steven Franzen. Linux only, built by default; left out with `CONFIG+=no_lmsensors`. License text is in each source header. Compatible with GPL-2.0-or-later. |
| lhwm-cpp-wrapper | `dependencies/lhwm-cpp-wrapper/` | **not stated** | Windows only, **not built by default**: used only with `CONFIG+=with_lhwm`. Header and prebuilt binaries; wraps LibreHardwareMonitor (MPL-2.0). The wrapper's own license has not been verified: confirm it with its upstream before building with `with_lhwm` or redistributing the binaries. |
| Qt 6 | system | LGPL-3.0 / GPL | Linked dynamically. |

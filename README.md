# <img src="OpenRGBHardwareSyncPlugin.png" width="48" height="48" style="vertical-align: middle;"/> OpenRGB Hardware Sync Plugin

[![pipeline status](https://gitlab.com/OpenRGBDevelopers/OpenRGBHardwareSyncPlugin/badges/master/pipeline.svg)](https://gitlab.com/OpenRGBDevelopers/OpenRGBHardwareSyncPlugin/-/commits/master)

This is a plugin for [OpenRGB](https://gitlab.com/CalcProgrammer1/OpenRGB) that allows you sync your ARGB devices with hardware measures (CPU temperature, RAM usage, fans speed, etc...)

## Features

* View your hardware statistics on your RGB devices
* Supports multiple measurements at once
* View as either a single color or as a line graph
* Save measurements to OpenRGB profiles; sensors are saved by a stable identifier, so a profile still finds its sensor after a reboot or a device reorder
* A sensor with no data (gone, unreadable or stale) shows `n/a` and holds the last LED color instead of reading as 0
* Live readings window and a sensor source settings dialog (Windows)

## Website

* Check out our website at [openrgb.org/plugin_hardware_sync](https://openrgb.org/plugin_hardware_sync.html)
## Supported Devices

* Supports any OpenRGB device that has Direct mode

## Installation

  * Pre-built binaries are available for the following platforms:
    * Windows
    * Linux (.so, .deb, and .rpm)
  * Released versions are available to download on [OpenRGB.org](https://openrgb.org/plugin_hardware_sync.html).
  * Experimental (aka Pipeline) versions are available to download on [OpenRGB.org](https://openrgb.org/plugin_hardware_sync.html#pl).
  * The pre-built .so binaries are intended to be used with the OpenRGB AppImage builds and may not be compatible with OpenRGB installed from other sources.
  * Arch users can also install from the AUR for the [release](https://aur.archlinux.org/packages/openrgb-plugin-hardware-sync/) or [pipeline](https://aur.archlinux.org/packages/openrgb-plugin-hardware-sync-git/) version.

## Need Help?

Here is a link to find the documentation you need.

[HardwareSync Help](https://gitlab.com/OpenRGBDevelopers/OpenRGB-Wiki/-/blob/stable/Plugins/HardwareSync/HardwareSync.md)

## Sensor sources

* **Windows:** the plugin polls a Prometheus-text metrics endpoint, by default `http://127.0.0.1:9117/metrics`, served by the fancontrolPromServer exporter (FanControl plugin). Only `freenode_schema_version 2` is supported; other versions are refused with the reason shown in the plugin tab. When the exporter offers `/metrics_compact` and `/metrics_layout` the plugin polls those (values only, layout cached and checksummed) and falls back to `/metrics` otherwise. Sensors the exporter stops reporting disappear after 30 s and read `n/a` after 5 s. The URL is set in **HWSync > Sensor source settings** or as `endpoint_url` under `HardwareSync` in `OpenRGB.json`.
* **Linux:** sensors come from lm-sensors, plus RAM, CPU, NVIDIA and load averages. There is no endpoint client on Linux yet.

## Build options

Sensors come from the PromServer metrics endpoint on Windows (`endpoint_url` under `HardwareSync` in `OpenRGB.json`) and from lm-sensors on Linux. Two third-party sensor sources are optional and chosen at build time with qmake `CONFIG` flags:

| Flag | Platform | Default | Effect |
|------|----------|---------|--------|
| `with_lhwm` | Windows | **off** | Adds the LibreHardwareMonitor fallback (`dependencies/lhwm-cpp-wrapper`, needs `lhwm-wrapper.dll` next to OpenRGB) used when the endpoint is unreachable, plus its checkbox in the settings dialog. |
| `no_lmsensors` | Linux | lm-sensors **on** | Builds without `libsensors-cpp`/lm-sensors; only RAM, CPU, NVIDIA and load averages remain. |

Example: `qmake OpenRGBHardwareSyncPlugin.pro CONFIG+=with_lhwm`

A default Windows build has no LibreHardwareMonitor fallback: if the endpoint is not running the plugin tab explains why and offers Retry. The `lhwm_fallback` setting is ignored unless the plugin was built with `with_lhwm`.

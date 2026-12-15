# <img src="OpenRGBHardwareSyncPlugin.png" width="48" height="48" style="vertical-align: middle;"/> OpenRGB Hardware Sync Plugin

[![pipeline status](https://gitlab.com/OpenRGBDevelopers/OpenRGBHardwareSyncPlugin/badges/master/pipeline.svg)](https://gitlab.com/OpenRGBDevelopers/OpenRGBHardwareSyncPlugin/-/commits/master)

This is a plugin for [OpenRGB](https://gitlab.com/CalcProgrammer1/OpenRGB) that allows you sync your ARGB devices with hardware measures (CPU temperature, RAM usage, fans speed, etc...)

## Features

* Color your RGB devices from live hardware measures (temperatures, loads, fan speeds, RAM usage, etc.)
* Read sensors over HTTP from a Prometheus-text metrics endpoint (Windows, default `http://127.0.0.1:9117/metrics`), served by the [fancontrolPromServer](https://github.com/agtogna/fancontrolPromServer) exporter, a FanControl plugin that publishes every FanControl sensor
* On Linux, read sensors from lm-sensors, plus RAM, CPU, NVIDIA and load averages
* Follow several measurements at once, each on its own tab
* Show a measure as a single color or as a line graph
* Save measurements to OpenRGB profiles; sensors are saved by a stable identifier, so a profile still finds its sensor after a reboot or a device reorder
* Show `n/a` and hold the last LED color when a sensor has no data (gone, unreadable or stale), instead of reading it as 0
* Live readings window and a sensor source settings dialog (Windows)

## Original OpenRGB Website

* Check out original website at [openrgb.org/plugin_hardware_sync](https://openrgb.org/plugin_hardware_sync.html)
## Supported Devices

* Supports any OpenRGB device that has Direct mode

## Sensor sources

* **Windows:** the plugin polls a Prometheus-text metrics endpoint, by default `http://127.0.0.1:9117/metrics`, served by the [fancontrolPromServer](https://github.com/agtogna/fancontrolPromServer) exporter (FanControl plugin). Only `freenode_schema_version 2` is supported; other versions are refused with the reason shown in the plugin tab. When the exporter offers `/metrics_compact` and `/metrics_layout` the plugin polls those (values only, layout cached and checksummed) and falls back to `/metrics` otherwise. Sensors the exporter stops reporting disappear after 30 s and read `n/a` after 5 s. The URL is set in **HWSync > Sensor source settings** or as `endpoint_url` under `HardwareSync` in `OpenRGB.json`.
* **Linux:** sensors come from lm-sensors, plus RAM, CPU, NVIDIA and load averages. There is no endpoint client on Linux yet.

## Build options

Sensors come from the PromServer metrics endpoint on Windows (`endpoint_url` under `HardwareSync` in `OpenRGB.json`) and from lm-sensors on Linux. Two third-party sensor sources are optional and chosen at build time with qmake `CONFIG` flags:

| Flag | Platform | Default | Effect |
|------|----------|---------|--------|
| `with_lhwm` | Windows | **off** | Adds the LibreHardwareMonitor fallback (`dependencies/lhwm-cpp-wrapper`, needs `lhwm-wrapper.dll` next to OpenRGB) used when the endpoint is unreachable, plus its checkbox in the settings dialog. |
| `no_lmsensors` | Linux | lm-sensors **on** | Builds without `libsensors-cpp`/lm-sensors; only RAM, CPU, NVIDIA and load averages remain. |

Example: `qmake OpenRGBHardwareSyncPlugin.pro CONFIG+=with_lhwm`

A default Windows build has no LibreHardwareMonitor fallback: if the endpoint is not running the plugin tab explains why and offers Retry. The `lhwm_fallback` setting is ignored unless the plugin was built with `with_lhwm`.

## Disclaimer

**Disclaimer:** this is an independent, third-party plugin. It is not affiliated with, endorsed by or sponsored by OpenRGB or its developers. "OpenRGB" is used only to say which software the plugin works with.
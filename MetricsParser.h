#pragma once

#include <string>
#include <vector>
#include <map>
#include <set>
#include <cmath>
#include <cstdlib>

/*---------------------------------------------------------*\
| Metrics schema: fancontrolPromServer METRICS_SCHEMA.md    |
|                                                           |
| A sensor has no "id" label. It is identified by its       |
| "chip" + "sensor" labels (hwmon style), or by "device",   |
| "package" and "core" for disks and CPUs. Display names    |
| come from the join tables node_hwmon_chip_names,          |
| node_hwmon_sensor_label and node_disk_info. The data is   |
| used only if freenode_schema_version is supported.        |
\*---------------------------------------------------------*/
inline const double SUPPORTED_SCHEMA_VERSION = 2;

struct MetricSample
{
    std::string                         metric;
    std::map<std::string, std::string>  labels;
    double                              value = 0.0;
};

struct SensorSample
{
    std::string key;        /* stable identifier                */
    std::string group;      /* hardware dropdown entry          */
    std::string name;       /* feature dropdown entry           */
    double      value = 0.0;
};

inline bool EndsWith(const std::string& s, const std::string& suffix)
{
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/*---------------------------------------------------------*\
| Parse one line:  name{k="v",...} value  or  name value    |
| Returns false for comments, blanks and anything malformed |
\*---------------------------------------------------------*/
inline bool ParseMetricLine(const std::string& line, MetricSample& out)
{
    if(line.empty() || line[0] == '#')
    {
        return false;
    }

    out.labels.clear();

    size_t brace = line.find('{');
    size_t space = line.find_first_of(" \t");
    size_t i;

    if(brace == std::string::npos || (space != std::string::npos && space < brace))
    {
        if(space == std::string::npos)
        {
            return false;
        }

        out.metric = line.substr(0, space);
        i = space - 1;                          /* value follows */
    }
    else
    {
        out.metric = line.substr(0, brace);
        i = brace + 1;

        while(i < line.size() && line[i] != '}')
        {
            size_t eq = line.find('=', i);
            if(eq == std::string::npos || eq + 1 >= line.size() || line[eq + 1] != '"')
            {
                return false;
            }

            std::string key = line.substr(i, eq - i);
            std::string val;
            size_t j = eq + 2;

            while(j < line.size() && line[j] != '"')
            {
                if(line[j] == '\\' && j + 1 < line.size())
                {
                    j++;
                    val += (line[j] == 'n') ? '\n' : line[j];
                }
                else
                {
                    val += line[j];
                }
                j++;
            }

            if(j >= line.size())
            {
                return false;
            }

            out.labels[key] = val;
            i = j + 1;

            if(i < line.size() && line[i] == ',')
            {
                i++;
            }
        }

        if(i >= line.size())
        {
            return false;
        }
    }

    if(out.metric.empty())
    {
        return false;
    }

    const char* start = line.c_str() + i + 1;
    char* end = nullptr;
    out.value = std::strtod(start, &end);

    return end != start;
}

inline std::string Label(const MetricSample& s, const char* name)
{
    auto it = s.labels.find(name);
    return it == s.labels.end() ? std::string() : it->second;
}

/*---------------------------------------------------------*\
| Turn a response body into sensors.                        |
| Returns false, with a reason, when the body is not a      |
| compatible metrics document or holds no usable sensor.    |
\*---------------------------------------------------------*/
inline bool ParseSensors(const std::string& body, std::vector<SensorSample>& sensors, std::string& why)
{
    sensors.clear();

    std::vector<MetricSample> samples;

    size_t pos = 0;
    while(pos < body.size())
    {
        size_t nl = body.find('\n', pos);
        std::string line = body.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = (nl == std::string::npos) ? body.size() : nl + 1;

        if(!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }

        MetricSample s;
        if(ParseMetricLine(line, s))
        {
            samples.push_back(std::move(s));
        }
    }

    if(samples.empty())
    {
        why = "the response holds no metrics";
        return false;
    }

    /*-----------------------------------------------------*\
    | Compatibility: schema version and engine status       |
    \*-----------------------------------------------------*/
    bool have_schema = false;
    double schema    = 0.0;

    for(const MetricSample& s : samples)
    {
        if(s.metric == "freenode_schema_version")
        {
            have_schema = true;
            schema      = s.value;
        }
        else if(s.metric == "node_fancontrol_engine_found" && s.value == 0.0)
        {
            why = "the FanControl engine was not found by the exporter yet";
            return false;
        }
    }

    if(!have_schema)
    {
        why = "no freenode_schema_version metric (not a FanControl PromServer endpoint)";
        return false;
    }

    if(schema != SUPPORTED_SCHEMA_VERSION)
    {
        why = "schema version " + std::to_string((int)schema) + " is not supported (expected "
              + std::to_string((int)SUPPORTED_SCHEMA_VERSION) + ")";
        return false;
    }

    /*-----------------------------------------------------*\
    | Join tables                                           |
    \*-----------------------------------------------------*/
    std::map<std::string, std::string> chip_names;      /* chip           -> device name  */
    std::map<std::string, std::string> sensor_labels;   /* chip/sensor    -> label        */
    std::map<std::string, std::string> disk_models;     /* device         -> model        */

    for(const MetricSample& s : samples)
    {
        if(s.metric == "node_hwmon_chip_names")
        {
            chip_names[Label(s, "chip")] = Label(s, "chip_name");
        }
        else if(s.metric == "node_hwmon_sensor_label")
        {
            sensor_labels[Label(s, "chip") + "/" + Label(s, "sensor")] = Label(s, "label");
        }
        else if(s.metric == "node_disk_info")
        {
            disk_models[Label(s, "device")] = Label(s, "model");
        }
    }

    /*-----------------------------------------------------*\
    | Sensors                                               |
    \*-----------------------------------------------------*/
    static const char* CHIP_SENSOR_METRICS[] =
    {
        "node_hwmon_temp_celsius", "node_hwmon_fan_rpm", "node_hwmon_pwm", "node_hwmon_in_volts",
        "node_hwmon_power_watt",   "node_hwmon_freq_hertz", "node_ratio",   "node_other_value"
    };

    std::set<std::string> seen;

    for(const MetricSample& s : samples)
    {
        if(!std::isfinite(s.value) || EndsWith(s.metric, "_total") || s.metric.rfind("node_", 0) != 0)
        {
            continue;
        }

        SensorSample out;
        std::string type = s.metric.substr(5);
        double value     = s.value;

        /*-----------------------------------------------------*\
        | Ratios (0 to 1) are shown as percent. Test the full   |
        | metric name: the bare "node_ratio" has no "_ratio"    |
        | left once the "node_" prefix is stripped              |
        \*-----------------------------------------------------*/
        if(EndsWith(s.metric, "_ratio"))
        {
            type  = (s.metric == "node_ratio") ? std::string("percent")
                                               : type.substr(0, type.size() - 6) + "_percent";
            value = value * 100.0;
        }

        bool matched = false;

        for(const char* m : CHIP_SENSOR_METRICS)
        {
            if(s.metric == m && s.labels.count("chip") && s.labels.count("sensor"))
            {
                const std::string chip   = Label(s, "chip");
                const std::string sensor = Label(s, "sensor");

                auto cn = chip_names.find(chip);
                auto sl = sensor_labels.find(chip + "/" + sensor);

                out.group = (cn != chip_names.end() && !cn->second.empty()) ? cn->second : chip;
                /* /metrics_layout keys carry the display name as a "label" label (the join tables are absent there) */
                const std::string inline_label = Label(s, "label");

                out.name  = (!inline_label.empty() ? inline_label
                             : (sl != sensor_labels.end() && !sl->second.empty()) ? sl->second : sensor) + " (" + type + ")";
                matched   = true;
                break;
            }
        }

        if(!matched && s.labels.count("package") && (s.metric.rfind("node_cpu_", 0) == 0))
        {
            out.group = "CPU";
            out.name  = "Package " + Label(s, "package");
            if(s.labels.count("core"))
            {
                out.name += " core " + Label(s, "core");
            }
            out.name += " (" + type + ")";
            matched   = true;
        }

        if(!matched && s.labels.count("device") && s.metric.rfind("node_disk_", 0) == 0 && s.metric != "node_disk_info")
        {
            const std::string device = Label(s, "device");
            auto dm = disk_models.find(device);

            out.group = (dm != disk_models.end() && !dm->second.empty()) ? dm->second : device;
            out.name  = device + " (" + type + ")";
            matched   = true;
        }

        if(!matched && s.labels.empty() && s.metric.rfind("node_memory_", 0) == 0)
        {
            out.group = "Memory";
            out.name  = type;
            matched   = true;
        }

        if(!matched)
        {
            continue;       /* status, join tables, counters and anything unknown */
        }

        /*-------------------------------------------------*\
        | Stable identifier: metric{label=value,...}        |
        \*-------------------------------------------------*/
        out.key = s.metric + "{";
        for(const auto& kv : s.labels)
        {
            if(kv.first == "label")
            {
                continue;       /* display name only: a rename must not change the id */
            }
            out.key += kv.first + "=" + kv.second + ",";
        }
        out.key += "}";

        if(!seen.insert(out.key).second)
        {
            continue;
        }

        out.value = value;
        sensors.push_back(std::move(out));
    }

    if(sensors.empty())
    {
        why = "the endpoint exports no usable sensors";
        return false;
    }

    return true;
}

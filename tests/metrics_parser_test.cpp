// Standalone test for MetricsParser.h (no Qt, no Windows).
// Build (MSVC):  cl /std:c++17 /EHsc /I.. metrics_parser_test.cpp
// Build (gcc):   g++ -std=c++17 -I.. metrics_parser_test.cpp -o metrics_parser_test
#include <cstdio>
#include "MetricsParser.h"

static int failures = 0;

#define CHECK(cond)                                                    \
    do { if(!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while(0)

static const SensorSample* Find(const std::vector<SensorSample>& v, const std::string& key_part)
{
    for(const SensorSample& s : v)
    {
        if(s.key.find(key_part) != std::string::npos) return &s;
    }
    return nullptr;
}

int main()
{
    std::vector<SensorSample> sensors;
    std::string why;

    // 1. Good body: temp sensor + ratio sensor + duplicate line.
    const std::string good =
        "freenode_schema_version 1\n"
        "node_hwmon_chip_names{chip=\"c0\",chip_name=\"CPU\"} 1\n"
        "node_hwmon_sensor_label{chip=\"c0\",sensor=\"t1\",label=\"Core\"} 1\n"
        "node_hwmon_temp_celsius{chip=\"c0\",sensor=\"t1\"} 55.5\n"
        "node_hwmon_temp_celsius{chip=\"c0\",sensor=\"t1\"} 99\n"
        "node_ratio{chip=\"c0\",sensor=\"load\"} 0.5\n";

    CHECK(ParseSensors(good, sensors, why));
    CHECK(sensors.size() == 2);                         // duplicate key dropped
    const SensorSample* t = Find(sensors, "node_hwmon_temp_celsius");
    CHECK(t && t->value == 55.5);                       // first one wins
    CHECK(t && t->group == "CPU");
    CHECK(t && t->name == "Core (hwmon_temp_celsius)");
    const SensorSample* r = Find(sensors, "node_ratio");
    CHECK(r && r->value == 50.0);                       // ratio shown as percent

    // 2. Unsupported schema version.
    CHECK(!ParseSensors("freenode_schema_version 2\nnode_hwmon_temp_celsius{chip=\"a\",sensor=\"b\"} 1\n", sensors, why));
    CHECK(why.find("not supported") != std::string::npos);

    // 3. Engine not found.
    CHECK(!ParseSensors("freenode_schema_version 1\nnode_fancontrol_engine_found 0\n", sensors, why));
    CHECK(why.find("engine") != std::string::npos);

    // 4. Missing schema metric.
    CHECK(!ParseSensors("node_hwmon_temp_celsius{chip=\"a\",sensor=\"b\"} 1\n", sensors, why));

    // 5. Empty / garbage body.
    CHECK(!ParseSensors("", sensors, why));
    CHECK(!ParseSensors("# only a comment\n", sensors, why));

    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

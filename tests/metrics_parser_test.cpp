// Standalone test for MetricsParser.h (no Qt, no Windows).
// Build (MSVC):  cl /std:c++17 /EHsc /I.. metrics_parser_test.cpp
// Build (gcc):   g++ -std=c++17 -I.. metrics_parser_test.cpp -o metrics_parser_test
#include <cstdio>
#include "MetricsParser.h"
#include "CompactFrame.h"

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
        "freenode_schema_version 2\n"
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
    CHECK(!ParseSensors("freenode_schema_version 3\nnode_hwmon_temp_celsius{chip=\"a\",sensor=\"b\"} 1\n", sensors, why));
    CHECK(why.find("not supported") != std::string::npos);

    // 2b. Schema 2 layout keys carry a "label" label: it names the sensor but stays out of the key.
    CHECK(ParseSensors("freenode_schema_version 2\nnode_hwmon_fan_rpm{chip=\"c0\",sensor=\"fan1\",label=\"Back\"} 900\n", sensors, why));
    CHECK(sensors.size() == 1 && sensors[0].name == "Back (hwmon_fan_rpm)");
    CHECK(sensors[0].key == "node_hwmon_fan_rpm{chip=c0,sensor=fan1,}");
    CHECK(!ParseSensors("freenode_schema_version 1\nnode_hwmon_temp_celsius{chip=\"a\",sensor=\"b\"} 1\n", sensors, why));   // schema 1 is no longer supported

    // 3. Engine not found.
    CHECK(!ParseSensors("freenode_schema_version 2\nnode_fancontrol_engine_found 0\n", sensors, why));
    CHECK(why.find("engine") != std::string::npos);

    // 4. Missing schema metric.
    CHECK(!ParseSensors("node_hwmon_temp_celsius{chip=\"a\",sensor=\"b\"} 1\n", sensors, why));

    // 5. Empty / garbage body.
    CHECK(!ParseSensors("", sensors, why));
    CHECK(!ParseSensors("# only a comment\n", sensors, why));

    // 6. Body without join tables (as rebuilt from /metrics_compact): no join tables, same keys, still parses.
    const std::string lean =
        "freenode_schema_version 2\n"
        "node_hwmon_temp_celsius{chip=\"c0\",sensor=\"t1\"} 60\n"
        "node_ratio{chip=\"c0\",sensor=\"load\"} 0.25\n";
    std::vector<SensorSample> lean_sensors;
    CHECK(ParseSensors(good, sensors, why));
    CHECK(ParseSensors(lean, lean_sensors, why));
    CHECK(lean_sensors.size() == 2);
    const SensorSample* lt = Find(lean_sensors, "node_hwmon_temp_celsius");
    const SensorSample* ft = Find(sensors, "node_hwmon_temp_celsius");
    CHECK(lt && ft && lt->key == ft->key && lt->value == 60);


    // 7. Compact frames (/metrics_compact + /metrics_layout), built the way the exporter does.
    {
        CHECK(Crc32("123456789", 9) == 0xCBF43926u);

        auto frame = [](const std::string& id, const std::vector<std::string>& lines)
        {
            std::string b = "L" + id + "\n";
            for(const std::string& l : lines) b += l + "\n";
            return b + "C" + Hex8(Crc32(b.data(), b.size())) + "\n";
        };

        const std::vector<std::string> keys =
        {
            "freenode_schema_version",
            "node_hwmon_temp_celsius{chip=\"c0\",sensor=\"t1\"}",
            "node_network_receive_bytes_total{device=\"Ethernet 2\"}"
        };
        const std::string id = LayoutId(keys);
        const std::string lay = frame(id, keys);
        const std::string val = frame(id, {"2", "60", "7"});

        CompactFrame L, V;
        CHECK(ParseFrame(lay, L, why) && ParseFrame(val, V, why));
        std::string text;
        CHECK(JoinFrames(L, V, text, why));
        CHECK(text == "freenode_schema_version 2\n"
                      "node_hwmon_temp_celsius{chip=\"c0\",sensor=\"t1\"} 60\n"
                      "node_network_receive_bytes_total{device=\"Ethernet 2\"} 7\n");
        CHECK(ParseSensors(text, sensors, why) && sensors.size() == 1 && sensors[0].value == 60);

        std::string bad = val;
        bad[11] = '9';                                      // flip a value byte: CRC must catch it
        CHECK(!ParseFrame(bad, V, why));
        CHECK(!ParseFrame(val.substr(0, val.size() - 5), V, why));   // truncated
        CHECK(!ParseFrame("", V, why));

        CompactFrame other;                                 // values of a different layout
        CHECK(ParseFrame(frame("deadbeef", {"1", "2", "3"}), other, why));
        CHECK(!JoinFrames(L, other, text, why));
        CompactFrame shorter;                               // layout that lost a key
        CHECK(ParseFrame(frame(id, {"a", "b"}), shorter, why));
        CHECK(!JoinFrames(shorter, V, text, why));
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}

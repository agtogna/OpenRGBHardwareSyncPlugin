#ifndef CONTROLLERZONE_H
#define CONTROLLERZONE_H

#include <nlohmann/json.hpp>
#include "RGBControllerInterface.h"

using json = nlohmann::json;

class ControllerZone
{
public:
    ControllerZone(RGBControllerInterface* controller,
                   unsigned int zone_idx,
                   bool enabled,
                   bool is_percentage_fill,
                   int brightness,
                   bool reverse,
                   bool is_segment,
                   int segment_idx = -1):
        controller(controller),
        zone_idx(zone_idx),
        enabled(enabled),
        is_percentage_fill(is_percentage_fill),
        brightness(brightness),
        reverse(reverse),
        is_segment(is_segment),
        segment_idx(segment_idx)
    {
        identity["name"]        = controller->GetName();
        identity["location"]    = controller->GetLocation();
        identity["serial"]      = controller->GetSerial();
        identity["description"] = controller->GetDescription();
        identity["version"]     = controller->GetVersion();
        identity["vendor"]      = controller->GetVendor();
    };

    json identity;
    RGBControllerInterface* controller;
    unsigned int zone_idx;
    bool enabled;
    bool is_percentage_fill;
    int brightness;
    bool reverse;
    bool is_segment;
    int segment_idx;

    unsigned int start_idx()
    {
        return is_segment ? controller->GetZoneSegmentStartIndex(zone_idx, segment_idx) : controller->GetZoneStartIndex(zone_idx);
    }

    unsigned int leds_count()
    {
        return is_segment ? controller->GetZoneSegmentLEDsCount(zone_idx, segment_idx) : controller->GetZoneLEDsCount(zone_idx);
    }

    std::string display_name()
    {
        return controller->GetName() + ": " +  controller->GetZoneName(zone_idx) + (is_segment ? (" - " + controller->GetZoneSegmentName(zone_idx, segment_idx)) : "");
    }

    /* does a saved zone (see to_json) describe this zone? */
    bool matches(const json& saved) const
    {
        const std::string saved_location = saved.value("location", std::string(""));
        const bool ignore_location = (saved_location.find("HID: ") == 0);

        for(const char* key: {"name", "serial", "description", "version", "vendor"})
        {
            if(identity.value(key, std::string("")) != saved.value(key, std::string("")))
            {
                return false;
            }
        }

        return (ignore_location || identity.value("location", std::string("")) == saved_location)
            && (int) zone_idx == saved.value("zone_idx", 0)
            && is_segment     == saved.value("is_segment", false)
            && segment_idx    == saved.value("segment_idx", -1);
    }

    json to_json()
    {
        json j = identity;
        j["zone_idx"]           = zone_idx;
        j["is_percentage_fill"] = is_percentage_fill;
        j["brightness"]         = brightness;
        j["reverse"]            = reverse;
        j["is_segment"]         = is_segment;
        j["segment_idx"]        = segment_idx;
        return j;
    }
};

#endif // CONTROLLERZONE_H

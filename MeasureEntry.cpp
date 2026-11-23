#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <thread>
#include <vector>
#include "ControllerZoneManager.h"
#include "MeasureEntry.h"
#include "OpenRGBHardwareSyncPlugin.h"
#include "OpenRGBPluginsFont.h"

MeasureEntry::MeasureEntry(QWidget *parent) :
    QWidget(parent),
    ui(new Ui::MeasureEntry)
{
    ui->setupUi(this);

    ui->brightness_label->setFont(OpenRGBPluginsFont::GetFont());
    ui->toggle_brightness->setFont(OpenRGBPluginsFont::GetFont());

    ui->brightness_label->setText(OpenRGBPluginsFont::icon(OpenRGBPluginsFont::sun));
    ui->toggle_brightness->setText(OpenRGBPluginsFont::icon(OpenRGBPluginsFont::sun));

    ui->devices_list->setLayout(new QVBoxLayout(ui->devices_list));

    {
        std::lock_guard<std::mutex> lock(registry_mutex());
        registry().insert(this);
    }

    InitDevicesList();

    /*---------------------------------------------------------*\
    | Populate the hardware combobox (measures)                 |
    \*---------------------------------------------------------*/
    devices = OpenRGBHardwareSyncPlugin::hm->GetAvailableDevices();

    for(Hardware& device: devices)
    {
        ui->hardware->addItem(QString::fromStdString(device.TrackDeviceName));
    }

    /*---------------------------------------------------------*\
    | Internal bindings cause of multi-threading                |
    \*---------------------------------------------------------*/
    connect(this, SIGNAL(Measure(double)), this, SLOT(OnMeasure(double)));
    connect(this, SIGNAL(Color(QColor)), this, SLOT(OnColor(QColor)));
}

MeasureEntry::~MeasureEntry()
{
    /*---------------------------------------------------------*\
    | Stop measures in destructor                               |
    \*---------------------------------------------------------*/
    Stop();

    {
        std::lock_guard<std::mutex> lock(registry_mutex());
        registry().erase(this);
    }

    Clear();
    delete ui;
}

std::mutex& MeasureEntry::registry_mutex()
{
    static std::mutex m;
    return m;
}

std::set<MeasureEntry*>& MeasureEntry::registry()
{
    static std::set<MeasureEntry*> s;
    return s;
}

void MeasureEntry::Suspend()
{
    suspended = true;

    /*-----------------------------------------------------*\
    | Wait for an iteration in progress to finish           |
    \*-----------------------------------------------------*/
    std::lock_guard<std::mutex> lock(led_mutex);
}

void MeasureEntry::SuspendAll()
{
    /*-----------------------------------------------------*\
    | Safe from any thread. Called before OpenRGB frees its |
    | controllers; Start() (after the list refresh) resumes |
    \*-----------------------------------------------------*/
    std::lock_guard<std::mutex> lock(registry_mutex());

    for(MeasureEntry* entry : registry())
    {
        entry->Suspend();
    }
}

void MeasureEntry::InitDevicesList()
{
    /*---------------------------------------------------------*\
    | Populate the device list                                  |
    \*---------------------------------------------------------*/
    if(!controller_zones.empty())
    {
        Clear();
    }

    controller_zones = ControllerZoneManager::GetControllerZones();

    for(ControllerZone* controller_zone: controller_zones)
    {
        ControllerZoneListItemWidget* controller_zones_widget = new ControllerZoneListItemWidget(ui->devices_list, controller_zone);
        ui->devices_list->layout()->addWidget(controller_zones_widget);
        controller_zones_widgets[controller_zone] = controller_zones_widget;
    }
}

void MeasureEntry::Clear()
{
    /*---------------------------------------------------------*\
    | Clear all widgets and memory                              |
    \*---------------------------------------------------------*/
    controller_zones_widgets.clear();

    QLayoutItem *child;

    while ((child = ui->devices_list->layout()->takeAt(0)) != 0)
    {
        delete child->widget();
    }

    for(ControllerZone* controller_zone: controller_zones)
    {
        delete controller_zone;
    }

    controller_zones.clear();
}

json MeasureEntry::SaveDevices()
{
    /*---------------------------------------------------------*\
    | Save the state of the currently enabled devices so it     |
    | can be restored after the device list has been refreshed  |
    \*---------------------------------------------------------*/
    json saved_devices = json::array();

    for(ControllerZone* controller_zone: controller_zones)
    {
        if(controller_zone->enabled)
        {
            saved_devices.push_back(controller_zone->to_json());
        }
    }

    return saved_devices;
}

void MeasureEntry::LoadDevices(json zones)
{
    /*---------------------------------------------------------*\
    | Match the saved devices against the current controller    |
    | zones and restore their state                             |
    \*---------------------------------------------------------*/
    for(const json& j : zones)
    {
        if(!j.is_object())
        {
            continue;
        }

        try
        {
            std::string location    = j.value("location", std::string(""));
            std::string name        = j.value("name", std::string(""));
            std::string serial      = j.value("serial", std::string(""));
            std::string description = j.value("description", std::string(""));
            std::string version     = j.value("version", std::string(""));
            std::string vendor      = j.value("vendor", std::string(""));
            int zone_idx            = j.value("zone_idx", 0);
            bool is_segment         = j.value("is_segment", false);
            int segment_idx         = j.value("segment_idx", -1);
            bool ignore_location    = (location.find("HID: ") == 0);

            for(ControllerZone* controller_zone: controller_zones)
            {
                if(
                        controller_zone->controller->GetName()          == name &&
                        (
                            ignore_location ||
                            controller_zone->controller->GetLocation()  == location
                            ) &&
                        controller_zone->controller->GetSerial()        == serial &&
                        controller_zone->controller->GetDescription()   == description &&
                        controller_zone->controller->GetVersion()       == version &&
                        controller_zone->controller->GetVendor()        == vendor &&
                        controller_zone->zone_idx                       == zone_idx &&
                        controller_zone->is_segment                     == is_segment &&
                        controller_zone->segment_idx                    == segment_idx
                        )
                {
                    controller_zone->enabled = true;
                    controller_zone->is_percentage_fill = j.value("is_percentage_fill", false);
                    controller_zone->brightness         = j.value("brightness", 100);
                    controller_zone->reverse            = j.value("reverse", false);

                    auto it = controller_zones_widgets.find(controller_zone);

                    if(it != controller_zones_widgets.end() && it->second != nullptr)
                    {
                        it->second->setPercentageFill(controller_zone->is_percentage_fill);
                        it->second->setEnabled(controller_zone->enabled);
                        it->second->setBrightness(controller_zone->brightness);
                        it->second->setReverse(controller_zone->reverse);
                    }

                    break;
                }
            }
        }
        catch(const std::exception&)
        {
            continue;
        }
    }
}

void MeasureEntry::Rename(std::string value)
{
    name = value;
    emit Renamed(value);
}

std::string MeasureEntry::GetName()
{
    return name;
}

void MeasureEntry::Start()
{    
    /*---------------------------------------------------------*\
    | Make sure the controllers are set to direct mode          |
    \*---------------------------------------------------------*/   
    for(ControllerZone* controller_zone: controller_zones)
    {
        if(controller_zone->enabled)
        {
            for(unsigned int i = 0 ; i < controller_zone->controller->GetModeCount(); i++)
            {
                if(controller_zone->controller->GetModeName(i) == "Direct")
                {
                    controller_zone->controller->SetActiveMode(i);
                    break;
                }
            }
        }
    }

    if(running)
    {
        return;
    }

    /*---------------------------------------------------------*\
    | Start measure and leds update threads                     |
    \*---------------------------------------------------------*/
    suspended = false;
    running = true;
    measure_thread = new std::thread(&MeasureEntry::Tick, this);
    leds_thread = new std::thread(&MeasureEntry::UpdateLEDsThread, this);

    emit MeasureState(true);
}

void MeasureEntry::Stop()
{
    if(running)
    {
        running = false;

        /*---------------------------------------------------------*\
        | Wait for the threads to finish                            |
        \*---------------------------------------------------------*/
        measure_thread->join();
        delete measure_thread;

        leds_thread->join();
        delete leds_thread;

        emit MeasureState(false);
    }
}

bool MeasureEntry::IsRunning()
{
    return running;
}

void MeasureEntry::on_refresh_interval_valueChanged(int value)
{
    refresh_interval = value;
}

void MeasureEntry::on_fps_valueChanged(int value)
{
    fps = value;
}

void MeasureEntry::on_brightness_valueChanged(int value)
{
    brightness = value;
}

void MeasureEntry::on_hardware_currentIndexChanged(int value)
{
    /*---------------------------------------------------------*\
    | Set the sub features on hardware changed                  |
    \*---------------------------------------------------------*/
    hardware_id = value;
    ui->hardware_feature->clear();

    /*---------------------------------------------------------*\
    | No hardware (empty list or no selection): nothing to list |
    \*---------------------------------------------------------*/
    if(value < 0 || (size_t) value >= devices.size())
    {
        return;
    }

    for(HardwareFeature& feature: devices[hardware_id].features)
    {
        ui->hardware_feature->addItem(QString::fromStdString(feature.Name), QString::fromStdString(feature.Identifier));
    }
}

void MeasureEntry::on_hardware_feature_currentIndexChanged(int value)
{
    hardware_feature_id = value;
}

void MeasureEntry::on_percentage_fill_all_toggled(bool state)
{
    /*---------------------------------------------------------*\
    | Update % checkboxes with the global state                 |
    \*---------------------------------------------------------*/
    auto children = ui->devices_list->findChildren<ControllerZoneListItemWidget *>();

    for (auto custom_widget : children)
    {
        custom_widget->setPercentageFill(state);
    }
}

void MeasureEntry::on_enable_all_toggled(bool state)
{
    /*---------------------------------------------------------*\
    | Update enabled checkboxes with the global state           |
    \*---------------------------------------------------------*/
    auto children = ui->devices_list->findChildren<ControllerZoneListItemWidget *>();

    for (auto custom_widget : children)
    {
        custom_widget->setEnabled(state);
    }
}

void MeasureEntry::on_toggle_brightness_toggled(bool state)
{
    /*---------------------------------------------------------*\
    | Update brightness slider visibility                       |
    \*---------------------------------------------------------*/
    auto children = ui->devices_list->findChildren<ControllerZoneListItemWidget *>();

    for (auto custom_widget : children)
    {
        custom_widget->showBrightnessSlider(state);
    }
}

void MeasureEntry::on_reverse_all_toggled(bool state)
{
    /*---------------------------------------------------------*\
    | Update reverse checkboxes with the global state           |
    \*---------------------------------------------------------*/
    auto children = ui->devices_list->findChildren<ControllerZoneListItemWidget *>();

    for (auto custom_widget : children)
    {
        custom_widget->setReverse(state);
    }
}

void MeasureEntry::OnMeasure(double measure)
{
    if(std::isnan(measure) || std::isinf(measure))
    {
        ui->measure->setText("0.0");
        return;
    }
    ui->measure->setText(QString::asprintf("%.1f", measure));
}

void MeasureEntry::OnColor(QColor color)
{
    ui->color_preview->setStyleSheet("QLabel {background-color: "+ color.name() + "; border: 1px solid black;}");
}

void MeasureEntry::UpdateLEDsThread()
{
    /*---------------------------------------------------------*\
    | LEDs thread                                               |
    \*---------------------------------------------------------*/
    /*---------------------------------------------------------*\
    | Last colors written per zone. Every SetZoneColor takes    |
    | the controller's exclusive AccessMutex, so unchanged LEDs |
    | are skipped; everything is rewritten once a second in     |
    | case something else changed the controller.               |
    \*---------------------------------------------------------*/
    static const RGBColor NOT_WRITTEN = 0xFFFFFFFF;
    std::map<ControllerZone*, std::vector<RGBColor>> last_written;
    auto last_refresh = std::chrono::steady_clock::now();

    while(running)
    {
        /*-----------------------------------------------------*\
        | One iteration runs under led_mutex, so SuspendAll()   |
        | returns only when no controller is being written      |
        \*-----------------------------------------------------*/
        std::unique_lock<std::mutex> led_lock(led_mutex);

        if(suspended)
        {
            /* the zone list may be rebuilt while parked: forget the cache */
            last_written.clear();
            led_lock.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        const auto now = std::chrono::steady_clock::now();
        const bool force = (now - last_refresh) >= std::chrono::seconds(1);
        if(force)
        {
            last_refresh = now;
        }

        std::tuple<float, QColor> data = ui->measure_color->GetColor(measure, last_idx, fps);

        last_idx = std::get<0>(data);

        QColor color = std::get<1>(data);

        emit Color(color);

        std::set<RGBControllerInterface*> controllers;

        int maxRange = ui->measure_color->GetRange();
        float global_brightness = brightness/100.0;

        for(ControllerZone* controller_zone: controller_zones)
        {
            if(!controller_zone->enabled)
            {
                continue;
            }

            float b = global_brightness * controller_zone->brightness * 0.01;

            /*---------------------------------------------------------*\
            | Percentage fill mode                                      |
            \*---------------------------------------------------------*/
            unsigned int startIdx = controller_zone->start_idx();
            unsigned int ledsCount = controller_zone->leds_count();
            unsigned int zoneLedCount =  controller_zone->controller->GetZoneLEDsCount(controller_zone->zone_idx);

            std::vector<RGBColor>& cache = last_written[controller_zone];
            if(cache.size() != zoneLedCount)
            {
                cache.assign(zoneLedCount, NOT_WRITTEN);
            }

            bool zone_changed = false;

            /* write one LED only when it differs from what was last sent */
            auto write_led = [&](unsigned int led, RGBColor rgb)
            {
                if(led >= zoneLedCount)
                {
                    return;
                }
                if(!force && cache[led] == rgb)
                {
                    return;
                }
                controller_zone->controller->SetZoneColor(controller_zone->zone_idx, led, rgb);
                cache[led]   = rgb;
                zone_changed = true;
            };

            if(controller_zone->is_percentage_fill)
            {
                double ledScale = 1.0 * maxRange / ledsCount;
                double maxLed = 0.01 * last_idx * ledsCount;
                bool reverse = controller_zone->reverse;

                for(unsigned int i = 0; i < ledsCount; ++i)
                {

                    RGBColor rgb = 0;
                    int led_id = reverse ? ledsCount - i - 1 : i;

                    if(i <= maxLed)
                    {
                        double val = i * ledScale;
                        float idx = std::max<float>(0, std::min<float>(99, 100 * (val / (maxRange))));
                        std::tuple<float, QColor> data = ui->measure_color->GetColor(val, idx, fps);
                        QColor color = std::get<1>(data);

                        float dimm = i == (unsigned int) maxLed ? maxLed - (unsigned int) maxLed : 1.0;
                        rgb = ToRGBColor((int)(b*dimm*color.red()), (int)(b*dimm*color.green()), (int)(b*dimm*color.blue()));
                    }

                    if(controller_zone->is_segment)
                    {
                        if(startIdx + led_id >= zoneLedCount)
                        {
                            break;
                        }
                        write_led(startIdx + led_id, rgb);
                    }
                    else
                    {
                        write_led(led_id, rgb);
                    }
                }

                if(zone_changed)
                {
                    controllers.insert(controller_zone->controller);
                }
            }
            /*---------------------------------------------------------*\
            | Normal mode (plain color)                                 |
            \*---------------------------------------------------------*/
            else
            {
                RGBColor rgb = ToRGBColor((int)(b*color.red()), (int)(b*color.green()), (int)(b*color.blue()));
                if(controller_zone->is_segment)
                {
                    for(unsigned int led_id = 0; led_id < ledsCount; ++led_id)
                    {
                        if(startIdx + led_id >= zoneLedCount)
                        {
                            break;
                        }
                        write_led(startIdx + led_id, rgb);
                    }
                }
                else if(force || std::any_of(cache.begin(), cache.end(), [rgb](RGBColor c){ return c != rgb; }))
                {
                    controller_zone->controller->SetAllZoneColors(controller_zone->zone_idx, rgb);
                    std::fill(cache.begin(), cache.end(), rgb);
                    zone_changed = true;
                }

                if(zone_changed)
                {
                    controllers.insert(controller_zone->controller);
                }
            }
        }

        for(RGBControllerInterface* controller: controllers)
        {
            controller->UpdateLEDs();
        }

        led_lock.unlock();

        unsigned int sleep = 1000./fps;
        std::this_thread::sleep_for(std::chrono::milliseconds(sleep));
    }
}

void MeasureEntry::Tick()
{
    /*---------------------------------------------------------*\
    | Measure thread                                            |
    \*---------------------------------------------------------*/
    while(running)
    {
        if(hardware_id < devices.size() && hardware_feature_id < devices[hardware_id].features.size())
        {
            measure = OpenRGBHardwareSyncPlugin::hm->GetMeasure(
                        devices[hardware_id],
                        devices[hardware_id].features[hardware_feature_id]);

            emit Measure(measure);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(refresh_interval));
    }
}

json MeasureEntry::ToJson()
{
    json j;

    j["devices"]            = SaveDevices();
    j["refresh_interval"]   = refresh_interval;
    j["hardware"]           = ui->hardware->currentIndex();
    j["hardware_feature"]   = ui->hardware_feature->currentIndex();
    j["measure_color"]      = ui->measure_color->ToJson();
    j["running"]            = running.load();
    j["fps"]                = fps;
    j["name"]               = name;
    j["brightness"]         = brightness;

#ifdef _WIN32
    j["hardware_identifier"] = ui->hardware_feature->currentData().toString().toStdString();
#endif

    return j;
}

MeasureEntry* MeasureEntry::FromJson(QWidget *parent, json settings)
{
    MeasureEntry* measure = new MeasureEntry(parent);

    try
    {
    if(settings.contains("refresh_interval"))   measure->ui->refresh_interval->setValue(settings["refresh_interval"]);

#ifdef _WIN32
    if (settings.contains("hardware_identifier"))
    {
        /*-----------------------------------------------------*\
        | A saved sensor the current source does not offer is   |
        | left unselected instead of silently picking another   |
        \*-----------------------------------------------------*/
        int hw_idx = OpenRGBHardwareSyncPlugin::hm->HardwareMeasure::GetHardwareIndex(settings["hardware_identifier"]);
        int ft_idx = OpenRGBHardwareSyncPlugin::hm->HardwareMeasure::GetHardwareFeatureIndex(settings["hardware_identifier"]);

        if(hw_idx >= 0 && ft_idx >= 0)
        {
            measure->ui->hardware->setCurrentIndex(hw_idx);
            measure->ui->hardware_feature->setCurrentIndex(ft_idx);
        }
        else
        {
            /* the combo defaults to item 0, so clear it explicitly */
            measure->ui->hardware->setCurrentIndex(-1);
        }
    }
    else
    {
        if(settings.contains("hardware"))
            measure->ui->hardware->setCurrentIndex(settings["hardware"]);

        if(settings.contains("hardware_feature"))
            measure->ui->hardware_feature->setCurrentIndex(settings["hardware_feature"]);
    }
#else
    if(settings.contains("hardware"))           measure->ui->hardware->setCurrentIndex(settings["hardware"]);

    if(settings.contains("hardware_feature"))   measure->ui->hardware_feature->setCurrentIndex(settings["hardware_feature"]);
#endif

    if(settings.contains("measure_color"))      measure->ui->measure_color->LoadJson(settings["measure_color"]);

    if(settings.contains("devices"))
    {
        measure->LoadDevices(settings["devices"]);
    }

    if(settings.contains("fps"))        measure->ui->fps->setValue(settings["fps"]);
    if(settings.contains("name"))       measure->name = settings["name"];
    if(settings.contains("brightness")) measure->ui->brightness->setValue(settings["brightness"]);

    if(settings.contains("running"))
    {
        if(settings["running"])
        {
            measure->Start();
        }
    }
    }
    catch(const std::exception&)
    {
    }

    return measure;
}


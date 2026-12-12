#ifndef MEASUREENTRY_H
#define MEASUREENTRY_H

#include <atomic>
#include <thread>
#include <mutex>
#include <set>
#include <QWidget>
#include "ControllerZone.h"
#include "ControllerZoneListItemWidget.h"
#include "HardwareMeasure.h"
#include "ui_MeasureEntry.h"

namespace Ui {
class MeasureEntry;
}

class MeasureEntry : public QWidget
{
    Q_OBJECT

public:
    explicit MeasureEntry(QWidget *parent = nullptr);
    ~MeasureEntry();

    void Start();
    void Stop();
    static void SuspendAll();
    bool IsRunning();
    json ToJson();
    void Clear();
    void InitDevicesList();
    json SaveDevices();
    void LoadDevices(json zones);
    void Rename(std::string);
    std::string GetName();

    static MeasureEntry* FromJson(QWidget *parent, json);

private slots:
    void on_refresh_interval_valueChanged(int);
    void on_hardware_currentIndexChanged(int);
    void on_hardware_feature_currentIndexChanged(int);
    void on_fps_valueChanged(int);
    void on_brightness_valueChanged(int);
    void on_percentage_fill_all_toggled(bool);
    void on_enable_all_toggled(bool);
    void on_toggle_brightness_toggled(bool);
    void on_reverse_all_toggled(bool);

    void OnMeasure(double);
    void OnColor(QColor color);

signals:
    void Measure(double);
    void Color(QColor);
    void Renamed(std::string);
    void MeasureState(bool);

private:
    Ui::MeasureEntry *ui;
    std::vector<Hardware> devices;
    unsigned int hardware_id = 0;
    unsigned int hardware_feature_id = 0;
    float last_idx = 0;

    std::string name = "Untitled";

    std::atomic<bool> running{false};
    std::atomic<bool> suspended{false};
    std::mutex led_mutex;
    void Suspend();
    static std::mutex& registry_mutex();
    static std::set<MeasureEntry*>& registry();

    std::map<ControllerZone*, ControllerZoneListItemWidget*> controller_zones_widgets;
    std::vector<ControllerZone*> controller_zones;

    std::thread* measure_thread = nullptr;
    int refresh_interval = 100;
    int fps = 60;

    std::thread* leds_thread = nullptr;

    double measure = 0.0;

    void Tick();
    void UpdateLEDsThread();
    template<class F> void ForEachZoneWidget(F apply);

    int brightness = 100;
};

#endif // MEASUREENTRY_H

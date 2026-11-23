#ifndef HARDWAREMEASURE_H
#define HARDWAREMEASURE_H

#pragma once

#include <vector>
#include <string>
#include "RGBControllerInterface.h"
#include <map>
#include <functional>

#ifdef _WIN32
#include <lhwm-cpp-wrapper.h>
#include <QString>
#include <QFile>
#include <QCoreApplication>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <unordered_map>
#include <chrono>
#include "CompactFrame.h"
#elif __linux__

#include <mutex>
#include <chrono>
#include <sys/sysinfo.h>
#include "sensors.h"

using namespace sensors;

#include <glibtop.h>
#include <glibtop/sysinfo.h>
#endif


struct HardwareFeature
{
    std::string Name;
    std::string Identifier;
    std::function<double()> GetMeasure = nullptr;
};

struct Hardware
{
    std::string TrackDeviceName;
    std::vector<HardwareFeature> features;
    int DeviceIndex;
};

#ifdef _WIN32
inline constexpr const char* HWSYNC_DEFAULT_ENDPOINT = "http://127.0.0.1:9117/metrics";
#endif

class HardwareMeasure
{
public:

    HardwareMeasure();
    ~HardwareMeasure();

    std::vector<Hardware> GetAvailableDevices();
    double GetMeasure(const Hardware&, const HardwareFeature&);

    bool IsAvailable() const { return !HardwareList.empty(); }
    std::string GetStatus() const { return status; }

#ifdef _WIN32
    int GetHardwareIndex(std::string identifier);
    int GetHardwareFeatureIndex(std::string identifier);

    /* Re-run endpoint discovery after a failed start. UI thread only. */
    bool Retry();

    /* e.g. "polling /metrics_compact, last request 12 ms, last update 0.4 s ago". Empty when not using the endpoint. */
    std::string GetPollInfo() const;
#endif

private:
    std::vector<Hardware> HardwareList;
    std::string status;

    #ifdef _WIN32
    /*-----------------------------------------------------*\
    | Endpoint (Prometheus text format) backend             |
    \*-----------------------------------------------------*/
    bool FetchEndpoint(std::string& body, int timeout_ms);
    bool OpenHttp(int timeout_ms);
    void CloseHttp();
    bool FetchPath(const std::wstring& path, std::string& body, int timeout_ms, unsigned long& status_code);
    bool FetchPollText(std::string& text, int timeout_ms);
    bool RefreshSnapshot();
    bool InitEndpoint();
    void InitLHWM();
    void InitFallback();
    void PollThread();

    std::string                             endpoint_url;
    bool                                    lhwm_fallback = true;
    std::mutex                              snapshot_mutex;
    struct Reading
    {
        double value = 0.0;
        std::chrono::steady_clock::time_point seen;     /* last scrape that held this sensor */
    };
    std::unordered_map<std::string, Reading> snapshot;

    /* persistent WinHTTP handles (HINTERNET), used by one thread at a time */
    void*                                   http_session = nullptr;
    void*                                   http_connect = nullptr;
    std::wstring                            http_host;
    std::wstring                            http_path;
    std::wstring                            http_compact_path;  /* /metrics_compact, empty = not available */
    std::wstring                            http_layout_path;   /* /metrics_layout */
    CompactFrame                            compact_layout;     /* last verified layout */
    unsigned short                          http_port    = 0;
    bool                                    http_secure  = false;
    std::thread                             poll_thread;
    std::mutex                              poll_mutex;
    std::condition_variable                 poll_cv;
    std::atomic<bool>                       poll_stop{false};

    /* poll diagnostics: written by the poll thread, read by the UI */
    std::string                             poll_compact_name;  /* narrow copy of http_compact_path, set before the thread starts */
    std::string                             poll_full_name;     /* narrow copy of http_path */
    std::atomic<bool>                       poll_compact{false};
    std::atomic<int>                        poll_last_ms{-1};   /* duration of the last successful poll request, -1 = none yet */
    std::atomic<long long>                  poll_last_ok_ms{-1};/* steady_clock ms of the last successful scrape */

    std::map<std::string, std::pair<int,int>> IdentifierToIdx;     /* identifier -> (hardware, feature) */

    #elif __linux__
    double GetRamUsagePercent();
    double GetCPURate();
    int read_meminfo(int*, int*);
    struct sysinfo info;

    unsigned long cpu_last_total = 0;
    unsigned long cpu_last_used  = 0;

    /* cached nvidia-smi query, one process per refresh */
    double GetNvidiaField(const std::string& gpu_index, int field);
    std::mutex                              nvidia_mutex;
    std::chrono::steady_clock::time_point   nvidia_stamp;
    bool                                    nvidia_valid = false;
    std::string                             nvidia_cached_index;
    double                                  nvidia_values[5] = {0, 0, 0, 0, 0};

    // Deteect GPU and add it to the list if present
    void AddNvidiaGPUMeasurements();

    // Add system load averages
    void AddLoadAverages();
    double GetLoadAverage(int);
    #endif
};

#endif // HARDWAREMEASURE

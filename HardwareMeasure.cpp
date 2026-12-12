#include "HardwareMeasure.h"
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <iostream>
#include <limits>

#ifndef _WIN32
#ifdef HWSYNC_LMSENSORS
#include "error.h"
#endif
#else
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <limits>
#include <set>
#include "MetricsParser.h"
#include "CompactFrame.h"
#include "LogManager.h"
#include "OpenRGBHardwareSyncPlugin.h"
#endif

HardwareMeasure::~HardwareMeasure()
{
#ifdef _WIN32
    {
        /* hold the lock so the poll thread cannot miss the wakeup */
        std::lock_guard<std::mutex> lock(poll_mutex);
        poll_stop = true;
    }
    poll_cv.notify_all();

    if(poll_thread.joinable())
    {
        poll_thread.join();
    }

    CloseHttp();
#endif
}

std::vector<Hardware> HardwareMeasure::GetAvailableDevices()
{
    return HardwareList;
}

double HardwareMeasure::GetMeasure(const HardwareFeature& FTR)
{
    if (FTR.GetMeasure != nullptr)
    {
        try
        {
            return FTR.GetMeasure();
        }
        catch(const std::exception& e)
        {
            std::cerr << e.what() << '\n';
        }
    }

    return std::numeric_limits<double>::quiet_NaN();    /* no data */
}

bool HardwareMeasure::FindFeature(const std::string& identifier, int& hardware, int& feature) const
{
    if(identifier.empty())
    {
        return false;
    }

    for(size_t h = 0; h < HardwareList.size(); h++)
    {
        for(size_t f = 0; f < HardwareList[h].features.size(); f++)
        {
            if(HardwareList[h].features[f].Identifier == identifier)
            {
                hardware = (int) h;
                feature  = (int) f;
                return true;
            }
        }
    }

    return false;
}

#ifdef _WIN32

/*---------------------------------------------------------*\
| Windows sources:                                          |
|   1. Prometheus-format metrics endpoint (default)         |
|   2. LibreHardwareMonitor wrapper, only as a fallback     |
|      and only when enabled in the settings. When the      |
|      endpoint works, or the fallback is disabled, no      |
|      LHWM function is ever called.                        |
|                                                           |
| Settings key "HardwareSync":                              |
|   endpoint_url  (string)                                  |
|   lhwm_fallback (bool)                                    |
\*---------------------------------------------------------*/
static const int   POLL_INTERVAL_MS = 1000;
static const int   POLL_TIMEOUT_MS  = 2000;     /* background polling */
static const int   READ_STALE_SECONDS = 5;      /* a reading older than this is "no data" (n/a) */
static const int   INIT_TIMEOUT_MS  = 700;      /* startup runs on the UI thread, keep it short */
static const int   STALE_SECONDS    = 30;       /* drop sensors the exporter stopped reporting */

nlohmann::json HardwareMeasure::WithSettingsDefaults(nlohmann::json settings)
{
    if(!settings.contains("endpoint_url") || !settings["endpoint_url"].is_string())
    {
        settings["endpoint_url"] = HWSYNC_DEFAULT_ENDPOINT;
    }

    if(!settings.contains("lhwm_fallback") || !settings["lhwm_fallback"].is_boolean())
    {
        settings["lhwm_fallback"] = true;
    }

    return settings;
}

HardwareMeasure::HardwareMeasure()
{
    const nlohmann::json original = OpenRGBHardwareSyncPlugin::api->GetSettings("HardwareSync");
    const nlohmann::json settings = WithSettingsDefaults(original);

    endpoint_url  = settings["endpoint_url"].get<std::string>();
    lhwm_fallback = settings["lhwm_fallback"].get<bool>();

    if(settings != original)
    {
        OpenRGBHardwareSyncPlugin::api->SetSettings("HardwareSync", settings);
        OpenRGBHardwareSyncPlugin::api->SaveSettings();
    }

    if(InitEndpoint())
    {
        return;
    }

    InitFallback();
}

/*---------------------------------------------------------*\
| Must run on the UI thread only: InitEndpoint blocks up to |
| INIT_TIMEOUT_MS and HardwareList is not locked.           |
\*---------------------------------------------------------*/
bool HardwareMeasure::Retry()
{
    if(poll_thread.joinable() || !HardwareList.empty())
    {
        return IsAvailable();
    }

    if(!InitEndpoint())
    {
        InitFallback();
    }

    return IsAvailable();
}

void HardwareMeasure::InitFallback()
{
    /*-----------------------------------------------------*\
    | Endpoint missing, unreadable or incompatible:         |
    | degrade to the LHWM fallback if allowed, else leave   |
    | the plugin without sensors (it shows the reason)      |
    \*-----------------------------------------------------*/
#ifdef HWSYNC_LHWM
    const std::string endpoint_status = status;

    if(lhwm_fallback && QFile(QCoreApplication::applicationDirPath() + "/lhwm-wrapper.dll").exists())
    {
        try
        {
            InitLHWM();
            status = endpoint_status + " Using the LibreHardwareMonitor fallback.";
        }
        catch(const std::exception& e)
        {
            HardwareList.clear();
            status = endpoint_status + " The LibreHardwareMonitor fallback failed: " + e.what();
        }
        catch(...)
        {
            HardwareList.clear();
            status = endpoint_status + " The LibreHardwareMonitor fallback failed.";
        }
    }
    else if(lhwm_fallback)
    {
        status = endpoint_status + " lhwm-wrapper.dll was not found for the fallback.";
    }
    else
    {
        status = endpoint_status + " The LibreHardwareMonitor fallback is disabled.";
    }
#endif  /* without HWSYNC_LHWM the status already holds the endpoint's reason */
}

void HardwareMeasure::CloseHttp()
{
    if(http_connect)
    {
        WinHttpCloseHandle((HINTERNET) http_connect);
        http_connect = nullptr;
    }

    if(http_session)
    {
        WinHttpCloseHandle((HINTERNET) http_session);
        http_session = nullptr;
    }
}

/*---------------------------------------------------------*\
| Open (or reuse) the WinHTTP session and connection. The   |
| URL is parsed only when a session has to be created.      |
\*---------------------------------------------------------*/
bool HardwareMeasure::OpenHttp(int timeout_ms)
{
    if(!http_session)
    {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, endpoint_url.c_str(), -1, nullptr, 0);
        if(wlen <= 0)
        {
            return false;
        }
        std::wstring wurl(wlen, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, endpoint_url.c_str(), -1, &wurl[0], wlen);

        URL_COMPONENTS uc = {};
        uc.dwStructSize      = sizeof(uc);
        uc.dwSchemeLength    = (DWORD)-1;
        uc.dwHostNameLength  = (DWORD)-1;
        uc.dwUrlPathLength   = (DWORD)-1;
        uc.dwExtraInfoLength = (DWORD)-1;

        if(!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc))
        {
            return false;
        }

        http_host.assign(uc.lpszHostName, uc.dwHostNameLength);
        http_path.assign(uc.lpszUrlPath, uc.dwUrlPathLength);

        /*-------------------------------------------------*\
        | Polling paths: /metrics -> /metrics_compact and   |
        | /metrics_layout (same samples, values only).      |
        | Only derived for a URL whose path is /metrics.    |
        \*-------------------------------------------------*/
        static const std::wstring FULL_SUFFIX = L"/metrics";
        http_compact_path.clear();
        http_layout_path.clear();
        if(http_path.size() >= FULL_SUFFIX.size()
           && http_path.compare(http_path.size() - FULL_SUFFIX.size(), FULL_SUFFIX.size(), FULL_SUFFIX) == 0)
        {
            http_compact_path = http_path + L"_compact";
            http_compact_path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
            http_layout_path = http_path + L"_layout";
            http_layout_path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
        }

        http_path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
        if(http_path.empty())
        {
            http_path = L"/";
        }
        http_port   = uc.nPort;
        http_secure = (uc.nScheme == INTERNET_SCHEME_HTTPS);

        http_session = WinHttpOpen(L"OpenRGBHardwareSyncPlugin", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                   WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if(!http_session)
        {
            return false;
        }
    }

    WinHttpSetTimeouts((HINTERNET) http_session, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    if(!http_connect)
    {
        http_connect = WinHttpConnect((HINTERNET) http_session, http_host.c_str(), http_port, 0);
    }

    return http_connect != nullptr;
}

bool HardwareMeasure::FetchPath(const std::wstring& path, std::string& body, int timeout_ms, unsigned long& status_code)
{
    status_code = 0;

    if(!OpenHttp(timeout_ms))
    {
        return false;
    }

    bool ok = false;

    HINTERNET request = WinHttpOpenRequest((HINTERNET) http_connect, L"GET", path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           http_secure ? WINHTTP_FLAG_SECURE : 0);
    if(request)
    {
        if(WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)
           && WinHttpReceiveResponse(request, nullptr))
        {
            DWORD code = 0, size = sizeof(code);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
            status_code = code;

            if(code == 200)
            {
                body.clear();
                DWORD avail = 0;
                ok = true;
                while(WinHttpQueryDataAvailable(request, &avail) && avail > 0)
                {
                    size_t old = body.size();
                    body.resize(old + avail);
                    DWORD read = 0;
                    if(!WinHttpReadData(request, &body[old], avail, &read))
                    {
                        ok = false;
                        break;
                    }
                    body.resize(old + read);
                    if(body.size() > (32u << 20))   /* sanity limit */
                    {
                        ok = false;
                        break;
                    }
                }
            }
        }
        WinHttpCloseHandle(request);
    }

    /*-----------------------------------------------------*\
    | A failed request may mean a dead connection: drop it  |
    | so the next call reconnects (the session is kept).    |
    | An HTTP error status means the connection is fine.    |
    \*-----------------------------------------------------*/
    if(!ok && status_code == 0 && http_connect)
    {
        WinHttpCloseHandle((HINTERNET) http_connect);
        http_connect = nullptr;
    }

    return ok;
}

bool HardwareMeasure::FetchEndpoint(std::string& body, int timeout_ms)
{
    unsigned long code = 0;
    return FetchPath(http_path, body, timeout_ms, code);
}

/*---------------------------------------------------------*\
| Poll body as Prometheus text. Prefers the values-only     |
| /metrics_compact (checksummed, layout cached) and falls   |
| back to the full endpoint when the exporter is older.     |
| A corrupt or mismatched frame only skips this poll.       |
\*---------------------------------------------------------*/
bool HardwareMeasure::FetchPollText(std::string& text, int timeout_ms)
{
    if(!http_compact_path.empty())
    {
        std::string raw;
        unsigned long code = 0;

        if(FetchPath(http_compact_path, raw, timeout_ms, code))
        {
            CompactFrame values;
            std::string why;

            if(!ParseFrame(raw, values, why))
            {
                return false;
            }

            if(compact_layout.id != values.id)
            {
                std::string lraw;
                CompactFrame fresh;
                if(!FetchPath(http_layout_path, lraw, timeout_ms, code) || !ParseFrame(lraw, fresh, why)
                   || LayoutId(fresh.lines) != fresh.id)
                {
                    return false;
                }
                compact_layout = fresh;
            }

            if(JoinFrames(compact_layout, values, text, why))
            {
                poll_compact = true;
                return true;
            }

            compact_layout = CompactFrame();        /* refetch next poll */
            return false;
        }

        if(code != 404)
        {
            return false;
        }

        /* exporter without /metrics_compact */
        http_compact_path.clear();
        poll_compact = false;
    }

    return FetchEndpoint(text, timeout_ms);
}

std::string HardwareMeasure::GetPollInfo() const
{
    if(poll_full_name.empty())
    {
        return std::string();
    }

    std::string info = "polling " + (poll_compact ? poll_compact_name : poll_full_name);

    if(!poll_compact && !poll_compact_name.empty())
    {
        info += " (exporter has no /metrics_compact)";
    }

    int ms = poll_last_ms;
    if(ms >= 0)
    {
        info += ", last request " + std::to_string(ms) + " ms";
    }

    long long ok = poll_last_ok_ms;
    if(ok >= 0)
    {
        long long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        char age[32];
        snprintf(age, sizeof(age), "%.1f", (now - ok) / 1000.0);
        info += std::string(", last update ") + age + " s ago";
    }
    else
    {
        info += ", no update yet";
    }

    return info;
}

bool HardwareMeasure::RefreshSnapshot()
{
    std::string body;
    /* names were captured at init: poll the compact endpoint, the key does not depend on the join tables */
    const auto t0 = std::chrono::steady_clock::now();
    if(!FetchPollText(body, POLL_TIMEOUT_MS))
    {
        return false;
    }
    poll_last_ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();

    std::vector<SensorSample> sensors;
    std::string why;
    if(!ParseSensors(body, sensors, why))
    {
        return false;
    }

    /*-----------------------------------------------------*\
    | Merge: a sensor absent from one scrape keeps its last |
    | value instead of reading 0. Only a successful scrape  |
    | prunes, so an outage never wipes the values; a sensor |
    | the exporter stopped reporting is dropped after       |
    | STALE_SECONDS.                                        |
    \*-----------------------------------------------------*/
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(snapshot_mutex);

    for(const SensorSample& s : sensors)
    {
        Reading& r = snapshot[s.key];
        r.value    = s.value;
        r.seen     = now;
    }
    poll_last_ok_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();

    for(auto it = snapshot.begin(); it != snapshot.end(); )
    {
        if(now - it->second.seen > std::chrono::seconds(STALE_SECONDS))
        {
            it = snapshot.erase(it);
        }
        else
        {
            ++it;
        }
    }

    return true;
}

bool HardwareMeasure::InitEndpoint()
{
    try
    {
        std::string body;
        if(!FetchEndpoint(body, INIT_TIMEOUT_MS))
        {
            status = "Endpoint " + endpoint_url + " is unreachable.";
            return false;
        }

        std::vector<SensorSample> sensors;
        std::string why;
        if(!ParseSensors(body, sensors, why))
        {
            status = "Endpoint " + endpoint_url + " cannot be used: " + why + ".";
            return false;
        }

        /*-------------------------------------------------*\
        | Hardware list: group -> features                  |
        \*-------------------------------------------------*/
        std::map<std::string, std::vector<HardwareFeature>> by_group;

        {
            std::lock_guard<std::mutex> lock(snapshot_mutex);
            snapshot.clear();

            for(const SensorSample& s : sensors)
            {
                Reading& r = snapshot[s.key];
                r.value    = s.value;
                r.seen     = std::chrono::steady_clock::now();

                HardwareFeature feature;
                feature.Name       = s.name;
                feature.Identifier = s.key;

                const std::string key = s.key;
                feature.GetMeasure = [this, key]()
                {
                    std::lock_guard<std::mutex> lock(snapshot_mutex);
                    auto it = snapshot.find(key);
                    /* NaN = no data: never seen, or no scrape has held it for READ_STALE_SECONDS (outage) */
                    if(it == snapshot.end() || std::chrono::steady_clock::now() - it->second.seen > std::chrono::seconds(READ_STALE_SECONDS))
                    {
                        return std::numeric_limits<double>::quiet_NaN();
                    }
                    return it->second.value;
                };

                by_group[s.group].push_back(feature);
            }
        }

        HardwareList.clear();

        for(auto& [group, features] : by_group)
        {
            Hardware hw;
            hw.TrackDeviceName = group;
            hw.features        = features;
            HardwareList.push_back(hw);
        }

        status = "Using metrics endpoint " + endpoint_url;

        /* URL paths are ASCII: narrow copies for the UI (compact path keeps its query string) */
        poll_full_name.assign(http_path.begin(), http_path.end());
        poll_compact_name.assign(http_compact_path.begin(), http_compact_path.end());
        poll_compact    = !http_compact_path.empty();
        poll_last_ms    = -1;
        poll_last_ok_ms = -1;

        poll_thread = std::thread(&HardwareMeasure::PollThread, this);
        return true;
    }
    catch(const std::exception& e)
    {
        status = "Endpoint " + endpoint_url + " failed to initialize: " + e.what();
    }
    catch(...)
    {
        status = "Endpoint " + endpoint_url + " failed to initialize (unknown error).";
    }

    HardwareList.clear();
    return false;
}

void HardwareMeasure::PollThread()
{
    std::unique_lock<std::mutex> lock(poll_mutex);
    bool was_ok = true;

    while(!poll_stop)
    {
        if(poll_cv.wait_for(lock, std::chrono::milliseconds(POLL_INTERVAL_MS), [this]{ return poll_stop.load(); }))
        {
            break;
        }

        lock.unlock();

        bool ok = false;

        try
        {
            ok = RefreshSnapshot();
        }
        catch(...)
        {
            ok = false;     /* never let an exception leave the thread */
        }

        /*-------------------------------------------------*\
        | On failure the last values are kept; log changes  |
        \*-------------------------------------------------*/
        if(ok != was_ok)
        {
            if(ok)
            {
                LOG_INFO("[OpenRGBHardwareSyncPlugin] Metrics endpoint is back.");
            }
            else
            {
                LOG_WARNING("[OpenRGBHardwareSyncPlugin] Metrics endpoint unavailable or incompatible, keeping the last values.");
            }
            was_ok = ok;
        }

        lock.lock();
    }
}

#ifdef HWSYNC_LHWM
void HardwareMeasure::InitLHWM()
{
    std::map<std::string, std::vector<std::tuple<std::string, std::string, std::string>>>
            hs_map = LHWM::GetHardwareSensorMap();

    for (auto const& [key, val] : hs_map)
    {
        Hardware hw;
        hw.TrackDeviceName = key;

        for(auto const& tup : val)
        {
            HardwareFeature feature;
            feature.Name = std::get<0>(tup) + " (" + std::get<1>(tup) + ")";
            const auto identifier = std::get<2>(tup);
            feature.Identifier = identifier;
            feature.GetMeasure = [identifier](){return LHWM::GetSensorValue(identifier);};

            hw.features.push_back(feature);
        }

        if (hw.features.size() > 0)
        {
            HardwareList.push_back(hw);
        }
    }
}
#endif  /* HWSYNC_LHWM */
#elif __linux__

HardwareMeasure::HardwareMeasure()
{
#ifdef HWSYNC_LMSENSORS
    std::vector<chip_name> detected_chips;

    try
    {
        detected_chips = get_detected_chips();
    }
    catch(const sensors::error& ex)
    {
        printf("[OpenRGBHardwareSyncPlugin] sensors::error during initialization: %s\n", ex.what());
        printf("[OpenRGBHardwareSyncPlugin] Hardware monitoring via sensors will be disabled.\n");
        return;
    }
    catch(const std::exception& ex)
    {
        printf("[OpenRGBHardwareSyncPlugin] std::exception during sensors initialization: %s\n", ex.what());
        printf("[OpenRGBHardwareSyncPlugin] Hardware monitoring via sensors will be disabled.\n");
        return;
    }

    printf("[OpenRGBHardwareSyncPlugin] detected chips: %d\n", (int)detected_chips.size());

    // it seems that devices are detected in random order, as a result on each load there is a shift in measures
    // so sort by name assuming constant hardware names
    std::sort(detected_chips.begin(), detected_chips.end(), 
        [](const chip_name &a, const chip_name &b)
              { return a.name() < b.name(); }
    );

    for (unsigned int ChipID = 0; ChipID < detected_chips.size(); ChipID++)
    {
        Hardware NewDev;

        try
        {
            NewDev.TrackDeviceName = detected_chips[ChipID].name();
        }
        catch(const sensors::io_error& ex)
        {
            printf("[OpenRGBHardwareSyncPlugin] sensors::io_error for chip[%d]: %s\n", ChipID, ex.what());
            continue;
        }


        const chip_name& chip = detected_chips[ChipID];

        try
        {
            const auto& features = chip.features();
            for (unsigned int ChipFeatureID = 0; ChipFeatureID < features.size(); ChipFeatureID++)
            {
                feature FTR = features[ChipFeatureID];
                std::string BaseFeatureName = (std::string)FTR.label();

                const auto& subfeatures = FTR.subfeatures();
                for(int SubFeatureID = 0; SubFeatureID < (int)subfeatures.size(); SubFeatureID++)
                {
                    subfeature SubFTR = subfeatures[SubFeatureID];

                    if(SubFTR.type() == subfeature_type::input)
                    {
                        std::string FTRName;
                        if (SubFeatureID == 0)
                            FTRName = (BaseFeatureName);
                        else
                            FTRName = (BaseFeatureName + " "+ std::string(SubFTR.name().c_str()));
                        HardwareFeature feature;
                        feature.Name = FTRName;
                        /* chip names carry the bus address, so chip + feature position + subfeature name is stable */
                        feature.Identifier = "hwmon/" + NewDev.TrackDeviceName + "/" + std::to_string(ChipFeatureID) + "/" + std::string(SubFTR.name().c_str());
                        feature.GetMeasure = [this, chip, ChipFeatureID, SubFeatureID]()
                        {
                            try
                            {
                                return (double) chip.features()[ChipFeatureID].subfeatures()[SubFeatureID].read();
                            }
                            catch (const sensors::io_error &ex)
                            {
                                printf("[OpenRGBHardwareSyncPlugin] sensors::io_error while reading value: %s\n", ex.what());
                                return std::numeric_limits<double>::quiet_NaN();
                            }
                        };

                        NewDev.features.push_back(feature);
                    }
                }
            }
        }
        catch(const sensors::error& ex)
        {
            printf("[OpenRGBHardwareSyncPlugin] sensors::error while processing chip[%d]: %s\n", ChipID, ex.what());
            continue;
        }
        catch(const std::exception& ex)
        {
            printf("[OpenRGBHardwareSyncPlugin] std::exception while processing chip[%d]: %s\n", ChipID, ex.what());
            continue;
        }

        if (NewDev.features.size() > 0)
        {
            HardwareList.push_back(NewDev);
        }
    }
#endif  /* HWSYNC_LMSENSORS */

    Hardware RamDev;
    RamDev.TrackDeviceName = "Ram usage";

    HardwareFeature feature;
    feature.Name = "Percent usage";
    feature.Identifier = "ram/percent";
    feature.GetMeasure = [this](){return GetRamUsagePercent();};
    RamDev.features.push_back(feature);

    HardwareList.push_back(RamDev);

    Hardware CPU;
    CPU.TrackDeviceName = "CPU";

    HardwareFeature cpu_rate_feature;
    cpu_rate_feature.Name = "CPU rate";
    cpu_rate_feature.Identifier = "cpu/rate";
    cpu_rate_feature.GetMeasure = [this](){return GetCPURate();};

    CPU.features.push_back(cpu_rate_feature);

    HardwareList.push_back(CPU);

    AddNvidiaGPUMeasurements();
    AddLoadAverages();
}

double HardwareMeasure::GetRamUsagePercent()
{

    int MemTotal = 0;
    int MemAvailable = 0;

    int ret = read_meminfo(&MemTotal, &MemAvailable);

    if(ret == 0)
    {
        if(MemTotal > 0)
        {
            return 100.0f * (MemTotal - MemAvailable) / MemTotal;
        }

        return std::numeric_limits<double>::quiet_NaN();
    }
    else
    {
        sysinfo(&info);
        return 100.0f * (info.totalram - info.freeram) / info.totalram;
    }
}

int HardwareMeasure::read_meminfo(int *MemTotal, int *MemAvailable)
{
    FILE *file_handle;
    const char * meminfo_file ="/proc/meminfo";
    char buffer[128];
    int len = 0;
    char *p1;
    file_handle = fopen(meminfo_file,"r");

    if (file_handle == NULL)
    {
        return -1;
    }

    while ( fgets(buffer,sizeof(buffer) - 1, file_handle) != NULL)
    {
        p1 = strchr(buffer, ':');

        if (p1 == NULL)
        {
            continue;
        }

        if (! strncmp(buffer,"MemTotal", p1 - buffer))
        {
            char mem_total[256];
            sscanf(p1+1,"%s%*s",mem_total);
            len = strlen(mem_total);
            *(mem_total+len) = ' ';
            sscanf(p1+1,"%*s%s",mem_total+len+1);
            sscanf(mem_total, "%d kB", MemTotal);
        }
        else if (! strncmp(buffer,"MemAvailable", p1 - buffer))
        {
            char mem_available[256];
            sscanf(p1,"%*s%s",mem_available);
            len = strlen(mem_available);
            *(mem_available+len) = ' ';
            sscanf(p1+1,"%*s%s",mem_available+len+1);
            sscanf(mem_available, "%d kB", MemAvailable);
            break;
        }
    }
    fclose(file_handle);
    return 0;
}

double HardwareMeasure::GetCPURate()
{
    glibtop_cpu cpu;

    unsigned long used = 0, total = 0, dt = 0;

    double cpu_rate = 0;

    glibtop_get_cpu(&cpu);

    used  = (unsigned long)(cpu.user + cpu.nice + cpu.sys);
    total = (unsigned long)cpu.total;

    dt = total - cpu_last_total;

    if (dt != 0)
        cpu_rate = 100.0 * (double)(used - cpu_last_used) / (double)dt;
    else
        cpu_rate = 0;

    cpu_last_used  = used;
    cpu_last_total = total;

    return cpu_rate;
}

double HardwareMeasure::GetNvidiaField(const std::string& gpu_index, int field)
{
    std::lock_guard<std::mutex> lock(nvidia_mutex);

    const auto now = std::chrono::steady_clock::now();

    if(!nvidia_valid || nvidia_cached_index != gpu_index || now - nvidia_stamp > std::chrono::seconds(1))
    {
        nvidia_stamp        = now;
        nvidia_valid        = true;
        nvidia_cached_index = gpu_index;
        for(double& v : nvidia_values)
        {
            v = std::numeric_limits<double>::quiet_NaN();
        }

        std::string result;
        std::string cmd = "nvidia-smi --query-gpu=temperature.gpu,utilization.gpu,utilization.memory,memory.used,memory.free --format=csv,noheader,nounits -i " + gpu_index;

        FILE *pipe = popen(cmd.c_str(), "r");
        if (pipe)
        {
            char line[128];
            while (fgets(line, sizeof(line), pipe) != NULL)
            {
                result += line;
            }
            pclose(pipe);
        }

        size_t pos = 0;
        for(int i = 0; i < 5 && pos <= result.size(); i++)
        {
            size_t comma = result.find(',', pos);
            std::string tok = result.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);

            try
            {
                nvidia_values[i] = std::stod(tok);
            }
            catch(...)
            {
                nvidia_values[i] = std::numeric_limits<double>::quiet_NaN();
            }

            if(comma == std::string::npos)
            {
                break;
            }
            pos = comma + 1;
        }
    }

    return nvidia_values[field];
}

void HardwareMeasure::AddNvidiaGPUMeasurements()
{
    char line[128];
    std::string result;
    std::string cmd = "nvidia-smi --query-gpu=gpu_name,index --format=csv,noheader";

    FILE *pipe = popen(cmd.c_str(), "r");
    if (!pipe)
    {
        return;
    }

    while (!feof(pipe))
    {
        if (fgets(line, 128, pipe) != NULL)
        {
            result += line;
        }
    }

    pclose(pipe);

    if (result.empty())
    {
        printf("[OpenRGBHardwareSyncPlugin] GPU not found\n");
        return;
    }
    else
    {
        printf("[OpenRGBHardwareSyncPlugin] GPU found: %s\n", result.c_str());
    }

    // extract GPU name and index
    std::string gpu_name = result.substr(0, result.find(","));
    std::string gpu_index = result.substr(result.find(",") + 1, result.length());

    printf("[OpenRGBHardwareSyncPlugin] gpu_index: %s\n", gpu_index.c_str());

    Hardware GPU;

    GPU.TrackDeviceName = gpu_name;

    std::string gpu_id;

    try
    {
        gpu_id = std::to_string(std::stoi(gpu_index));    /* the index must be numeric */
    }
    catch(const std::invalid_argument& e)
    {
        printf("[OpenRGBHardwareSyncPlugin] ERROR: %s\n", e.what());
        return;
    }

    // create list of features and query tags
    std::vector<std::string> features = {"temperature.gpu", "utilization.gpu", "utilization.memory", "memory.used", "memory.free"};
    
    for (size_t fi = 0; fi < features.size(); fi++)
    {
        const std::string& feature = features[fi];
        HardwareFeature gpu_feature;
        gpu_feature.Name = feature;
        gpu_feature.Identifier = "nvidia/" + gpu_id + "/" + feature;

        const int field = (int)fi;
        gpu_feature.GetMeasure = [this, gpu_index, field]()
        {
            return GetNvidiaField(gpu_index, field);
        };

        GPU.features.push_back(gpu_feature);
    }

    HardwareList.push_back(GPU);
}

void HardwareMeasure::AddLoadAverages()
{
    Hardware LoadAverages;
    LoadAverages.TrackDeviceName = "Load Averages";

    static const char* const windows[3] = {"1min", "5min", "15min"};

    for(int i = 0; i < 3; i++)
    {
        HardwareFeature load_feature;
        load_feature.Name       = std::string("Load ") + windows[i];
        load_feature.Identifier = std::string("loadavg/") + windows[i];
        load_feature.GetMeasure = [this, i](){return GetLoadAverage(i);};
        LoadAverages.features.push_back(load_feature);
    }

    HardwareList.push_back(LoadAverages);
}

double HardwareMeasure::GetLoadAverage(int index)
{
    double loadavg[3];
    if (getloadavg(loadavg, 3) != -1)
    {
        return loadavg[index];
    }
    else
    {
        return std::numeric_limits<double>::quiet_NaN();
    }
}

#endif

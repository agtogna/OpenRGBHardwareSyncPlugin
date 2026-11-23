/*---------------------------------------------------------*\
| OpenRGBHardwareSyncPlugin.cpp                             |
|                                                           |
|   OpenRGB Hardware Sync Plugin                            |
|                                                           |
|   This file is part of the OpenRGB Hardware Sync Plugin   |
|   project                                                 |
|   SPDX-License-Identifier: GPL-2.0-or-later               |
\*---------------------------------------------------------*/

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <QThread>
#include "LogManager.h"
#include "OpenRGBHardwareSyncPlugin.h"
#include "ResourceManagerCallback.h"
#include "MeasureEntry.h"

OpenRGBPluginAPIInterface*  OpenRGBHardwareSyncPlugin::api  = nullptr;
HardwareMeasure*            OpenRGBHardwareSyncPlugin::hm   = nullptr;

OpenRGBHardwareSyncPlugin::~OpenRGBHardwareSyncPlugin()
{
    if(hm)
    {
        delete hm;
    }
}

/*---------------------------------------------------------*\
| Plugin Information                                        |
\*---------------------------------------------------------*/
OpenRGBPluginInfo OpenRGBHardwareSyncPlugin::GetPluginInfo()
{
    OpenRGBPluginInfo info;

    info.Name           = PROJECT_NAME;
    info.Description    = PROJECT_DESC;
    info.Version        = VERSION_STRING;
    info.Commit         = GIT_COMMIT_ID;
    info.URL            = PROJECT_URL;
    info.Location       = OPENRGB_PLUGIN_LOCATION_TOP;
    info.Label          = "Hardware Sync";
    info.TabIconString  = "Hardware Sync";

    info.TabIcon.load(":/OpenRGBHardwareSyncPlugin.png");
    info.Icon.load(":/OpenRGBHardwareSyncPlugin.png");

    return info;
}

unsigned int OpenRGBHardwareSyncPlugin::GetPluginAPIVersion()
{
    return OPENRGB_PLUGIN_API_VERSION;
}

/*---------------------------------------------------------*\
| Plugin Functionality                                      |
\*---------------------------------------------------------*/
void OpenRGBHardwareSyncPlugin::Load(OpenRGBPluginAPIInterface* api_interface_ptr)
{
    /*-----------------------------------------------------*\
    | Store API interface pointer                           |
    \*-----------------------------------------------------*/
    api = api_interface_ptr;

    /*-----------------------------------------------------*\
    | Log initial messages                                  |
    \*-----------------------------------------------------*/
    LOG_INFO("[OpenRGBHardwareSyncPlugin] version %s (%s), build date %s", VERSION_STRING, GIT_COMMIT_ID, GIT_COMMIT_DATE);

    try
    {
        hm = new HardwareMeasure();
    }
    catch(...)
    {
        LOG_ERROR("[OpenRGBHardwareSyncPlugin] Failed to initialize the hardware measures, the plugin is disabled.");
        hm       = nullptr;
        can_load = false;
        return;
    }

#ifdef _WIN32
    /*-----------------------------------------------------*\
    | On Windows the plugin works if the metrics endpoint   |
    | answers with a compatible schema, or if the LHWM      |
    | fallback is available. Otherwise the tab explains why |
    | and the plugin stays inert instead of failing         |
    \*-----------------------------------------------------*/
    can_load = hm->IsAvailable();

    if(can_load)
    {
        LOG_INFO("[OpenRGBHardwareSyncPlugin] %s", hm->GetStatus().c_str());
    }
    else
    {
        LOG_WARNING("[OpenRGBHardwareSyncPlugin] No sensor source: %s", hm->GetStatus().c_str());
    }
#endif
}

QWidget* OpenRGBHardwareSyncPlugin::GetWidget()
{
    if(can_load)
    {
        api->WaitForDetection();

        ui = new HardwareSyncMainPage(nullptr);

        /*-----------------------------------------------------*\
        | A profile may have loaded before the ui existed: apply |
        | its measures now, then stop holding them aside         |
        \*-----------------------------------------------------*/
        if(!measures_passthrough.is_null())
        {
            ui->LoadMeasures(measures_passthrough);
            measures_passthrough = nlohmann::json();
        }

        return ui;
    }
    else
    {
        QLabel* label = new QLabel(
            "<h1>Cannot load the plugin.</h1>"
            "<p>" + QString::fromStdString(hm ? hm->GetStatus() : std::string()).toHtmlEscaped() + "</p>"
            "<p>Either start the metrics endpoint (see <i>endpoint_url</i> under <i>HardwareSync</i> in OpenRGB.json), or enable <i>lhwm_fallback</i> and make sure <i>lhwm-wrapper.dll</i> is available.</p>"
            "<p>The DLL is also bundled in the plugin repo under <b>dependencies/lhwm-cpp-wrapper/x64/Release/</b>; prefer that copy. "
            "Only download it from a source you trust, and verify its checksum.</p>"
            "<p>Place this DLL inside  <b>" + QCoreApplication::applicationDirPath().toHtmlEscaped() +  "</b> and restart OpenRGB, or click Retry.</p>"
        );

        label->setTextFormat(Qt::RichText);
        label->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::TextSelectableByMouse);
        label->setOpenExternalLinks(true);
        label->setWordWrap(true);

        QPushButton* retry = new QPushButton("Retry");

        container = new QWidget();
        QVBoxLayout* layout = new QVBoxLayout(container);
        layout->addWidget(label);
        layout->addWidget(retry, 0, Qt::AlignLeft);
        layout->addStretch();

#ifdef _WIN32
        connect(retry, &QPushButton::clicked, container, [this, label, retry, layout]()
        {
            if(hm && (hm->Retry() || hm->IsAvailable()))
            {
                can_load = true;

                api->WaitForDetection();

                ui = new HardwareSyncMainPage(nullptr);

                if(!measures_passthrough.is_null())
                {
                    ui->LoadMeasures(measures_passthrough);
                    measures_passthrough = nlohmann::json();
                }

                layout->removeWidget(label);
                layout->removeWidget(retry);
                label->deleteLater();
                retry->deleteLater();

                layout->addWidget(ui);
            }
            else if(hm)
            {
                label->setText(
                    "<h1>Cannot load the plugin.</h1>"
                    "<p>" + QString::fromStdString(hm->GetStatus()).toHtmlEscaped() + "</p>"
                );
            }
        });
#endif

        return container;
    }
}

QMenu* OpenRGBHardwareSyncPlugin::GetTrayMenu()
{
    return nullptr;
}

void OpenRGBHardwareSyncPlugin::Unload()
{
    if(ui)
    {
        ui->StopAll();
    }

    LOG_INFO("[OpenRGBHardwareSyncPlugin] Unloaded.");
}

void OpenRGBHardwareSyncPlugin::OnProfileAboutToLoad()
{
    if(!ui)
    {
        measures_passthrough = nlohmann::json();
        return;
    }

    if(QThread::currentThread() == this->thread())
    {
        ui->Clear();
    }
    else
    {
        QMetaObject::invokeMethod(ui, [=](){ui->Clear();}, Qt::BlockingQueuedConnection);
    }
}

void OpenRGBHardwareSyncPlugin::OnProfileLoad(nlohmann::json profile_data)
{
    if(profile_data.contains("measures"))
    {
        json measures_data = profile_data["measures"];

        /*-----------------------------------------------------*\
        | No sensor source, so no ui: keep the saved measures   |
        | untouched so saving the profile does not lose them    |
        \*-----------------------------------------------------*/
        if(!ui)
        {
            measures_passthrough = measures_data;
            return;
        }

        if(QThread::currentThread() == this->thread())
        {
            ui->LoadMeasures(measures_data);
        }
        else
        {
            QMetaObject::invokeMethod(ui, [=](){ui->LoadMeasures(measures_data);}, Qt::QueuedConnection);
        }
    }
}

nlohmann::json OpenRGBHardwareSyncPlugin::OnProfileSave()
{
    nlohmann::json profile_data;

    if(!ui)
    {
        if(!measures_passthrough.is_null())
        {
            profile_data["measures"] = measures_passthrough;
        }

        return(profile_data);
    }

    std::vector<nlohmann::json> v;

    for(MeasureEntry* measure: ui->GetMeasures())
    {
        v.push_back(measure->ToJson());
    }

    profile_data["measures"] = v;

    return(profile_data);
}

unsigned char* OpenRGBHardwareSyncPlugin::OnSDKCommand(unsigned int /*pkt_id*/, unsigned char * /*pkt_data*/, unsigned int * /*pkt_size*/)
{
    return(NULL);
}

/*---------------------------------------------------------*\
| Update Signals                                            |
\*---------------------------------------------------------*/
void OpenRGBHardwareSyncPlugin::ProfileManagerUpdated(unsigned int /*update_reason*/)
{

}

void OpenRGBHardwareSyncPlugin::ResourceManagerUpdated(unsigned int update_reason)
{
    /*-----------------------------------------------------*\
    | Detection start comes before OpenRGB frees its        |
    | controllers: park the LED threads now, from any       |
    | thread. The device list refresh restarts them.        |
    \*-----------------------------------------------------*/
    if(update_reason == RESOURCEMANAGER_UPDATE_REASON_DETECTION_STARTED)
    {
        MeasureEntry::SuspendAll();
        return;
    }

    if(!ui)
    {
        return;
    }

    switch(update_reason)
    {
        case RESOURCEMANAGER_UPDATE_REASON_DEVICE_LIST_UPDATED:
            if(QThread::currentThread() == this->thread())
            {
                ui->RefreshDevicesLists();
            }
            else
            {
                QMetaObject::invokeMethod(ui, "RefreshDevicesLists", Qt::BlockingQueuedConnection);
            }
            break;
    }
}

void OpenRGBHardwareSyncPlugin::SettingsManagerUpdated(unsigned int /*update_reason*/)
{

}
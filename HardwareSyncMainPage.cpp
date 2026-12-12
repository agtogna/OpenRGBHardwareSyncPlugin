#include "HardwareSyncMainPage.h"
#include "TabHeader.h"
#include <QToolButton>
#include <QMainWindow>
#include <QAction>
#include <QMenu>
#include <QDialog>
#include <QDialogButtonBox>
#include <QVBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QCheckBox>
#include <QTableWidget>
#include <QHeaderView>
#include <QTimer>
#include <cmath>
#include "OpenRGBHardwareSyncPlugin.h"

HardwareSyncMainPage::HardwareSyncMainPage(QWidget *parent) :
    QWidget(parent),
    ui(new Ui::HardwareSyncMainPage)
{
    ui->setupUi(this);

    /*-----------------------------------------------------*\
    | Remove intial dummy tabs                              |
    \*-----------------------------------------------------*/
    ui->tabs->clear();

    /*-----------------------------------------------------*\
    | Define tab style + settings                           |
    \*-----------------------------------------------------*/
    ui->tabs->setTabsClosable(true);
    ui->tabs->tabBar()->setStyleSheet("QTabBar::tab:hover {text-decoration: underline;}");

    QMenu* main_menu = new QMenu(this);

    QLabel* no_measure = new QLabel("You have no measure.\n You can add one by clicking the HWSync button.");
    no_measure->setAlignment(Qt::AlignCenter);

    /*-----------------------------------------------------*\
    | First tab: add button                                 |
    \*-----------------------------------------------------*/
    QPushButton* main_menu_button = new QPushButton();
    main_menu_button->setText("HWSync");
    ui->tabs->addTab(no_measure, QString(""));
    ui->tabs->tabBar()->setTabButton(0, QTabBar::RightSide, main_menu_button);
    ui->tabs->setTabEnabled(0, false);
    main_menu_button->setMenu(main_menu);

    QAction* new_measure = new QAction("New measure", this);
    connect(new_measure, &QAction::triggered, this, &HardwareSyncMainPage::AddTabSlot);
    main_menu->addAction(new_measure);

    QAction* live_readings = new QAction("Live readings...", this);
    connect(live_readings, &QAction::triggered, this, &HardwareSyncMainPage::OpenLiveReadings);
    main_menu->addAction(live_readings);

#ifdef _WIN32
    QAction* sensor_settings = new QAction("Sensor source settings...", this);
    connect(sensor_settings, &QAction::triggered, this, &HardwareSyncMainPage::OpenSensorSettings);
    main_menu->addAction(sensor_settings);
#endif

    for(QWidget *w : QApplication::topLevelWidgets())
    {
        if(QMainWindow* mainWin = qobject_cast<QMainWindow*>(w))
        {
            QAction* actionLightsOff = mainWin->findChild<QAction *>("ActionLightsOff");

            if(actionLightsOff)
            {
                connect(actionLightsOff, SIGNAL(triggered()), this, SLOT(OnStopMeasures()));
                break;
            }
        }
    }
}

HardwareSyncMainPage::~HardwareSyncMainPage()
{
    delete ui;
}

void HardwareSyncMainPage::OpenLiveReadings()
{
    /*-----------------------------------------------------*\
    | Non-modal table of every available sensor and its     |
    | current value, refreshed once per second              |
    \*-----------------------------------------------------*/
    HardwareMeasure* hm = OpenRGBHardwareSyncPlugin::hm;

    if(!hm)
    {
        return;
    }

    QDialog* dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle("Hardware Sync - live readings");
    dialog->resize(700, 500);

    QVBoxLayout* layout = new QVBoxLayout(dialog);

    QLineEdit* filter = new QLineEdit();
    filter->setPlaceholderText("Filter (hardware, sensor or id)");
    layout->addWidget(filter);

    QTableWidget* table = new QTableWidget(dialog);
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels({"Hardware", "Sensor", "Value"});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);

    /*-----------------------------------------------------*\
    | Populate rows once, keep a copy of the sensor list    |
    \*-----------------------------------------------------*/
    std::vector<Hardware> devices = hm->GetAvailableDevices();

    struct Row { size_t dev; size_t feat; };
    std::vector<Row> rows;

    for(size_t d = 0; d < devices.size(); d++)
    {
        for(size_t f = 0; f < devices[d].features.size(); f++)
        {
            rows.push_back({d, f});
        }
    }

    table->setRowCount((int)rows.size());

    for(size_t r = 0; r < rows.size(); r++)
    {
        const Hardware& hw        = devices[rows[r].dev];
        const HardwareFeature& ft = hw.features[rows[r].feat];

        table->setItem((int)r, 0, new QTableWidgetItem(QString::fromStdString(hw.TrackDeviceName)));
        table->setItem((int)r, 1, new QTableWidgetItem(QString::fromStdString(ft.Name)));
        table->setItem((int)r, 2, new QTableWidgetItem());
        table->item((int)r, 1)->setToolTip(QString::fromStdString(ft.Identifier));
    }

    table->resizeColumnToContents(0);
    table->setColumnWidth(1, 300);

    auto refresh = [=]()
    {
        for(size_t r = 0; r < rows.size(); r++)
        {
            if(table->isRowHidden((int)r))
            {
                continue;
            }

            double v = hm->GetMeasure(devices[rows[r].dev].features[rows[r].feat]);
            const QString text = QString::fromStdString(FormatMeasure(v, 2));
            QTableWidgetItem* item = table->item((int)r, 2);

            if(item->text() != text)
            {
                item->setText(text);
            }
        }
    };

    refresh();

    QTimer* timer = new QTimer(dialog);
    connect(timer, &QTimer::timeout, dialog, refresh);
    timer->start(1000);

    connect(filter, &QLineEdit::textChanged, dialog, [=](const QString& text)
    {
        for(size_t r = 0; r < rows.size(); r++)
        {
            const Hardware& hw        = devices[rows[r].dev];
            const HardwareFeature& ft = hw.features[rows[r].feat];

            QString hay = QString::fromStdString(hw.TrackDeviceName + " " + ft.Name + " " + ft.Identifier);
            table->setRowHidden((int)r, !hay.contains(text, Qt::CaseInsensitive));
        }
    });

    dialog->show();
}

#ifdef _WIN32
void HardwareSyncMainPage::OpenSensorSettings()
{
    nlohmann::json settings = HardwareMeasure::WithSettingsDefaults(OpenRGBHardwareSyncPlugin::api->GetSettings("HardwareSync"));

    std::string url = settings["endpoint_url"].get<std::string>();
    bool fallback   = settings["lhwm_fallback"].get<bool>();

    QDialog dialog(this);
    dialog.setWindowTitle("Sensor source settings");

    QVBoxLayout* layout = new QVBoxLayout(&dialog);

    HardwareMeasure* hm = OpenRGBHardwareSyncPlugin::hm;
    QString current_text = "Current source: " + (hm ? QString::fromStdString(hm->GetStatus()) : QString("none"));
    const std::string poll_info = hm ? hm->GetPollInfo() : std::string();
    if(!poll_info.empty())
    {
        current_text += "\n" + QString::fromStdString(poll_info);
    }
    QLabel* current = new QLabel(current_text);
    current->setWordWrap(true);
    current->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(current);

    layout->addWidget(new QLabel("Metrics endpoint URL (Prometheus text format):"));
    QLineEdit* url_edit = new QLineEdit(QString::fromStdString(url));
    layout->addWidget(url_edit);

    QCheckBox* fallback_box = new QCheckBox("Use LibreHardwareMonitor (lhwm-wrapper.dll) if the endpoint is unreachable");
    fallback_box->setChecked(fallback);
    layout->addWidget(fallback_box);


    layout->addWidget(new QLabel("When disabled, LibreHardwareMonitor is never loaded.\nRestart OpenRGB to apply changes."));

    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if(dialog.exec() == QDialog::Accepted)
    {
        QString new_url = url_edit->text().trimmed();

        settings["endpoint_url"]  = new_url.isEmpty() ? std::string(HWSYNC_DEFAULT_ENDPOINT) : new_url.toStdString();
        settings["lhwm_fallback"] = fallback_box->isChecked();

        OpenRGBHardwareSyncPlugin::api->SetSettings("HardwareSync", settings);
        OpenRGBHardwareSyncPlugin::api->SaveSettings();
    }
}
#endif

void HardwareSyncMainPage::AddTabSlot()
{
    AddMeasure(new MeasureEntry(this));
}

void HardwareSyncMainPage::StopAll()
{
    for(MeasureEntry* measure: measures)
    {
        measure->Stop();
    }
}

void HardwareSyncMainPage::Clear()
{
    StopAll();

    while(!measures.empty())
    {
        MeasureEntry* measure = measures.back();
        int tab_idx = ui->tabs->indexOf(measure);
        if(tab_idx >= 0)
        {
            ui->tabs->removeTab(tab_idx);
        }
        measures.pop_back();
        delete measure;
    }
}

void HardwareSyncMainPage::LoadMeasures(json measure_list)
{
    for(json measure : measure_list)
    {
        try
        {
            AddMeasure(MeasureEntry::FromJson(this, measure));
        }
        catch(const std::exception&)
        {
            continue;
        }
    }
}

std::vector<MeasureEntry*> HardwareSyncMainPage::GetMeasures()
{
    return measures;
}

void HardwareSyncMainPage::InitDevicesList()
{
    for(MeasureEntry* measure: measures)
    {
        measure->InitDevicesList();
    }
}

void HardwareSyncMainPage::RefreshDevicesLists()
{
    /*-----------------------------------------------------*\
    | Save the running state and the enabled devices of     |
    | each measure before refreshing                        |
    \*-----------------------------------------------------*/
    std::vector<bool> was_running;
    std::vector<json> saved_devices;

    for(MeasureEntry* measure: measures)
    {
        was_running.push_back(measure->IsRunning());
        saved_devices.push_back(measure->SaveDevices());
    }
    
    /*-----------------------------------------------------*\
    | Stop all measures temporarily to safely clear and     |
    | reinitialize device lists                             |
    \*-----------------------------------------------------*/
    StopAll();
    
    for(MeasureEntry* measure: measures)
    {
        measure->Clear();
        measure->InitDevicesList();
    }
    
    /*-----------------------------------------------------*\
    | Restore the enabled devices and the running state     |
    | after the list update is complete                     |
    \*-----------------------------------------------------*/
    for(size_t i = 0; i < measures.size(); ++i)
    {
        measures[i]->LoadDevices(saved_devices[i]);

        if(was_running[i])
        {
            measures[i]->Start();
        }
    }
}

void HardwareSyncMainPage::AddMeasure(MeasureEntry* measure_entry_tab)
{    
    int tab_size = ui->tabs->count();

    /*-----------------------------------------------------*\
    | Insert at the end                                     |
    \*-----------------------------------------------------*/
    int tab_position = tab_size;

    std::string tab_name = measure_entry_tab->GetName();

    TabHeader* tab_header = new TabHeader();
    tab_header->Rename(QString::fromUtf8(tab_name.c_str()));

    measure_entry_tab->Rename(tab_name);

    ui->tabs->insertTab(tab_position, measure_entry_tab , "");
    ui->tabs->tabBar()->setTabButton(tab_position, QTabBar::RightSide, tab_header);

    connect(measure_entry_tab, &MeasureEntry::MeasureState, [=](bool state){
        tab_header->ToogleRunningIndicator(state);
    });

    ui->tabs->setCurrentIndex(tab_position);

    connect(measure_entry_tab, &MeasureEntry::Renamed, [=](std::string new_name){
        tab_header->Rename(QString::fromUtf8(new_name.c_str()));
    });

    connect(tab_header, &TabHeader::RenameRequest, [=](QString new_name){
        measure_entry_tab->Rename(new_name.toStdString());
    });

    connect(tab_header, &TabHeader::CloseRequest, [=](){
        int tab_idx = ui->tabs->indexOf(measure_entry_tab);

        ui->tabs->removeTab(tab_idx);

        auto it = std::find(measures.begin(), measures.end(), measure_entry_tab);
        if(it != measures.end())
        {
            measures.erase(it);
        }

        delete measure_entry_tab;
        tab_header->deleteLater();
    });

    connect(tab_header, &TabHeader::StartStopRequest, [=](){

        if(measure_entry_tab->IsRunning())
        {
            measure_entry_tab->Stop();
        }
        else
        {
            measure_entry_tab->Start();
        }
    });

    tab_header->ToogleRunningIndicator(measure_entry_tab->IsRunning());

    ui->tabs->update();

    measures.push_back(measure_entry_tab);
}

void HardwareSyncMainPage::on_start_stop_all_clicked()
{
    if(HasStartedMeasures())
    {
        for(MeasureEntry* measure: measures)
        {
            measure->Stop();
        }
    }

    else
    {
        for(MeasureEntry* measure: measures)
        {
            measure->Start();
        }
    }

}

bool HardwareSyncMainPage::HasStartedMeasures()
{
    for(MeasureEntry* measure: measures)
    {
        if(measure->IsRunning())
            return true;
    }

    return false;
}

void HardwareSyncMainPage::OnStopMeasures()
{
    for(MeasureEntry* measure: measures)
    {
        measure->Stop();
    }
}

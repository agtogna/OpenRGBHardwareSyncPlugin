#include "ControllerZoneManager.h"
#include "ControllerZoneListItemWidget.h"
#include "ui_ControllerZoneListItemWidget.h"
#include "OpenRGBPluginsFont.h"

ControllerZoneListItemWidget::ControllerZoneListItemWidget(QWidget *parent, ControllerZone* controller_zone) :
    QWidget(parent),
    ui(new Ui::ControllerZoneListItemWidget),
    controller_zone(controller_zone)
{
    ui->setupUi(this);

    ui->enabled->setFont(OpenRGBPluginsFont::GetFont());
    ui->reverse->setFont(OpenRGBPluginsFont::GetFont());
    ui->no_direct_mode_warning->setFont(OpenRGBPluginsFont::GetFont());

    ui->enabled->setText(OpenRGBPluginsFont::icon(OpenRGBPluginsFont::check));
    ui->reverse->setText(OpenRGBPluginsFont::icon(OpenRGBPluginsFont::arrows_exchange));
    ui->no_direct_mode_warning->setText(OpenRGBPluginsFont::icon(OpenRGBPluginsFont::danger));

    ui->zone_name->setText(QString::fromStdString(controller_zone->display_name()));
    ui->percentage_fill->setChecked(controller_zone->is_percentage_fill);
    ui->enabled->setChecked(controller_zone->enabled);
    ui->no_direct_mode_warning->setVisible(!ControllerZoneManager::SupportsDirectMode(controller_zone->controller));
    ui->brightness->setVisible(false);
}

ControllerZoneListItemWidget::~ControllerZoneListItemWidget()
{
    delete ui;
}

void ControllerZoneListItemWidget::setPercentageFill(bool percentage_fill)
{
    ui->percentage_fill->setChecked(percentage_fill);
}

void ControllerZoneListItemWidget::setEnabled(bool state)
{
    ui->enabled->setChecked(state);
}

void ControllerZoneListItemWidget::setReverse(bool state)
{
    ui->reverse->setChecked(state);
}

void ControllerZoneListItemWidget::setBrightness(int value)
{
    ui->brightness->setValue(value);
}

void ControllerZoneListItemWidget::showBrightnessSlider(bool state)
{
    ui->brightness->setVisible(state);
}

void ControllerZoneListItemWidget::on_enabled_toggled(bool state)
{
    controller_zone->enabled = state;
    UpdateCheckState();
}

void ControllerZoneListItemWidget::on_percentage_fill_toggled(bool state)
{
    controller_zone->is_percentage_fill = state;
}

void ControllerZoneListItemWidget::on_brightness_valueChanged(int value)
{
    controller_zone->brightness = value;
}

void ControllerZoneListItemWidget::on_reverse_toggled(bool state)
{
    controller_zone->reverse = state;
}

void ControllerZoneListItemWidget::UpdateCheckState()
{
    ui->enabled->setText(
                ui->enabled->isChecked()?
                    OpenRGBPluginsFont::icon(OpenRGBPluginsFont::check_o):
                    OpenRGBPluginsFont::icon(OpenRGBPluginsFont::check)
                    );
}

// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PohonMC Launcher - Minecraft Launcher
 *  Copyright (C) 2026 PohonMC contributors
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "PohonRelayPage.h"

#include <QCheckBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>

#include "Application.h"
#include "settings/SettingsObject.h"

PohonRelayPage::PohonRelayPage(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("pohonRelayPage"));
    auto* layout = new QVBoxLayout(this);

    m_descriptionLabel = new QLabel(this);
    m_descriptionLabel->setWordWrap(true);
    layout->addWidget(m_descriptionLabel);

    m_enabledCheckBox = new QCheckBox(this);
    layout->addWidget(m_enabledCheckBox);

    auto* form = new QFormLayout();
    m_hostLabel = new QLabel(this);
    m_hostEdit = new QLineEdit(this);
    m_hostEdit->setPlaceholderText(QStringLiteral("relay.example.com"));
    m_hostLabel->setBuddy(m_hostEdit);
    form->addRow(m_hostLabel, m_hostEdit);

    m_portLabel = new QLabel(this);
    m_portSpinBox = new QSpinBox(this);
    m_portSpinBox->setRange(1, 65535);
    m_portLabel->setBuddy(m_portSpinBox);
    form->addRow(m_portLabel, m_portSpinBox);

    m_tokenLabel = new QLabel(this);
    m_tokenEdit = new QLineEdit(this);
    m_tokenEdit->setEchoMode(QLineEdit::Password);
    m_tokenLabel->setBuddy(m_tokenEdit);
    form->addRow(m_tokenLabel, m_tokenEdit);

    m_tokenWarningLabel = new QLabel(this);
    m_tokenWarningLabel->setWordWrap(true);
    form->addRow(QString(), m_tokenWarningLabel);

    layout->addLayout(form);
    layout->addStretch();

    connect(m_enabledCheckBox, &QCheckBox::toggled, this, &PohonRelayPage::updateEnabledState);

    retranslate();
    loadSettings();
}

bool PohonRelayPage::apply()
{
    auto settings = APPLICATION->settings();
    settings->set("PohonRelayEnabled", m_enabledCheckBox->isChecked());
    settings->set("PohonRelayHost", m_hostEdit->text().trimmed());
    settings->set("PohonRelayControlPort", m_portSpinBox->value());
    settings->set("PohonRelayToken", m_tokenEdit->text());
    return true;
}

void PohonRelayPage::loadSettings()
{
    auto settings = APPLICATION->settings();
    m_enabledCheckBox->setChecked(settings->get("PohonRelayEnabled").toBool());
    m_hostEdit->setText(settings->get("PohonRelayHost").toString());
    m_portSpinBox->setValue(settings->get("PohonRelayControlPort").toInt());
    m_tokenEdit->setText(settings->get("PohonRelayToken").toString());
    updateEnabledState();
}

void PohonRelayPage::updateEnabledState()
{
    const bool enabled = m_enabledCheckBox->isChecked();
    m_hostEdit->setEnabled(enabled);
    m_portSpinBox->setEnabled(enabled);
    m_tokenEdit->setEnabled(enabled);
}

void PohonRelayPage::retranslate()
{
    m_descriptionLabel->setText(
        tr("PohonRelay makes a world you opened to LAN reachable from the internet through a relay server, "
           "without port forwarding or mods. When you click \"Open to LAN\" in game, the launcher connects to the relay "
           "and shows the public address that other players can join with vanilla Minecraft.\n\n"
           "PohonRelay is off by default. To use it, check the box below and enter the address of your relay. "
           "The change applies the next time you open a world to LAN. Turning it off closes any open tunnel."));
    m_enabledCheckBox->setText(tr("Share LAN worlds through the relay"));
    m_hostLabel->setText(tr("Relay host:"));
    m_portLabel->setText(tr("Control port:"));
    m_tokenLabel->setText(tr("Token (optional):"));
    m_tokenWarningLabel->setText(
        tr("Warning: the connection to the relay is not encrypted. The token is sent as plain text and can be read "
           "on the way, so do not use a password that you use anywhere else."));
}

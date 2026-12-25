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

#include "PohonRelayDialog.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

#include "Application.h"
#include "relay/RelayManager.h"

namespace {
QHash<QString, QPointer<PohonRelayDialog>>& openDialogs()
{
    static QHash<QString, QPointer<PohonRelayDialog>> dialogs;
    return dialogs;
}
}  // namespace

void PohonRelayDialog::showTunnel(const QString& instanceId, const QString& instanceName, const QString& domain)
{
    QPointer<PohonRelayDialog>& dialog = openDialogs()[instanceId];
    if (!dialog)
        dialog = new PohonRelayDialog(instanceId);

    dialog->setTunnel(instanceName, domain);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void PohonRelayDialog::markTunnelClosed(const QString& instanceId, const QString& reason)
{
    if (auto dialog = openDialogs().value(instanceId))
        dialog->setClosed(reason);
}

PohonRelayDialog::PohonRelayDialog(const QString& instanceId, QWidget* parent) : QDialog(parent), m_instanceId(instanceId)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setModal(false);
    setMinimumWidth(420);

    auto* layout = new QVBoxLayout(this);

    m_statusLabel = new QLabel(this);
    m_statusLabel->setWordWrap(true);
    // The close reason can contain text from the relay; never interpret it as HTML.
    m_statusLabel->setTextFormat(Qt::PlainText);
    layout->addWidget(m_statusLabel);

    m_domainEdit = new QLineEdit(this);
    m_domainEdit->setReadOnly(true);
    layout->addWidget(m_domainEdit);

    auto* buttons = new QHBoxLayout();
    m_copyButton = new QPushButton(tr("Copy"), this);
    m_stopButton = new QPushButton(tr("Stop"), this);
    m_closeButton = new QPushButton(tr("Close"), this);
    buttons->addWidget(m_copyButton);
    buttons->addWidget(m_stopButton);
    buttons->addStretch();
    buttons->addWidget(m_closeButton);
    layout->addLayout(buttons);

    connect(m_copyButton, &QPushButton::clicked, this, &PohonRelayDialog::copyDomain);
    connect(m_stopButton, &QPushButton::clicked, this, &PohonRelayDialog::stopTunnel);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::close);
}

void PohonRelayDialog::setTunnel(const QString& instanceName, const QString& domain)
{
    setWindowTitle(tr("PohonRelay - %1").arg(instanceName));
    m_statusLabel->setText(tr("Your LAN world is public at:"));
    m_domainEdit->setText(domain);
    m_stopButton->setEnabled(true);
}

void PohonRelayDialog::setClosed(const QString& reason)
{
    m_statusLabel->setText(tr("The tunnel is closed: %1\nThis address no longer works:").arg(reason));
    m_stopButton->setEnabled(false);
}

void PohonRelayDialog::copyDomain()
{
    QGuiApplication::clipboard()->setText(m_domainEdit->text());
}

void PohonRelayDialog::stopTunnel()
{
    APPLICATION->relayManager()->stopTunnel(m_instanceId);
    close();
}

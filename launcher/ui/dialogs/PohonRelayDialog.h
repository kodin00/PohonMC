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

#pragma once

#include <QDialog>
#include <QString>

class QLabel;
class QLineEdit;
class QPushButton;

//! Modeless dialog that shows the public address of an instance's PohonRelay tunnel.
class PohonRelayDialog : public QDialog {
    Q_OBJECT

   public:
    //! Shows the dialog for the instance, reusing and raising an existing one.
    static void showTunnel(const QString& instanceId, const QString& instanceName, const QString& domain);
    //! Marks the instance's dialog as closed, if one is open.
    static void markTunnelClosed(const QString& instanceId, const QString& reason);

   private:
    explicit PohonRelayDialog(const QString& instanceId, QWidget* parent = nullptr);

    void setTunnel(const QString& instanceName, const QString& domain);
    void setClosed(const QString& reason);
    void copyDomain();
    void stopTunnel();

    QString m_instanceId;
    QLabel* m_statusLabel;
    QLineEdit* m_domainEdit;
    QPushButton* m_copyButton;
    QPushButton* m_stopButton;
    QPushButton* m_closeButton;
};

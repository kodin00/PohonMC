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

#include <QWidget>

#include "ui/pages/BasePage.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;

class PohonRelayPage : public QWidget, public BasePage {
    Q_OBJECT

   public:
    explicit PohonRelayPage(QWidget* parent = nullptr);

    QString displayName() const override { return tr("PohonRelay"); }
    QIcon icon() const override { return QIcon::fromTheme("proxy"); }
    QString id() const override { return "pohonrelay-settings"; }
    bool apply() override;
    void retranslate() override;

   private:
    void loadSettings();
    void updateEnabledState();

    QLabel* m_descriptionLabel;
    QCheckBox* m_enabledCheckBox;
    QLabel* m_hostLabel;
    QLineEdit* m_hostEdit;
    QLabel* m_portLabel;
    QSpinBox* m_portSpinBox;
    QLabel* m_tokenLabel;
    QLineEdit* m_tokenEdit;
    QLabel* m_tokenWarningLabel;
};

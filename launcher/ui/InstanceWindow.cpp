// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *  Copyright (C) 2023 TheKodeToad <TheKodeToad@proton.me>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "InstanceWindow.h"
#include "Application.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

#include "ui/widgets/PageContainer.h"

#include "InstancePageProvider.h"

#include "icons/IconList.h"

InstanceWindow::InstanceWindow(BaseInstance* instance, QWidget* parent) : QMainWindow(parent), m_instance(instance)
{
    setAttribute(Qt::WA_DeleteOnClose);
    const bool embedded = parent != nullptr;
    if (embedded) {
        setWindowFlags(Qt::Widget);
        setObjectName(QStringLiteral("instanceEditor"));
    } else {
        setWindowIcon(APPLICATION->icons()->getIcon(m_instance->iconKey()));
        setWindowTitle(tr("Console window for %1").arg(m_instance->name()));
    }

    InstancePageProvider provider(m_instance);
    m_container = new PageContainer(&provider, embedded ? QStringLiteral("version") : QStringLiteral("console"), this);
    m_container->setParentContainer(this);
    setContentsMargins(0, 0, 0, 0);
    if (embedded) {
        auto* content = new QWidget(this);
        content->setAutoFillBackground(true);
        auto* layout = new QVBoxLayout(content);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        layout->addWidget(createEditorHeader());
        auto* divider = new QWidget(content);
        divider->setBackgroundRole(QPalette::Mid);
        divider->setAutoFillBackground(true);
        divider->setFixedHeight(1);
        layout->addWidget(divider);
        layout->addWidget(m_container, 1);
        setCentralWidget(content);
    } else {
        setCentralWidget(m_container);
    }

    // Add custom buttons to the page container layout.
    {
        auto horizontalLayout = new QHBoxLayout;
        horizontalLayout->setObjectName(QStringLiteral("horizontalLayout"));
        horizontalLayout->setContentsMargins(0, 0, 6, 6);

        auto btnHelp = new QPushButton(this);
        btnHelp->setText(tr("Help"));
        horizontalLayout->addWidget(btnHelp);
        connect(btnHelp, &QPushButton::clicked, m_container, &PageContainer::help);

        auto spacer = new QSpacerItem(40, 20, QSizePolicy::Expanding, QSizePolicy::Minimum);
        horizontalLayout->addSpacerItem(spacer);

        m_launchButton = new QToolButton(this);
        m_launchButton->setText(tr("&Launch"));
        m_launchButton->setToolTip(tr("Launch the instance"));
        m_launchButton->setPopupMode(QToolButton::MenuButtonPopup);
        m_launchButton->setMinimumWidth(80);  // HACK!!
        horizontalLayout->addWidget(m_launchButton);
        connect(m_launchButton, &QPushButton::clicked, this, [this] { APPLICATION->launch(m_instance); });

        m_killButton = new QPushButton(this);
        m_killButton->setText(tr("&Kill"));
        m_killButton->setToolTip(tr("Kill the running instance"));
        m_killButton->setShortcut(QKeySequence(tr("Ctrl+K")));
        horizontalLayout->addWidget(m_killButton);
        connect(m_killButton, &QPushButton::clicked, this, [this] { APPLICATION->kill(m_instance); });

        updateButtons();

        if (!embedded) {
            auto* closeButton = new QPushButton(tr("Close"), this);
            horizontalLayout->addWidget(closeButton);
            connect(closeButton, &QPushButton::clicked, this, &QMainWindow::close);
        }

        m_container->addButtons(horizontalLayout);

        connect(m_instance, &BaseInstance::profilerChanged, this, &InstanceWindow::updateButtons);
        connect(APPLICATION, &Application::globalSettingsApplied, this, &InstanceWindow::updateButtons);
    }

    if (!embedded) {
        auto base64State = APPLICATION->settings()->get("ConsoleWindowState").toString().toUtf8();
        restoreState(QByteArray::fromBase64(base64State));
        auto base64Geometry = APPLICATION->settings()->get("ConsoleWindowGeometry").toString().toUtf8();
        restoreGeometry(QByteArray::fromBase64(base64Geometry));
    }

    // set up instance and launch process recognition
    {
        auto launchTask = m_instance->getLaunchTask();
        instanceLaunchTaskChanged(launchTask);
        connect(m_instance, &BaseInstance::launchTaskChanged, this, &InstanceWindow::instanceLaunchTaskChanged);
        connect(m_instance, &BaseInstance::runningStatusChanged, this, &InstanceWindow::runningStateChanged);
    }

    // set up instance destruction detection
    {
        connect(m_instance, &BaseInstance::statusChanged, this, &InstanceWindow::on_instanceStatusChanged);
    }

    // add ourself as the modpack page's instance window
    {
        static_cast<ManagedPackPage*>(m_container->getPage("managed_pack"))->setInstanceWindow(this);
    }

    if (!embedded) {
        show();
    }
}

QWidget* InstanceWindow::createEditorHeader()
{
    auto* header = new QWidget(this);
    header->setBackgroundRole(QPalette::Base);
    header->setAutoFillBackground(true);

    auto* layout = new QHBoxLayout(header);
    layout->setContentsMargins(12, 8, 12, 8);
    layout->setSpacing(12);

    auto* backButton = new QToolButton(header);
    backButton->setObjectName(QStringLiteral("backToInstancesButton"));
    backButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    const auto arrow = layoutDirection() == Qt::RightToLeft ? QStringLiteral("→") : QStringLiteral("←");
    backButton->setText(tr("%1 Instances").arg(arrow));
    backButton->setToolTip(tr("Back to instances"));
    backButton->setFocusPolicy(Qt::StrongFocus);
    connect(backButton, &QToolButton::clicked, this, &QWidget::close);
    layout->addWidget(backButton);

    auto* shortcut = new QShortcut(QKeySequence::Back, this);
    shortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(shortcut, &QShortcut::activated, this, &QWidget::close);

    auto* icon = new QLabel(header);
    icon->setFixedSize(32, 32);
    layout->addWidget(icon);

    auto* title = new QLabel(header);
    title->setObjectName(QStringLiteral("instanceEditorTitle"));
    title->setTextFormat(Qt::PlainText);
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto font = title->font();
    font.setBold(true);
    if (font.pointSize() > 0) {
        font.setPointSize(font.pointSize() + 3);
    }
    title->setFont(font);
    layout->addWidget(title, 1);

    const auto updateIdentity = [this, icon, title] {
        icon->setPixmap(APPLICATION->icons()->getIcon(m_instance->iconKey()).pixmap(icon->size(), devicePixelRatioF()));
        title->setText(m_instance->name());
        title->setToolTip(m_instance->name().toHtmlEscaped());
    };
    updateIdentity();
    connect(m_instance, &BaseInstance::propertiesChanged, header, updateIdentity);
    connect(APPLICATION->icons(), &IconList::iconUpdated, header, [this, updateIdentity](const QString& key) {
        if (key == m_instance->iconKey()) {
            updateIdentity();
        }
    });
    return header;
}

void InstanceWindow::on_instanceStatusChanged(BaseInstance::Status, BaseInstance::Status newStatus)
{
    if (newStatus == BaseInstance::Status::Gone) {
        m_doNotSave = true;
        close();
    }
}

void InstanceWindow::updateButtons()
{
    m_launchButton->setEnabled(m_instance->canLaunch());
    m_killButton->setEnabled(m_instance->isRunning());

    QMenu* launchMenu = m_launchButton->menu();
    if (launchMenu)
        launchMenu->clear();
    else
        launchMenu = new QMenu(this);
    m_instance->populateLaunchMenu(launchMenu);
    m_launchButton->setMenu(launchMenu);
}

void InstanceWindow::instanceLaunchTaskChanged(LaunchTask* proc)
{
    m_proc = proc;
}

void InstanceWindow::runningStateChanged(bool running)
{
    updateButtons();
    m_container->refreshContainer();
    if (running) {
        selectPage("console");
    }
}

void InstanceWindow::closeEvent(QCloseEvent* event)
{
    if (!m_doNotSave && !m_container->prepareToClose()) {
        event->ignore();
        return;
    }

    if (isWindow()) {
        APPLICATION->settings()->set("ConsoleWindowState", QString::fromUtf8(saveState().toBase64()));
        APPLICATION->settings()->set("ConsoleWindowGeometry", QString::fromUtf8(saveGeometry().toBase64()));
    }
    emit isClosing();
    event->accept();
}

bool InstanceWindow::saveAll()
{
    return m_container->saveAll();
}

QString InstanceWindow::instanceId()
{
    return m_instance->id();
}

bool InstanceWindow::selectPage(QString pageId)
{
    return m_container->selectPage(pageId);
}

void InstanceWindow::refreshContainer()
{
    m_container->refreshContainer();
}

BasePage* InstanceWindow::selectedPage() const
{
    return m_container->selectedPage();
}

bool InstanceWindow::requestClose()
{
    return close();
}

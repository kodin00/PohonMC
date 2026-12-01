// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PohonMC Launcher - Minecraft Launcher
 *  Copyright (C) 2026 PohonMC Launcher Contributors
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

#include "MacWindowPlacement.h"

#include <QGuiApplication>
#include <QWindow>

#import <AppKit/AppKit.h>

quint32 macDisplayIdForWindow(QWindow* window) {
    if (!window || !window->isVisible() || QGuiApplication::platformName() != QStringLiteral("cocoa") || !window->handle()) {
        return 0;
    }

    @autoreleasepool {
        if (NSScreen.screens.count < 2) {
            return 0;
        }

        // Qt's Cocoa window ID is the native NSView.
        auto* view = reinterpret_cast<NSView*>(window->winId());
        NSNumber* displayId = view.window.screen.deviceDescription[@"NSScreenNumber"];
        return displayId.unsignedIntValue;
    }
}

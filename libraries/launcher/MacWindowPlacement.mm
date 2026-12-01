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

#import <AppKit/AppKit.h>

#include <algorithm>
#include <limits>

#include <jni.h>
#include <unistd.h>

namespace {

CGDirectDisplayID displayId(NSScreen* screen) {
    NSNumber* number = screen.deviceDescription[@"NSScreenNumber"];
    return number.unsignedIntValue;
}

NSScreen* screenForDisplay(CGDirectDisplayID targetDisplay) {
    for (NSScreen* screen in NSScreen.screens) {
        if (displayId(screen) == targetDisplay) {
            return screen;
        }
    }
    return nil;
}

bool isWindowed(NSWindow* window) {
    return window.visible && !window.miniaturized && !window.parentWindow && window.level == NSNormalWindowLevel &&
           (window.styleMask & NSWindowStyleMaskTitled) && !(window.styleMask & NSWindowStyleMaskFullScreen);
}

void centerOnDisplay(NSWindow* window, CGDirectDisplayID targetDisplay) {
    NSScreen* target = screenForDisplay(targetDisplay);
    if (!target || displayId(window.screen) == targetDisplay || !isWindowed(window)) {
        return;
    }

    // Preserve the size and keep the title bar on the display if the window is oversized.
    const NSRect workArea = target.visibleFrame;
    const NSRect frame = window.frame;
    const auto x = NSMinX(workArea) + std::max<CGFloat>(0, (NSWidth(workArea) - NSWidth(frame)) / 2);
    const auto y = NSMaxY(workArea) - std::max<CGFloat>(0, (NSHeight(workArea) - NSHeight(frame)) / 2);
    [window setFrameTopLeftPoint:NSMakePoint(x, y)];
}

NSData* runAeroSpace(NSString* executable, NSArray<NSString*>* arguments) {
    NSTask* task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:executable];
    task.arguments = arguments;
    NSPipe* output = [NSPipe pipe];
    task.standardOutput = output;
    task.standardError = NSFileHandle.fileHandleWithNullDevice;
    if (![task launchAndReturnError:nullptr]) {
        return nil;
    }
    NSData* data = [output.fileHandleForReading readDataToEndOfFile];
    [task waitUntilExit];
    return task.terminationStatus == 0 ? data : nil;
}

bool moveWithAeroSpace(NSString* executable, NSUInteger screenIndex, NSInteger windowNumber) {
    NSData* data =
        runAeroSpace(executable, @[ @"list-monitors", @"--json", @"--format", @"%{monitor-id} %{monitor-appkit-nsscreen-screens-id}" ]);
    id monitors = data ? [NSJSONSerialization JSONObjectWithData:data options:0 error:nullptr] : nil;
    if (![monitors isKindOfClass:NSArray.class]) {
        return false;
    }
    NSNumber* monitorId = nil;
    for (NSDictionary* monitor in monitors) {
        if ([monitor[@"monitor-appkit-nsscreen-screens-id"] unsignedIntegerValue] == screenIndex + 1) {
            monitorId = monitor[@"monitor-id"];
            break;
        }
    }
    if (!monitorId) {
        return false;
    }

    // AeroSpace can discover its new window after AppKit first shows it.
    NSString* windowId = [@(windowNumber) stringValue];
    NSString* pid = [@(getpid()) stringValue];
    for (int attempt = 0; attempt < 5; ++attempt) {
        NSData* windows = runAeroSpace(executable, @[ @"list-windows", @"--monitor", @"all", @"--pid", pid, @"--format", @"%{window-id}" ]);
        if (!windows) {
            return false;
        }
        NSString* output = [[NSString alloc] initWithData:windows encoding:NSUTF8StringEncoding];
        if ([[output componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet] containsObject:windowId]) {
            return runAeroSpace(executable, @[ @"move-node-to-monitor", @"--window-id", windowId, [monitorId stringValue] ]) != nil;
        }
        [NSThread sleepForTimeInterval:0.1];
    }
    return false;
}

void placeGameWindow(NSWindow* window, CGDirectDisplayID targetDisplay, NSString* aerospace) {
    if (!isWindowed(window)) {
        return;
    }

    // Move the specific game window through AeroSpace without changing workspace focus.
    const auto windowNumber = window.windowNumber;
    if (aerospace && windowNumber > 0 && [NSRunningApplication runningApplicationsWithBundleIdentifier:@"bobko.aerospace"].count != 0) {
        NSArray<NSScreen*>* screens = NSScreen.screens;
        const auto screenIndex = [screens indexOfObjectPassingTest:^BOOL(NSScreen* screen, NSUInteger, BOOL*) {
          return displayId(screen) == targetDisplay;
        }];
        if (screenIndex != NSNotFound) {
            dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
              if (!moveWithAeroSpace(aerospace, screenIndex, windowNumber)) {
                  dispatch_async(dispatch_get_main_queue(), ^{
                    centerOnDisplay(window, targetDisplay);
                  });
              }
            });
            return;
        }
    }

    centerOnDisplay(window, targetDisplay);
}

void observeGameWindow(CGDirectDisplayID targetDisplay, NSString* aerospace) {
    if (NSScreen.screens.count < 2 || !screenForDisplay(targetDisplay)) {
        return;
    }

    __block __weak id observer = nil;
    // Window updates also arrive for a window that did not receive focus.
    observer = [NSNotificationCenter.defaultCenter
        addObserverForName:NSWindowDidUpdateNotification
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification* notification) {
                  NSWindow* window = notification.object;
                  NSString* windowClass = NSStringFromClass(window.class);
                  if (!observer || !window.visible || window.parentWindow ||
                      (![windowClass isEqualToString:@"GLFWWindow"] && ![windowClass isEqualToString:@"SDL3Window"])) {
                      return;
                  }

                  [NSNotificationCenter.defaultCenter removeObserver:observer];
                  observer = nil;
                  placeGameWindow(window, targetDisplay, aerospace);
                }];
}

}  // namespace

extern "C" JNIEXPORT void JNICALL Java_org_prismlauncher_EntryPoint_setWindowPlacementDisplay(JNIEnv* env,
                                                                                              jclass,
                                                                                              jlong targetDisplay,
                                                                                              jstring aerospace) {
    if (targetDisplay <= 0 || targetDisplay > std::numeric_limits<CGDirectDisplayID>::max()) {
        return;
    }

    const auto display = static_cast<CGDirectDisplayID>(targetDisplay);
    @autoreleasepool {
        NSString* executable = nil;
        if (aerospace) {
            const jchar* characters = env->GetStringChars(aerospace, nullptr);
            if (characters) {
                executable = [NSString stringWithCharacters:characters length:env->GetStringLength(aerospace)];
                env->ReleaseStringChars(aerospace, characters);
            }
        }
        if (NSThread.isMainThread) {
            observeGameWindow(display, executable);
        } else {
            dispatch_async(dispatch_get_main_queue(), ^{
              observeGameWindow(display, executable);
            });
        }
    }
}

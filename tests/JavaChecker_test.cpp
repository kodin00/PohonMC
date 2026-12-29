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

#include <QSignalSpy>
#include <QTest>

#include <java/JavaChecker.h>

/* Is running, but has no process. Only used for testing. */
class IdleJavaChecker : public JavaChecker {
   public:
    IdleJavaChecker() : JavaChecker("java", "") {}

   private:
    void executeTask() override {}
};

class JavaCheckerTest : public QObject {
    Q_OBJECT

   private slots:
    /// Java that crashes, or that is killed because it takes too long, is reported by both signals of the process.
    void test_crashIsReportedOnce()
    {
        IdleJavaChecker checker;
        QSignalSpy checked(&checker, &JavaChecker::checkFinished);
        QSignalSpy succeeded(&checker, &Task::succeeded);

        checker.start();
        QVERIFY(QMetaObject::invokeMethod(&checker, "error", Q_ARG(QProcess::ProcessError, QProcess::Crashed)));
        // whoever waits for the end of the task needs the result by then
        QCOMPARE(succeeded.count(), checked.count());
        QVERIFY(QMetaObject::invokeMethod(&checker, "finished", Q_ARG(int, 0), Q_ARG(QProcess::ExitStatus, QProcess::CrashExit)));

        QCOMPARE(checked.count(), 1);
        QCOMPARE(succeeded.count(), 1);
        QCOMPARE(checked.first().first().value<JavaChecker::Result>().validity, JavaChecker::Result::Validity::Errored);
    }
};

QTEST_GUILESS_MAIN(JavaCheckerTest)

#include "JavaChecker_test.moc"

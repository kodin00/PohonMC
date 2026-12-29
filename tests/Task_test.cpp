#include <QFile>
#include <QLoggingCategory>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <net/Logging.h>
#include <tasks/ConcurrentTask.h>
#include <tasks/MultipleOptionsTask.h>
#include <tasks/SequentialTask.h>
#include <tasks/Task.h>

#include <array>
#include <functional>
#include <memory>

/* Does nothing. Only used for testing. */
class BasicTask : public Task {
    Q_OBJECT

    friend class TaskTest;

   public:
    BasicTask(bool show_debug_log = true) : Task(show_debug_log) {}

   private:
    void executeTask() override { emitSucceeded(); }
};

/* Does nothing. Only used for testing. */
class BasicTask_MultiStep : public Task {
    Q_OBJECT

    friend class TaskTest;

   private:
    auto isMultiStep() const -> bool override { return true; }

    void executeTask() override {}
};

/* Runs until it is aborted. Only used for testing. */
class EndlessTask : public Task {
    Q_OBJECT

   public:
    EndlessTask() { setAbortable(true); }

   private:
    void executeTask() override {}
};

class BigConcurrentTask : public ConcurrentTask {
    Q_OBJECT

    void executeNextSubTask() override
    {
        // This is here only to help fill the stack a bit more quickly (if there's an issue, of course :^))
        // Each tasks thus adds 1024 * 4 bytes to the stack, at the very least.
        [[maybe_unused]] volatile std::array<uint32_t, 1024> some_data_on_the_stack{};

        ConcurrentTask::executeNextSubTask();
    }
};

class BigConcurrentTaskThread : public QThread {
    Q_OBJECT

    QTimer m_deadline;
    void run() override
    {
        BigConcurrentTask big_task;
        m_deadline.setInterval(10000);

        // NOTE: Arbitrary value that manages to trigger a problem when there is one.
        //       Considering each tasks, in a problematic state, adds 1024 * 4 bytes to the stack,
        //       this number is enough to fill up 16 MiB of stack, more than enough to cause a problem.
        static const unsigned s_num_tasks = 1 << 12;
        for (unsigned i = 0; i < s_num_tasks; i++) {
            auto sub_task = makeShared<BasicTask>(false);
            big_task.addTask(sub_task);
        }

        connect(&big_task, &Task::finished, this, &QThread::quit);
        connect(&m_deadline, &QTimer::timeout, this, [this] {
            passed_the_deadline = true;
            quit();
        });

        if (thread() != QThread::currentThread()) {
            QMetaObject::invokeMethod(this, &BigConcurrentTaskThread::start_timer, Qt::QueuedConnection);
        }
        big_task.run();

        exec();
    }
    void start_timer() { m_deadline.start(); }

   public:
    bool passed_the_deadline = false;
};

class TaskTest : public QObject {
    Q_OBJECT

    enum class GroupType { Concurrent, Sequential, MultipleOptions };

    static std::unique_ptr<ConcurrentTask> makeGroup(GroupType type)
    {
        switch (type) {
            case GroupType::Sequential:
                return std::make_unique<SequentialTask>();
            case GroupType::MultipleOptions:
                return std::make_unique<MultipleOptionsTask>();
            case GroupType::Concurrent:
                break;
        }
        return std::make_unique<ConcurrentTask>();
    }

    static void addGroupTypes()
    {
        QTest::addColumn<GroupType>("type");

        QTest::newRow("ConcurrentTask") << GroupType::Concurrent;
        QTest::newRow("SequentialTask") << GroupType::Sequential;
        QTest::newRow("MultipleOptionsTask") << GroupType::MultipleOptions;
    }

    /// Aborts the running task and checks that this is the only thing it reports, also later on.
    static void abortAndVerify(Task& task)
    {
        QSignalSpy aborted(&task, &Task::aborted);
        QSignalSpy finished(&task, &Task::finished);
        QSignalSpy succeeded(&task, &Task::succeeded);
        QSignalSpy failed(&task, &Task::failed);

        QVERIFY(task.abort());
        QTest::qWait(100);

        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(succeeded.count(), 0);
        QCOMPARE(failed.count(), 0);
        QCOMPARE(task.getState(), Task::State::AbortedByUser);
    }

   private slots:
    void test_SetStatus_NoMultiStep()
    {
        BasicTask t;
        QString status{ "test status" };

        t.setStatus(status);

        QCOMPARE(t.getStatus(), status);
        QCOMPARE(t.getStepProgress().isEmpty(), TaskStepProgressList{}.isEmpty());
    }

    void test_SetStatus_MultiStep()
    {
        BasicTask_MultiStep t;
        QString status{ "test status" };

        t.setStatus(status);

        QCOMPARE(t.getStatus(), status);
        // Even though it is multi step, it does not override the getStepStatus method,
        // so it should remain the same.
        QCOMPARE(t.getStepProgress().isEmpty(), TaskStepProgressList{}.isEmpty());
    }

    void test_SetProgress()
    {
        BasicTask t;
        int current = 42;
        int total = 207;

        t.setProgress(current, total);

        QCOMPARE(t.getProgress(), current);
        QCOMPARE(t.getTotalProgress(), total);
    }

    void test_basicRun()
    {
        BasicTask t;
        connect(&t, &Task::finished,
                [&t] { QVERIFY2(t.wasSuccessful(), "Task finished but was not successful when it should have been."); });
        t.start();

        QVERIFY2(QTest::qWaitFor([&t]() { return t.isFinished(); }, 1000), "Task didn't finish as it should.");
    }

    void test_basicConcurrentRun()
    {
        auto t1 = makeShared<BasicTask>();
        auto t2 = makeShared<BasicTask>();
        auto t3 = makeShared<BasicTask>();

        ConcurrentTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);

        connect(&t, &Task::finished, [&t, &t1, &t2, &t3] {
            QVERIFY2(t.wasSuccessful(), "Task finished but was not successful when it should have been.");
            QVERIFY(t1->wasSuccessful());
            QVERIFY(t2->wasSuccessful());
            QVERIFY(t3->wasSuccessful());
        });

        t.start();
        QVERIFY2(QTest::qWaitFor([&t]() { return t.isFinished(); }, 1000), "Task didn't finish as it should.");
    }

    // Tests if starting new tasks after the 6 initial ones is working
    void test_moreConcurrentRun()
    {
        auto t1 = makeShared<BasicTask>();
        auto t2 = makeShared<BasicTask>();
        auto t3 = makeShared<BasicTask>();
        auto t4 = makeShared<BasicTask>();
        auto t5 = makeShared<BasicTask>();
        auto t6 = makeShared<BasicTask>();
        auto t7 = makeShared<BasicTask>();
        auto t8 = makeShared<BasicTask>();
        auto t9 = makeShared<BasicTask>();

        ConcurrentTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);
        t.addTask(t4);
        t.addTask(t5);
        t.addTask(t6);
        t.addTask(t7);
        t.addTask(t8);
        t.addTask(t9);

        connect(&t, &Task::finished, [&t, &t1, &t2, &t3, &t4, &t5, &t6, &t7, &t8, &t9] {
            QVERIFY2(t.wasSuccessful(), "Task finished but was not successful when it should have been.");
            QVERIFY(t1->wasSuccessful());
            QVERIFY(t2->wasSuccessful());
            QVERIFY(t3->wasSuccessful());
            QVERIFY(t4->wasSuccessful());
            QVERIFY(t5->wasSuccessful());
            QVERIFY(t6->wasSuccessful());
            QVERIFY(t7->wasSuccessful());
            QVERIFY(t8->wasSuccessful());
            QVERIFY(t9->wasSuccessful());
        });

        t.start();
        QVERIFY2(QTest::qWaitFor([&t]() { return t.isFinished(); }, 1000), "Task didn't finish as it should.");
    }

    void test_basicSequentialRun()
    {
        auto t1 = makeShared<BasicTask>();
        auto t2 = makeShared<BasicTask>();
        auto t3 = makeShared<BasicTask>();

        SequentialTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);

        connect(&t, &Task::finished, [&t, &t1, &t2, &t3] {
            QVERIFY2(t.wasSuccessful(), "Task finished but was not successful when it should have been.");
            QVERIFY(t1->wasSuccessful());
            QVERIFY(t2->wasSuccessful());
            QVERIFY(t3->wasSuccessful());
        });

        t.start();
        QVERIFY2(QTest::qWaitFor([&t]() { return t.isFinished(); }, 1000), "Task didn't finish as it should.");
    }

    void test_basicMultipleOptionsRun()
    {
        auto t1 = makeShared<BasicTask>();
        auto t2 = makeShared<BasicTask>();
        auto t3 = makeShared<BasicTask>();

        MultipleOptionsTask t;

        t.addTask(t1);
        t.addTask(t2);
        t.addTask(t3);

        connect(&t, &Task::finished, [&t, &t1, &t2, &t3] {
            QVERIFY2(t.wasSuccessful(), "Task finished but was not successful when it should have been.");
            QVERIFY(t1->wasSuccessful());
            QVERIFY(!t2->wasSuccessful());
            QVERIFY(!t3->wasSuccessful());
        });

        t.start();
        QVERIFY2(QTest::qWaitFor([&t]() { return t.isFinished(); }, 1000), "Task didn't finish as it should.");
    }

    void test_abortGroupBeforeItsFirstTask_data() { addGroupTypes(); }

    void test_abortGroupBeforeItsFirstTask()
    {
        QFETCH(GroupType, type);
        auto group = makeGroup(type);
        auto task = makeShared<EndlessTask>();
        group->addTask(task);

        group->start();
        abortAndVerify(*group);

        QCOMPARE(task->getState(), Task::State::Inactive);
    }

    void test_abortGroupBeforeTheStartOfItsTask_data() { addGroupTypes(); }

    void test_abortGroupBeforeTheStartOfItsTask()
    {
        QFETCH(GroupType, type);
        auto group = makeGroup(type);
        auto task = makeShared<EndlessTask>();
        group->addTask(task);
        QSignalSpy aborted(group.get(), &Task::aborted);
        QSignalSpy finished(group.get(), &Task::finished);
        // the group reports its status right before it queues the start of the task
        connect(
            group.get(), &Task::status, group.get(), [&group] { group->abort(); },
            Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));

        group->start();
        QTRY_COMPARE(finished.count(), 1);
        QTest::qWait(100);

        QCOMPARE(aborted.count(), 1);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(task->getState(), Task::State::Inactive);
    }

    void test_abortGroupWithRunningTask_data() { addGroupTypes(); }

    void test_abortGroupWithRunningTask()
    {
        QFETCH(GroupType, type);
        auto group = makeGroup(type);
        group->setMaxConcurrent(1);
        auto first = makeShared<EndlessTask>();
        auto second = makeShared<EndlessTask>();
        group->addTask(first);
        group->addTask(second);

        group->start();
        QTRY_VERIFY(first->isRunning());
        abortAndVerify(*group);

        QCOMPARE(first->getState(), Task::State::AbortedByUser);
        QCOMPARE(second->getState(), Task::State::Inactive);
    }

    void test_abortGroupWithTaskThatCannotAbort()
    {
        ConcurrentTask group;
        auto task = makeShared<BasicTask_MultiStep>();
        group.addTask(task);
        QSignalSpy aborted(&group, &Task::aborted);
        QSignalSpy finished(&group, &Task::finished);

        group.start();
        QTRY_VERIFY(task->isRunning());
        QVERIFY(!group.abort());

        QCOMPARE(group.getState(), Task::State::Failed);
        QCOMPARE(aborted.count(), 0);
        QCOMPARE(finished.count(), 1);
    }

    void test_abortSingleTask()
    {
        EndlessTask task;
        QVERIFY(task.abort());
        QCOMPARE(task.getState(), Task::State::Inactive);

        task.start();
        abortAndVerify(task);
    }

    void test_installedLogRulesKeepWarnings()
    {
        QFile rules(QFINDTESTDATA("../launcher/qtlogging.ini"));
        QVERIFY(rules.open(QIODevice::ReadOnly));
        const auto restore = qScopeGuard([] { QLoggingCategory::setFilterRules({}); });
        QLoggingCategory::setFilterRules(QString::fromUtf8(rules.readAll()));

        for (const auto& category : { std::cref(taskLogC()), std::cref(taskMetaCacheLogC()) }) {
            QVERIFY2(!category.get().isDebugEnabled(), category.get().categoryName());
            QVERIFY2(category.get().isWarningEnabled(), category.get().categoryName());
            QVERIFY2(category.get().isCriticalEnabled(), category.get().categoryName());
        }
    }

    void test_stackOverflowInConcurrentTask()
    {
        QEventLoop loop;

        BigConcurrentTaskThread thread;

        connect(&thread, &BigConcurrentTaskThread::finished, &loop, &QEventLoop::quit);

        thread.start();

        loop.exec();

        QVERIFY(!thread.passed_the_deadline);
    }
};

QTEST_GUILESS_MAIN(TaskTest)

#include "Task_test.moc"

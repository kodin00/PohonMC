#include <QDataStream>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <memory>

#include <tasks/Task.h>

#include <FileSystem.h>
#include <StringUtils.h>

#include <filesystem>
namespace fs = std::filesystem;

class LinkTask : public Task {
    Q_OBJECT

    friend class FileSystemTest;

    LinkTask(QString src, QString dst)
    {
        m_lnk = new FS::create_link(src, dst, this);
        m_lnk->debug(true);
    }

    ~LinkTask() { delete m_lnk; }

    void matcher(Filter filter) { m_lnk->matcher(filter); }

    void linkRecursively(bool recursive)
    {
        m_lnk->linkRecursively(recursive);
        m_linkRecursive = recursive;
    }

    void whitelist(bool b) { m_lnk->whitelist(b); }

    void setMaxDepth(int depth) { m_lnk->setMaxDepth(depth); }

   private:
    void executeTask() override
    {
        if (!(*m_lnk)()) {
#if defined Q_OS_WIN32
            if (!m_useHard) {
                qDebug() << "EXPECTED: Link failure, Windows requires permissions for symlinks";

                qDebug() << "atempting to run with privelage";
                connect(m_lnk, &FS::create_link::finishedPrivileged, this, [this](bool gotResults) {
                    if (gotResults) {
                        emitSucceeded();
                    } else {
                        qDebug() << "Privileged run exited without results!";
                        emitFailed();
                    }
                });
                m_lnk->runPrivileged();
            } else {
                qDebug() << "Link Failed!" << m_lnk->getOSError().value() << m_lnk->getOSError().message().c_str();
            }
#else
            qDebug() << "Link Failed!" << m_lnk->getOSError().value() << m_lnk->getOSError().message().c_str();
#endif
        } else {
            emitSucceeded();
        }
    }

    FS::create_link* m_lnk;
#if defined Q_OS_WIN32
    bool m_useHard = false;
#endif
    bool m_linkRecursive = true;
};

// Nothing can be renamed or removed directly inside of the folder while this exists.
class ReadOnlyFolder {
   public:
    explicit ReadOnlyFolder(const QString& path) : m_path(path)
    {
#ifndef Q_OS_WIN32  // the read-only attribute of a Windows folder does not protect its contents
        QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        QFile probe(FS::PathCombine(m_path, "probe"));
        m_enforced = !probe.open(QIODevice::WriteOnly);
        if (!m_enforced) {
            probe.remove();
        }
#endif
    }
    ~ReadOnlyFolder() { QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner); }
    bool isEnforced() const { return m_enforced; }

   private:
    QString m_path;
    bool m_enforced = false;
};

// Sends the message over a local socket a few bytes at a time, and expects the reader to succeed only after the last piece.
template <typename Reader>
auto receiveInPieces(const QByteArray& message, Reader read) -> decltype(read(std::declval<QDataStream&>()))
{
    QLocalServer server;
    QLocalSocket receiver;
    if (!server.listen("FileSystemTest_" + StringUtils::getRandomAlphaNumeric())) {
        return {};
    }
    receiver.connectToServer(server.serverName());
    if (!receiver.waitForConnected(30000) || (!server.hasPendingConnections() && !server.waitForNewConnection(30000))) {
        return {};
    }
    auto* sender = server.nextPendingConnection();

    constexpr qsizetype pieceSize = 11;
    for (qsizetype sent = 0; sent < message.size();) {
        const auto piece = message.mid(sent, pieceSize);
        sender->write(piece);
        sender->flush();
        sent += piece.size();
        if (!QTest::qWaitFor([&receiver, sent] { return receiver.bytesAvailable() >= sent; }, 10000)) {
            qWarning() << "The reader consumed a part of an incomplete message";
            return {};
        }
        // like in the launcher, there is a new stream for every piece
        QDataStream in(&receiver);
        const auto result = read(in);
        if (sent == message.size()) {
            return result;
        }
        if (result) {
            qWarning() << "The reader accepted an incomplete message";
            return {};
        }
    }
    return {};
}

class FileSystemTest : public QObject {
    Q_OBJECT

    const QString bothSlash = "/foo/";
    const QString trailingSlash = "foo/";
    const QString leadingSlash = "/foo";

   private slots:
    void test_pathCombine()
    {
        QCOMPARE(QString("/foo/foo"), FS::PathCombine(bothSlash, bothSlash));
        QCOMPARE(QString("foo/foo"), FS::PathCombine(trailingSlash, trailingSlash));
        QCOMPARE(QString("/foo/foo"), FS::PathCombine(leadingSlash, leadingSlash));

        QCOMPARE(QString("/foo/foo/foo"), FS::PathCombine(bothSlash, bothSlash, bothSlash));
        QCOMPARE(QString("foo/foo/foo"), FS::PathCombine(trailingSlash, trailingSlash, trailingSlash));
        QCOMPARE(QString("/foo/foo/foo"), FS::PathCombine(leadingSlash, leadingSlash, leadingSlash));
    }

    void test_PathCombine1_data()
    {
        QTest::addColumn<QString>("result");
        QTest::addColumn<QString>("path1");
        QTest::addColumn<QString>("path2");

        QTest::newRow("qt 1") << "/abc/def/ghi/jkl" << "/abc/def" << "ghi/jkl";
        QTest::newRow("qt 2") << "/abc/def/ghi/jkl" << "/abc/def/" << "ghi/jkl";
#if defined(Q_OS_WIN)
        QTest::newRow("win native, from C:") << "C:/abc" << "C:" << "abc";
        QTest::newRow("win native 1") << "C:/abc/def/ghi/jkl" << "C:\\abc\\def" << "ghi\\jkl";
        QTest::newRow("win native 2") << "C:/abc/def/ghi/jkl" << "C:\\abc\\def\\" << "ghi\\jkl";
#endif
    }

    void test_PathCombine1()
    {
        QFETCH(QString, result);
        QFETCH(QString, path1);
        QFETCH(QString, path2);

        QCOMPARE(FS::PathCombine(path1, path2), result);
    }

    void test_PathCombine2_data()
    {
        QTest::addColumn<QString>("result");
        QTest::addColumn<QString>("path1");
        QTest::addColumn<QString>("path2");
        QTest::addColumn<QString>("path3");

        QTest::newRow("qt 1") << "/abc/def/ghi/jkl" << "/abc" << "def" << "ghi/jkl";
        QTest::newRow("qt 2") << "/abc/def/ghi/jkl" << "/abc/" << "def" << "ghi/jkl";
        QTest::newRow("qt 3") << "/abc/def/ghi/jkl" << "/abc" << "def/" << "ghi/jkl";
        QTest::newRow("qt 4") << "/abc/def/ghi/jkl" << "/abc/" << "def/" << "ghi/jkl";
#if defined(Q_OS_WIN)
        QTest::newRow("win 1") << "C:/abc/def/ghi/jkl" << "C:\\abc" << "def" << "ghi\\jkl";
        QTest::newRow("win 2") << "C:/abc/def/ghi/jkl" << "C:\\abc\\" << "def" << "ghi\\jkl";
        QTest::newRow("win 3") << "C:/abc/def/ghi/jkl" << "C:\\abc" << "def\\" << "ghi\\jkl";
        QTest::newRow("win 4") << "C:/abc/def/ghi/jkl" << "C:\\abc\\" << "def" << "ghi\\jkl";
#endif
    }

    void test_PathCombine2()
    {
        QFETCH(QString, result);
        QFETCH(QString, path1);
        QFETCH(QString, path2);
        QFETCH(QString, path3);

        QCOMPARE(FS::PathCombine(path1, path2, path3), result);
    }

    void test_copy()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();
            FS::copy c(folder, target_dir.path());
            c();

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
            }
            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_copy_with_blacklist()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();
            FS::copy c(folder, target_dir.path());
            auto re = Filters::regexp(QRegularExpression("[.]?mcmeta"));
            c.matcher(re);
            c();

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
            }
            QVERIFY(!target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_copy_with_whitelist()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();
            FS::copy c(folder, target_dir.path());
            auto re = Filters::regexp(QRegularExpression("[.]?mcmeta"));
            c.matcher(re);
            c.whitelist(true);
            c();

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
            }
            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(!target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_copy_with_dot_hidden()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();
            FS::copy c(folder, target_dir.path());
            c();

            auto filter = QDir::Filter::Files | QDir::Filter::Dirs | QDir::Filter::Hidden;

            for (auto entry : target_dir.entryList(filter)) {
                qDebug() << entry;
            }

            QVERIFY(target_dir.entryList(filter).contains(".secret_folder"));
            target_dir.cd(".secret_folder");
            QVERIFY(target_dir.entryList(filter).contains(".secret_file.txt"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_copy_single_file()
    {
        QTemporaryDir tempDir;
        tempDir.setAutoRemove(true);

        {
            QString file = QFINDTESTDATA("testdata/FileSystem/test_folder/pack.mcmeta");

            qDebug() << "From:" << file << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "pack.mcmeta"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();
            FS::copy c(file, target_dir.filePath("pack.mcmeta"));
            c();

            auto filter = QDir::Filter::Files;

            for (auto entry : target_dir.entryList(filter)) {
                qDebug() << entry;
            }

            QVERIFY(target_dir.entryList(filter).contains("pack.mcmeta"));
        }
    }

    void test_copy_reportsAnyFailedFile_data()
    {
        QTest::addColumn<QString>("blocked");
        // The order in which the files are copied is not defined, so let each of them fail once.
        for (int i = 0; i < 5; i++) {
            const auto name = QString("folder%1").arg(i);
            QTest::newRow(qPrintable(name)) << name;
        }
    }

    void test_copy_reportsAnyFailedFile()
    {
        QFETCH(QString, blocked);

        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString source = tempDir.filePath("source");
        const QString target = tempDir.filePath("target");
        for (int i = 0; i < 5; i++) {
            FS::write(FS::PathCombine(source, QString("folder%1").arg(i), "file.txt"), "contents");
        }
        // a file in the place of a folder makes exactly one copy fail
        FS::write(FS::PathCombine(target, blocked), "in the way");

        FS::copy copy(source, target);
        QVERIFY(!copy());
        QCOMPARE(copy.totalFailed(), 1);
        QCOMPARE(copy.totalCopied(), 4);

        QVERIFY(QFile::remove(FS::PathCombine(target, blocked)));
        QVERIFY(copy.overwrite(true)());
        QCOMPARE(copy.totalFailed(), 0);
        QCOMPARE(copy.totalCopied(), 5);
    }

    void test_move_mergeFailure_keepsBothSides()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString source = tempDir.filePath("source");
        const QString target = tempDir.filePath("target");
        FS::write(FS::PathCombine(source, "a.txt"), "a");
        FS::write(FS::PathCombine(source, "folder", "b.txt"), "b");
        // The target is not empty, so it cannot be replaced with a rename, and the file blocks one of the copies.
        FS::write(FS::PathCombine(target, "folder"), "in the way");

        QVERIFY(!FS::move(source, target));
        QCOMPARE(FS::read(FS::PathCombine(source, "a.txt")), QByteArray("a"));
        QCOMPARE(FS::read(FS::PathCombine(source, "folder", "b.txt")), QByteArray("b"));
        QCOMPARE(FS::read(FS::PathCombine(target, "folder")), QByteArray("in the way"));
    }

    void test_move_whenSourceCannotBeRemoved()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString parent = tempDir.filePath("parent");
        const QString source = FS::PathCombine(parent, "source");
        const QString target = tempDir.filePath("target");
        FS::write(FS::PathCombine(source, "a.txt"), "a");
        FS::write(FS::PathCombine(source, "folder", "b.txt"), "b");

        ReadOnlyFolder readOnly(parent);
        if (!readOnly.isEnforced()) {
            QSKIP("File permissions are not enforced for this user");
        }
        // The source may already be gone in part, so the complete copy is the one that counts.
        QVERIFY(FS::move(source, target));
        QCOMPARE(FS::read(FS::PathCombine(target, "a.txt")), QByteArray("a"));
        QCOMPARE(FS::read(FS::PathCombine(target, "folder", "b.txt")), QByteArray("b"));
    }

    void test_move_failure_leavesNoPartialTarget()
    {
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        const QString parent = tempDir.filePath("parent");
        const QString source = FS::PathCombine(parent, "source");
        const QString target = tempDir.filePath("target");
        FS::write(FS::PathCombine(source, "a.txt"), "a");
        const QString unreadable = FS::PathCombine(source, "b.txt");
        FS::write(unreadable, "b");

        ReadOnlyFolder readOnly(parent);
        if (!readOnly.isEnforced()) {
            QSKIP("File permissions are not enforced for this user");
        }
        QVERIFY(QFile::setPermissions(unreadable, QFileDevice::WriteOwner));
        const bool moved = FS::move(source, target);
        QVERIFY(QFile::setPermissions(unreadable, QFileDevice::ReadOwner | QFileDevice::WriteOwner));

        QVERIFY(!moved);
        QVERIFY(!QFileInfo::exists(target));
        QCOMPARE(FS::read(FS::PathCombine(source, "a.txt")), QByteArray("a"));
        QCOMPARE(FS::read(unreadable), QByteArray("b"));
    }

    void test_runPrivileged_withoutResults()
    {
#ifndef Q_OS_LINUX
        QSKIP("Windows would ask for administrator rights, and the name of the socket is too long for macOS");
#endif
        // Only Windows starts the helper, so the run ends without any results.
        QTemporaryDir tempDir;
        QVERIFY(tempDir.isValid());
        FS::create_link link(tempDir.filePath("source"), tempDir.filePath("target"));
        QSignalSpy finished(&link, &FS::create_link::finishedPrivileged);
        link.runPrivileged();
        QVERIFY(finished.count() > 0 || finished.wait(30000));
        QCOMPARE(finished.first().first().toBool(), false);
    }

    void test_linkHelperMessage_inSmallPieces()
    {
        const FS::LinkPair pair{ "/instances/source/mods/some mod.jar", "/instances/target/mods/some mod.jar" };
        QByteArray pairsMessage;
        {
            QDataStream out(&pairsMessage, QIODevice::WriteOnly);
            // the size counts characters, so it is smaller than the number of bytes that follow
            out << quint32(sizeof(quint32) + 2 * (pair.src.size() + pair.dst.size())) << quint32(2);
            out << pair.src << pair.dst << pair.dst << pair.src;
        }
        const auto pairs = receiveInPieces(pairsMessage, &FS::readLinkPairs);
        QVERIFY(pairs.has_value());
        QCOMPARE(pairs->size(), 2);
        QCOMPARE(pairs->first().src, pair.src);
        QCOMPARE(pairs->first().dst, pair.dst);
        QCOMPARE(pairs->last().src, pair.dst);
        QCOMPARE(pairs->last().dst, pair.src);

        const QString error = "A required privilege is not held by the client.";
        QByteArray resultsMessage;
        {
            QDataStream out(&resultsMessage, QIODevice::WriteOnly);
            out << quint32(3 * sizeof(quint32) + 2 * (pair.src.size() + pair.dst.size()) + error.size()) << quint32(2);
            out << pair.src << pair.dst << QString() << quint32(0);
            out << pair.dst << pair.src << error << quint32(1314);
        }
        const auto results = receiveInPieces(resultsMessage, &FS::readLinkResults);
        QVERIFY(results.has_value());
        QCOMPARE(results->size(), 2);
        QCOMPARE(results->first().src, pair.src);
        QCOMPARE(results->first().err_value, 0);
        QCOMPARE(results->last().dst, pair.src);
        QCOMPARE(results->last().err_msg, error);
        QCOMPARE(results->last().err_value, 1314);
    }

    void test_getDesktop() { QCOMPARE(FS::getDesktopDir(), QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)); }

    void test_link()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(folder, target_dir.path());
            lnk_tsk.linkRecursively(false);
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
                QFileInfo entry_lnk_info(target_dir.filePath(entry));
                if (!entry_lnk_info.isDir())
                    QVERIFY(!entry_lnk_info.isSymLink());
            }

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());
            QVERIFY(lnk_info.isSymLink());

            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_hard_link()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            // use working dir to prevent makeing a hard link to a tmpfs or across devices
            QTemporaryDir tempDir("./tmp");
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();
            FS::create_link lnk(folder, target_dir.path());
            lnk.useHardLinks(true);
            lnk.debug(true);
            if (!lnk()) {
                qDebug() << "Link Failed!" << lnk.getOSError().value() << lnk.getOSError().message().c_str();
            }

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
                QFileInfo entry_lnk_info(target_dir.filePath(entry));
                QVERIFY(!entry_lnk_info.isSymLink());
                QFileInfo entry_orig_info(QDir(folder).filePath(entry));
                if (!entry_lnk_info.isDir()) {
                    qDebug() << "hard link equivalency?" << entry_lnk_info.absoluteFilePath() << "vs" << entry_orig_info.absoluteFilePath();
                    QVERIFY(fs::equivalent(fs::path(StringUtils::toStdString(entry_lnk_info.absoluteFilePath())),
                                           fs::path(StringUtils::toStdString(entry_orig_info.absoluteFilePath()))));
                }
            }

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());
            QVERIFY(!lnk_info.isSymLink());

            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_link_with_blacklist()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(folder, target_dir.path());
            auto re = Filters::regexp(QRegularExpression("[.]?mcmeta"));
            lnk_tsk.matcher(re);
            lnk_tsk.linkRecursively(true);
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
                QFileInfo entry_lnk_info(target_dir.filePath(entry));
                if (!entry_lnk_info.isDir())
                    QVERIFY(entry_lnk_info.isSymLink());
            }

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());

            QVERIFY(!target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_link_with_whitelist()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(folder, target_dir.path());
            auto re = Filters::regexp(QRegularExpression("[.]?mcmeta"));
            lnk_tsk.matcher(re);
            lnk_tsk.linkRecursively(true);
            lnk_tsk.whitelist(true);
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            for (auto entry : target_dir.entryList()) {
                qDebug() << entry;
                QFileInfo entry_lnk_info(target_dir.filePath(entry));
                if (!entry_lnk_info.isDir())
                    QVERIFY(entry_lnk_info.isSymLink());
            }

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());

            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(!target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_link_with_dot_hidden()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(folder, target_dir.path());
            lnk_tsk.linkRecursively(true);
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            auto filter = QDir::Filter::Files | QDir::Filter::Dirs | QDir::Filter::Hidden;

            for (auto entry : target_dir.entryList(filter)) {
                qDebug() << entry;
                QFileInfo entry_lnk_info(target_dir.filePath(entry));
                if (!entry_lnk_info.isDir())
                    QVERIFY(entry_lnk_info.isSymLink());
            }

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());

            QVERIFY(target_dir.entryList(filter).contains(".secret_folder"));
            target_dir.cd(".secret_folder");
            QVERIFY(target_dir.entryList(filter).contains(".secret_file.txt"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_link_single_file()
    {
        QTemporaryDir tempDir;
        tempDir.setAutoRemove(true);

        {
            QString file = QFINDTESTDATA("testdata/FileSystem/test_folder/pack.mcmeta");

            qDebug() << "From:" << file << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "pack.mcmeta"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(file, target_dir.filePath("pack.mcmeta"));
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            auto filter = QDir::Filter::Files;

            for (auto entry : target_dir.entryList(filter)) {
                qDebug() << entry;
            }

            QFileInfo lnk_info(target_dir.filePath("pack.mcmeta"));
            QVERIFY(lnk_info.exists());
            QVERIFY(lnk_info.isSymLink());

            QVERIFY(target_dir.entryList(filter).contains("pack.mcmeta"));
        }
    }

    void test_link_with_max_depth()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(folder, target_dir.path());
            lnk_tsk.linkRecursively(true);
            lnk_tsk.setMaxDepth(0);
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            QVERIFY(!QFileInfo(target_dir.path()).isSymLink());

            auto filter = QDir::Filter::Files | QDir::Filter::Dirs | QDir::Filter::Hidden;
            for (auto entry : target_dir.entryList(filter)) {
                qDebug() << entry;
                if (entry == "." || entry == "..")
                    continue;
                QFileInfo entry_lnk_info(target_dir.filePath(entry));
                QVERIFY(entry_lnk_info.isSymLink());
            }

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());
            QVERIFY(!lnk_info.isSymLink());

            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_link_with_no_max_depth()
    {
        QString folder = QFINDTESTDATA("testdata/FileSystem/test_folder");
        auto f = [&folder]() {
            QTemporaryDir tempDir;
            tempDir.setAutoRemove(true);
            qDebug() << "From:" << folder << "To:" << tempDir.path();

            QDir target_dir(FS::PathCombine(tempDir.path(), "test_folder"));
            qDebug() << tempDir.path();
            qDebug() << target_dir.path();

            LinkTask lnk_tsk(folder, target_dir.path());
            lnk_tsk.linkRecursively(true);
            lnk_tsk.setMaxDepth(-1);
            connect(&lnk_tsk, &Task::finished,
                    [&lnk_tsk] { QVERIFY2(lnk_tsk.wasSuccessful(), "Task finished but was not successful when it should have been."); });
            lnk_tsk.start();

            QVERIFY2(QTest::qWaitFor([&lnk_tsk]() { return lnk_tsk.isFinished(); }, 100000), "Task didn't finish as it should.");

            std::function<void(QString)> verify_check = [&verify_check](QString check_path) {
                QDir check_dir(check_path);
                auto filter = QDir::Filter::Files | QDir::Filter::Dirs | QDir::Filter::Hidden;
                for (auto entry : check_dir.entryList(filter)) {
                    QFileInfo entry_lnk_info(check_dir.filePath(entry));
                    qDebug() << entry << check_dir.filePath(entry);
                    if (!entry_lnk_info.isDir()) {
                        QVERIFY(entry_lnk_info.isSymLink());
                    } else if (entry != "." && entry != "..") {
                        qDebug() << "Decending tree to verify symlinks:" << check_dir.filePath(entry);
                        verify_check(entry_lnk_info.filePath());
                    }
                }
            };

            verify_check(target_dir.path());

            QFileInfo lnk_info(target_dir.path());
            QVERIFY(lnk_info.exists());

            QVERIFY(target_dir.entryList().contains("pack.mcmeta"));
            QVERIFY(target_dir.entryList().contains("assets"));
        };

        // first try variant without trailing /
        QVERIFY(!folder.endsWith('/'));
        f();

        // then variant with trailing /
        folder.append('/');
        QVERIFY(folder.endsWith('/'));
        f();
    }

    void test_path_depth()
    {
        QCOMPARE(FS::pathDepth(""), 0);
        QCOMPARE(FS::pathDepth("."), 0);
        QCOMPARE(FS::pathDepth("foo.txt"), 0);
        QCOMPARE(FS::pathDepth("./foo.txt"), 0);
        QCOMPARE(FS::pathDepth("./bar/foo.txt"), 1);
        QCOMPARE(FS::pathDepth("../bar/foo.txt"), 0);
        QCOMPARE(FS::pathDepth("/bar/foo.txt"), 1);
        QCOMPARE(FS::pathDepth("baz/bar/foo.txt"), 2);
        QCOMPARE(FS::pathDepth("/baz/bar/foo.txt"), 2);
        QCOMPARE(FS::pathDepth("./baz/bar/foo.txt"), 2);
        QCOMPARE(FS::pathDepth("/baz/../bar/foo.txt"), 1);
    }

    void test_RemoveInvalidPathChars_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<QString>("result");

        const auto tree = QString::fromUcs4(U"\U0001F333");
        QTest::newRow("plain") << "mods/a b.jar" << "mods/a b.jar";
        QTest::newRow("invalid") << "mods/a!b?.jar" << "mods/a-b-.jar";
        QTest::newRow("emoji") << "mods/" + tree + "!.jar" << "mods/" + tree + "-.jar";
        QTest::newRow("emoji at the end") << "mods/" + tree << "mods/" + tree;
        QTest::newRow("high surrogate at the end") << QString("a") + QChar(0xd83c) << "a-";
        QTest::newRow("high surrogate alone") << QString("a") + QChar(0xd83c) + "b" << "a-b";
        QTest::newRow("low surrogate alone") << QString("a") + QChar(0xdf33) + "b" << "a-b";
        QTest::newRow("format character") << QString("a") + QChar(0x00ad) + "b" << "a-b";
        QTest::newRow("format character as a pair") << "a" + QString::fromUcs4(U"\U000E0041") + "b" << "a--b";
    }

    void test_RemoveInvalidPathChars()
    {
        QFETCH(QString, path);
        QTEST(FS::RemoveInvalidPathChars(path), "result");
    }

    // These names become the folders of instances, and Java receives their paths in the local encoding on Windows
    void test_RemoveInvalidFilenameChars_replacesSurrogatePairs()
    {
        QCOMPARE(FS::RemoveInvalidFilenameChars(QString::fromUcs4(U"\U0001F333") + " a/b"), QString("-- a-b"));
    }

    void test_path_trunc()
    {
        QCOMPARE(FS::pathTruncate("", 0), QDir::toNativeSeparators(""));
        QCOMPARE(FS::pathTruncate("foo.txt", 0), QDir::toNativeSeparators(""));
        QCOMPARE(FS::pathTruncate("foo.txt", 1), QDir::toNativeSeparators(""));
        QCOMPARE(FS::pathTruncate("./bar/foo.txt", 0), QDir::toNativeSeparators("./bar"));
        QCOMPARE(FS::pathTruncate("./bar/foo.txt", 1), QDir::toNativeSeparators("./bar"));
        QCOMPARE(FS::pathTruncate("/bar/foo.txt", 1), QDir::toNativeSeparators("/bar"));
        QCOMPARE(FS::pathTruncate("bar/foo.txt", 1), QDir::toNativeSeparators("bar"));
        QCOMPARE(FS::pathTruncate("baz/bar/foo.txt", 2), QDir::toNativeSeparators("baz/bar"));
#if defined(Q_OS_WIN)
        QCOMPARE(FS::pathTruncate("C:\\bar\\foo.txt", 1), QDir::toNativeSeparators("C:\\bar"));
#endif
    }
};

QTEST_GUILESS_MAIN(FileSystemTest)

#include "FileSystem_test.moc"

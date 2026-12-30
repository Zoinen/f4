#include "MacVirtualFileDrag.h"
#import <AppKit/AppKit.h>
#include <QGuiApplication>
#include <QFile>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>

class MacVirtualFilePromiseTests : public QObject
{
    Q_OBJECT
private slots:
    void fileURLIsResolvedOnlyOnDemand();
    void hoverNeedsOnlyMetadataAndWritingRunsOffMainThread();
};

void MacVirtualFilePromiseTests::hoverNeedsOnlyMetadataAndWritingRunsOffMainThread()
{
    const QString name = QStringLiteral("Фото #1.heic");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(name);
    QSemaphore allowDownload;
    std::atomic_int calls{0};
    std::atomic_bool started{false}, completed{false}, success{false};
    auto *provider = macVirtualFilePromise(name, 3, "session", [&](int index, const QString &dest) {
        ++calls;
        started = true;
        if (NSThread.isMainThread || !allowDownload.tryAcquire(1, 2000) || index != 3 || dest != path)
            return QStringLiteral("unexpected download invocation");
        QFile file(dest);
        if (!file.open(QIODevice::NewOnly | QIODevice::WriteOnly) || file.write("fixture") != 7)
            return file.errorString();
        return QString{};
    }, [&](int) { ++calls; return QUrl{}; });
    auto *board = [NSPasteboard pasteboardWithUniqueName];
    QVERIFY([board writeObjects:@[macDragItem(provider, board)]]);
    QVERIFY([board canReadObjectForClasses:@[[NSFilePromiseReceiver class]] options:@{}]);
    QVERIFY([board.types containsObject:NSPasteboardTypeFileURL]);
    QCOMPARE(QByteArray::fromNSData([board dataForType:@"com.trolltech.anymime.application--x-f4-drag-session"]), QByteArray("session"));
    auto delegate = provider.delegate;
    QCOMPARE(QString::fromNSString([delegate filePromiseProvider:provider fileNameForType:provider.fileType]), name);
    QCOMPARE(calls.load(), 0);
    auto *queue = [delegate operationQueueForFilePromiseProvider:provider];
    QVERIFY(queue != NSOperationQueue.mainQueue);
    auto *done = &completed;
    auto *ok = &success;
    NSArray *receivers = [board readObjectsForClasses:@[[NSFilePromiseReceiver class]] options:@{}];
    QCOMPARE(receivers.count, 1UL);
    NSFilePromiseReceiver *receiver = receivers.firstObject;
    QVERIFY([receiver.fileTypes containsObject:provider.fileType]);
    [queue addOperationWithBlock:^{
        [delegate filePromiseProvider:provider writePromiseToURL:QUrl::fromLocalFile(path).toNSURL()
            completionHandler:^(NSError *err) { *ok = !err; *done = true; }];
    }];
    QTRY_VERIFY(started.load());
    QVERIFY(!completed.load());
    allowDownload.release();
    QTRY_VERIFY(completed.load());
    QVERIFY(success.load());
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("fixture"));
    QCOMPARE(calls.load(), 1);
    [board releaseGlobally];
}

void MacVirtualFilePromiseTests::fileURLIsResolvedOnlyOnDemand()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString name = QStringLiteral("Screenshot #1.png");
    const QString path = directory.filePath(name);
    int calls = 0;
    auto *provider = macVirtualFilePromise(name, 0, "session", {}, [&](int i) {
        ++calls;
        QFile file(path);
        if (i || !file.open(QIODevice::NewOnly | QIODevice::WriteOnly) || file.write("fixture") != 7)
            return QUrl{};
        return QUrl::fromLocalFile(path);
    });
    auto *board = [NSPasteboard pasteboardWithUniqueName];
    QVERIFY([board writeObjects:@[macDragItem(provider, board)]]);
    QVERIFY([board.types containsObject:NSPasteboardTypeFileURL]);
    QVERIFY([board canReadObjectForClasses:@[[NSFilePromiseReceiver class]] options:@{}]);
    QCOMPARE(calls, 0);
    NSArray *urls = [board readObjectsForClasses:@[[NSURL class]] options:@{NSPasteboardURLReadingFileURLsOnlyKey:@YES}];
    QCOMPARE(calls, 1);
    QCOMPARE(urls.count, 1UL);
    NSURL *url = urls.firstObject;
    QCOMPARE(QUrl::fromNSURL(url).toLocalFile(), path);
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("fixture"));
    QCOMPARE(calls, 1);
    [board releaseGlobally];
}

QTEST_MAIN(MacVirtualFilePromiseTests)
#include "MacVirtualFilePromiseTests.moc"

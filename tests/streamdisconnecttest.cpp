#include "demuxer.h"
#include "videosocket.h"
#include "videobuffer.h"
#include "server.h"
#include "device.h"

#include <QElapsedTimer>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTimer>
#include <QDataStream>

class StreamDisconnectTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qputenv("QTSCRCPY_ADB_PATH", "/nonexistent/qtscrcpy-disconnect-test-adb");
        QVERIFY(Demuxer::init());
    }
    void cleanupTestCase() { Demuxer::deInit(); }

    void cancelBeforeDeferredConnectionStarts()
    {
        qsc::DeviceParams params;
        params.serial = "LOCAL-TEST-ONLY";
        params.display = false;
        params.recordFile = true;
        qsc::Device device(params);
        QSignalSpy connected(&device, &qsc::IDevice::deviceConnected);
        QVERIFY(device.connectDevice());
        device.disconnectDevice();
        QTest::qWait(20);
        QCOMPARE(connected.count(), 0);
        QVERIFY(!device.connectDevice());
        device.disconnectDevice();
    }

    void stopWhilePeerKeepsAnIdleConnectionOpen()
    {
        QTcpServer listener;
        QVERIFY(listener.listen(QHostAddress::LocalHost, 0));
        auto *video = new VideoSocket;
        video->connectToHost(QHostAddress::LocalHost, listener.serverPort());
        QVERIFY(video->waitForConnected(1000));
        QTRY_VERIFY(listener.hasPendingConnections());
        auto *peer = listener.nextPendingConnection();
        QVERIFY(peer);
        Demuxer stream;
        stream.installVideoSocket(video);
        stream.setFrameSize(QSize(64, 64));
        QVERIFY(stream.startDecode());
        QTest::qWait(50);
        QElapsedTimer elapsed;
        elapsed.start();
        stream.stopDecode();
        qInfo() << "Idle stream stop latency:" << elapsed.elapsed() << "ms";
        QVERIFY2(elapsed.elapsed() < 1000, "Stopping an idle video stream blocked the UI thread");
        QVERIFY(!stream.isRunning());
    }

    void partialPacketCanBeInterrupted_data()
    {
        QTest::addColumn<QByteArray>("payload");
        QTest::newRow("partial-header") << QByteArray(6, '\0');
        QByteArray header(8, '\0');
        QDataStream metadata(&header, QIODevice::Append);
        metadata.setByteOrder(QDataStream::BigEndian);
        metadata << quint32(1024 * 1024);
        header.append('\0');
        QTest::newRow("partial-body") << header;
    }

    void partialPacketCanBeInterrupted()
    {
        QFETCH(QByteArray, payload);
        QTcpServer listener;
        QVERIFY(listener.listen(QHostAddress::LocalHost, 0));
        auto *video = new VideoSocket;
        video->connectToHost(QHostAddress::LocalHost, listener.serverPort());
        QVERIFY(video->waitForConnected(1000));
        QTRY_VERIFY(listener.hasPendingConnections());
        auto *peer = listener.nextPendingConnection();
        peer->write(payload);
        peer->flush();
        Demuxer stream;
        stream.installVideoSocket(video);
        stream.setFrameSize(QSize(64, 64));
        QVERIFY(stream.startDecode());
        QTest::qWait(50);
        QElapsedTimer timer;
        timer.start();
        stream.stopDecode();
        QVERIFY(timer.elapsed() < 1000);
    }

    void interruptReleasesFrameBackpressure()
    {
        VideoBuffer buffer;
        QVERIFY(buffer.init());
        buffer.setRenderExpiredFrames(true);
        QSemaphore offered;
        auto *worker = QThread::create([&]() {
            bool skipped = false;
            buffer.offerDecodedFrame(skipped);
            offered.release();
            buffer.offerDecodedFrame(skipped);
        });
        worker->start();
        QVERIFY(offered.tryAcquire(1, 1000));
        buffer.interrupt();
        QVERIFY(worker->wait(1000));
        delete worker;
        buffer.deInit();
    }

    void emptyScreenshotDoesNotLeaveMutexLocked()
    {
        VideoBuffer buffer;
        QVERIFY(buffer.init());
        buffer.setRenderExpiredFrames(true);
        bool delivered = false;
        buffer.peekRenderedFrame([&](int, int, uint8_t *) { delivered = true; });
        QVERIFY(!delivered);
        buffer.interrupt();
        buffer.deInit();
    }

    void forwardHandshakeDoesNotBlockUi()
    {
        QTcpServer listener;
        QVERIFY(listener.listen(QHostAddress::LocalHost, 0));
        Server server;
        server.m_tunnelForward = true;
        server.m_serverStartStep = Server::SSS_RUNNING;
        server.m_params.localPort = listener.serverPort();
        int heartbeats = 0;
        QTimer heartbeat;
        connect(&heartbeat, &QTimer::timeout, [&]() { ++heartbeats; });
        heartbeat.start(50);
        QElapsedTimer elapsed;
        elapsed.start();
        QVERIFY(server.connectTo());
        QVERIFY2(elapsed.elapsed() < 250, "Starting a forward handshake blocked the UI thread");
        // Assert event-loop progress without assuming the host's timer resolution.
        QTRY_VERIFY_WITH_TIMEOUT(heartbeats >= 3, 600);
        QVERIFY(elapsed.elapsed() < 1000);
        server.stop();
    }

    void exactForwardHeaderAndControlDisconnect()
    {
        QTcpServer listener;
        QVERIFY(listener.listen(QHostAddress::LocalHost, 0));
        QList<QTcpSocket *> peers;
        connect(&listener, &QTcpServer::newConnection, [&]() {
            auto *peer = listener.nextPendingConnection();
            peers.append(peer);
            if (peers.size() == 1) {
                QByteArray header(1 + 64, '\0');
                header.replace(1, 4, "Test");
                QDataStream metadata(&header, QIODevice::Append);
                metadata.setByteOrder(QDataStream::BigEndian);
                metadata << quint32(0) << quint32(64) << quint32(96);
                peer->write(header.left(20));
                QTimer::singleShot(30, peer, [peer, header]() { peer->write(header.mid(20)); });
            }
        });
        Server server;
        server.m_tunnelForward = true;
        server.m_serverStartStep = Server::SSS_RUNNING;
        server.m_params.localPort = listener.serverPort();
        QSignalSpy started(&server, &Server::serverStarted);
        QSignalSpy stopped(&server, &Server::serverStoped);
        QVERIFY(server.connectTo());
        QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 1500);
        QVERIFY(started.first().at(0).toBool());
        QCOMPARE(started.first().at(2).toSize(), QSize(64, 96));
        QCOMPARE(peers.size(), 2);
        peers.at(1)->abort();
        QTRY_COMPARE(stopped.count(), 1);
        server.stop();
        QCOMPARE(stopped.count(), 1);
    }

    void reverseHandshakeAcceptsFragmentedMetadata()
    {
        Server server;
        server.m_serverStartStep = Server::SSS_RUNNING;
        QVERIFY(server.m_serverSocket.listen(QHostAddress::LocalHost, 0));
        QSignalSpy started(&server, &Server::serverStarted);
        QVERIFY(server.connectTo());
        QTcpSocket video;
        video.connectToHost(QHostAddress::LocalHost, server.m_serverSocket.serverPort());
        QVERIFY(video.waitForConnected(1000));
        QByteArray header(64, '\0');
        QDataStream metadata(&header, QIODevice::Append);
        metadata.setByteOrder(QDataStream::BigEndian);
        metadata << quint32(0) << quint32(64) << quint32(96);
        video.write(header.left(20));
        QTest::qWait(50);
        QCOMPARE(started.count(), 0);
        video.write(header.mid(20));
        QTcpSocket control;
        control.connectToHost(QHostAddress::LocalHost, server.m_serverSocket.serverPort());
        QVERIFY(control.waitForConnected(1000));
        QTRY_COMPARE(started.count(), 1);
        QVERIFY(started.first().at(0).toBool());
        QCOMPARE(started.first().at(2).toSize(), QSize(64, 96));
        server.stop();
    }
};

QTEST_GUILESS_MAIN(StreamDisconnectTest)
#include "streamdisconnecttest.moc"

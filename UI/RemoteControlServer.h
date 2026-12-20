#pragma once

#include <QObject>
#include <QString>

class QTcpServer;
class QTcpSocket;
class QWidget;

namespace FASTSFM_UI
{
    // A localhost-only JSON-over-TCP bridge used by UI/remote_control.py to
    // inject text and key events at the Qt level. OS-level PostMessage works
    // for mouse input, but keyboard focus across window activation boundaries
    // is not reliable, so keyboard input goes through this server instead.
    class RemoteControlServer : public QObject
    {
        Q_OBJECT

    public:
        RemoteControlServer(QWidget *root, quint16 port, QObject *parent = nullptr);

        bool isListening() const;
        quint16 port() const;

    private slots:
        void onNewConnection();

    private:
        void handleConnection(QTcpSocket *socket);
        void dispatch(const QByteArray &line, QTcpSocket *socket);
        QWidget *widgetAt(int x, int y) const;
        void applyText(const QString &text, int x, int y);
        void applyKey(const QString &key, bool down, int x, int y);
        static int keyFromName(const QString &name);

        QWidget *root_ = nullptr;
        QTcpServer *server_ = nullptr;
    };
}

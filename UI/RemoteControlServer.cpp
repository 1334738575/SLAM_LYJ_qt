#include "RemoteControlServer.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QHostAddress>
#include <QInputMethodEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWidget>

#include <limits>

namespace FASTSFM_UI
{
    RemoteControlServer::RemoteControlServer(QWidget *root, quint16 port, QObject *parent)
        : QObject(parent), root_(root), server_(new QTcpServer(this))
    {
        connect(server_, &QTcpServer::newConnection, this, &RemoteControlServer::onNewConnection);
        if (port != 0)
            server_->listen(QHostAddress::LocalHost, port);
    }

    bool RemoteControlServer::isListening() const
    {
        return server_ != nullptr && server_->isListening();
    }

    quint16 RemoteControlServer::port() const
    {
        return server_ != nullptr ? server_->serverPort() : 0;
    }

    void RemoteControlServer::onNewConnection()
    {
        while (server_->hasPendingConnections())
        {
            QTcpSocket *socket = server_->nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
                const QByteArray data = socket->readAll();
                for (const QByteArray &line : data.split('\n'))
                {
                    if (!line.trimmed().isEmpty())
                        dispatch(line, socket);
                }
            });
            connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        }
    }

    void RemoteControlServer::dispatch(const QByteArray &line, QTcpSocket *socket)
    {
        const QJsonDocument document = QJsonDocument::fromJson(line);
        bool ok = false;
        if (document.isObject())
        {
            const QJsonObject object = document.object();
            const QString command = object.value(QStringLiteral("cmd")).toString();
            const int x = object.value(QStringLiteral("x")).toInt(0);
            const int y = object.value(QStringLiteral("y")).toInt(0);
            if (command == QLatin1String("text"))
            {
                applyText(object.value(QStringLiteral("text")).toString(), x, y);
                ok = true;
            }
            else if (command == QLatin1String("key"))
            {
                applyKey(object.value(QStringLiteral("key")).toString(),
                         object.value(QStringLiteral("down")).toBool(true), x, y);
                ok = true;
            }
            else if (command == QLatin1String("ping"))
            {
                ok = true;
            }
        }
        socket->write(ok ? "{\"ok\":true}\n" : "{\"ok\":false}\n");
        socket->flush();
        socket->disconnectFromHost();
    }

    QWidget *RemoteControlServer::widgetAt(int x, int y) const
    {
        if (root_ == nullptr)
            return nullptr;
        const qreal dpr = root_->devicePixelRatioF() > 0.0 ? root_->devicePixelRatioF() : 1.0;
        const QPoint local(qRound(x / dpr), qRound(y / dpr));
        const QPoint global = root_->mapToGlobal(local);
        QWidget *fallback = root_;
        QWidget *best = nullptr;
        int best_area = std::numeric_limits<int>::max();
        for (QWidget *window : QApplication::topLevelWidgets())
        {
            if (window == nullptr || !window->isVisible() || window->isMinimized())
                continue;
            const QRect rect(window->mapToGlobal(QPoint(0, 0)), window->size());
            if (!rect.contains(global))
                continue;
            if (window == root_)
            {
                fallback = window;
                continue;
            }
            const int area = window->width() * window->height();
            if (best == nullptr || area < best_area)
            {
                best = window;
                best_area = area;
            }
        }
        QWidget *window = best != nullptr ? best : fallback;
        QWidget *child = window->childAt(window->mapFromGlobal(global));
        return child != nullptr ? child : window;
    }

    void RemoteControlServer::applyText(const QString &text, int x, int y)
    {
        QWidget *target = widgetAt(x, y);
        if (target == nullptr)
            return;
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(target))
        {
            if (QLineEdit *edit = spin->findChild<QLineEdit *>())
                target = edit;
        }
        target->setFocus(Qt::OtherFocusReason);
        QInputMethodEvent event;
        event.setCommitString(text);
        QApplication::sendEvent(target, &event);
    }

    void RemoteControlServer::applyKey(const QString &key, bool down, int x, int y)
    {
        QWidget *target = widgetAt(x, y);
        if (target == nullptr)
            target = QApplication::focusWidget();
        if (target == nullptr)
            return;
        if (auto *spin = qobject_cast<QAbstractSpinBox *>(target))
        {
            if (QLineEdit *edit = spin->findChild<QLineEdit *>())
                target = edit;
        }
        target->setFocus(Qt::OtherFocusReason);
        const int key_code = keyFromName(key);
        if (key_code == 0)
            return;
        QKeyEvent event(down ? QEvent::KeyPress : QEvent::KeyRelease,
                        key_code, Qt::NoModifier,
                        key.size() == 1 ? key : QString());
        QApplication::sendEvent(target, &event);
    }

    int RemoteControlServer::keyFromName(const QString &name)
    {
        if (name == QLatin1String("Backspace")) return Qt::Key_Backspace;
        if (name == QLatin1String("Tab")) return Qt::Key_Tab;
        if (name == QLatin1String("Enter")) return Qt::Key_Return;
        if (name == QLatin1String("Escape")) return Qt::Key_Escape;
        if (name == QLatin1String("Space") || name == QLatin1String(" ")) return Qt::Key_Space;
        if (name == QLatin1String("PageUp")) return Qt::Key_PageUp;
        if (name == QLatin1String("PageDown")) return Qt::Key_PageDown;
        if (name == QLatin1String("End")) return Qt::Key_End;
        if (name == QLatin1String("Home")) return Qt::Key_Home;
        if (name == QLatin1String("ArrowLeft")) return Qt::Key_Left;
        if (name == QLatin1String("ArrowUp")) return Qt::Key_Up;
        if (name == QLatin1String("ArrowRight")) return Qt::Key_Right;
        if (name == QLatin1String("ArrowDown")) return Qt::Key_Down;
        if (name == QLatin1String("Delete")) return Qt::Key_Delete;
        if (name.size() == 1)
            return name.at(0).toUpper().unicode();
        return 0;
    }
}

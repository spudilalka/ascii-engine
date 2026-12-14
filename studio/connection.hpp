#pragma once

#include <QJsonObject>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>
#include <deque>
#include <optional>

namespace studio {

class Connection final : public QObject {
    Q_OBJECT
public:
    explicit Connection(QObject* parent = nullptr);
    ~Connection() override;
    void attach(QString instance);
    bool submit(QString command, QJsonObject arguments = {}, QString coalesceKey = {});
    void discardSceneEdits();
    bool connected() const { return online_; }
    const QString& instance() const { return instance_; }

signals:
    void connectionChanged(bool connected, const QString& message);
    void completed(const QString& command, const QJsonObject& response);
    void drained();
    void error(const QString& message);

private:
    struct Request {
        QString command;
        QJsonObject arguments;
        QString key;
        QString id;
    };
    void connectSocket();
    void reconnect(const QString& message);
    void sendNext();
    void receive();

    QLocalSocket socket_;
    QTimer retry_, timeout_;
    QString instance_;
    QByteArray input_;
    quint64 sequence_{};
    bool online_{}, resetting_{};
    std::optional<Request> active_;
    std::deque<Request> pending_;
};

} // namespace studio

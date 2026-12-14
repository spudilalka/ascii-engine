#include "connection.hpp"

#include "control/socket.hpp"
#include <QJsonDocument>
#include <algorithm>

#include <sys/socket.h>
#include <unistd.h>

namespace studio {
namespace ipc = ascii_engine::ipc;

Connection::Connection(QObject* parent) : QObject(parent)
{
    socket_.setReadBufferSize(ipc::maxResponse + 1);
    retry_.setSingleShot(true);
    retry_.setInterval(1200);
    timeout_.setSingleShot(true);
    timeout_.setInterval(5000);
    connect(&retry_, &QTimer::timeout, this, &Connection::connectSocket);
    connect(&timeout_, &QTimer::timeout, this, [this] { reconnect(tr("Engine request timed out.")); });
    connect(&socket_, &QLocalSocket::connected, this, [this] {
        ucred credentials{};
        socklen_t length = sizeof(credentials);
        if (getsockopt(socket_.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &length) < 0 ||
            credentials.uid != geteuid()) {
            reconnect(tr("The socket peer does not belong to this user."));
            return;
        }
        timeout_.stop();
        online_ = true;
        emit connectionChanged(true, tr("Connected"));
    });
    connect(&socket_, &QLocalSocket::readyRead, this, &Connection::receive);
    connect(&socket_, &QLocalSocket::disconnected, this, [this] {
        if (!resetting_ && !retry_.isActive())
            reconnect(tr("Engine disconnected."));
    });
    connect(&socket_, &QLocalSocket::errorOccurred, this, [this](auto) {
        if (!resetting_ && !retry_.isActive())
            reconnect(socket_.errorString());
    });
}

Connection::~Connection()
{
    // A socket can emit disconnected during teardown while the window's members are already gone.
    disconnect(&socket_, nullptr, this, nullptr);
    socket_.abort();
}

void Connection::attach(QString instance)
{
    instance_ = std::move(instance);
    reconnect(tr("Connecting…"));
    retry_.stop();
    connectSocket();
}

void Connection::connectSocket()
{
    try {
        const auto endpoint = ipc::endpoint(instance_.toStdString());
        timeout_.start();
        socket_.connectToServer(QString::fromStdString(endpoint.string()));
    } catch (const std::exception& error) {
        reconnect(QString::fromUtf8(error.what()));
    }
}

void Connection::reconnect(const QString& message)
{
    resetting_ = true;
    socket_.abort();
    resetting_ = false;
    timeout_.stop();
    online_ = false;
    active_.reset();
    pending_.clear();
    input_.clear();
    emit connectionChanged(false, message);
    if (!instance_.isEmpty())
        retry_.start();
}

bool Connection::submit(QString command, QJsonObject arguments, QString key)
{
    if (!online_)
        return false;
    if (!key.isEmpty()) {
        auto pending = std::ranges::find(pending_, key, &Request::key);
        if (pending != pending_.end()) {
            pending->command = std::move(command);
            pending->arguments = std::move(arguments);
            return true;
        }
    }
    if (pending_.size() >= 64) {
        emit error(tr("Too many pending edits. Wait for the engine to catch up."));
        return false;
    }
    pending_.push_back({std::move(command), std::move(arguments), std::move(key), {}});
    sendNext();
    return true;
}

void Connection::discardSceneEdits()
{
    std::erase_if(pending_, [](const Request& request) { return request.command == "set-parameter" || request.command == "reset-parameters"; });
}

void Connection::sendNext()
{
    if (!online_ || active_ || pending_.empty())
        return;
    active_ = std::move(pending_.front());
    pending_.pop_front();
    active_->id = QString::number(++sequence_);
    const QJsonObject request{{"version", static_cast<int>(ipc::version)},
                              {"id", active_->id},
                              {"command", active_->command},
                              {"args", active_->arguments}};
    const auto bytes = QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n';
    if (bytes.size() > static_cast<qsizetype>(ipc::maxRequest + 1)) {
        const auto command = active_->command;
        active_.reset();
        emit completed(command,
                       {{"ok", false}, {"error", QJsonObject{{"message", tr("Request is too large.")}}}});
        sendNext();
        if (!active_)
            emit drained();
        return;
    }
    timeout_.start();
    if (socket_.write(bytes) != bytes.size())
        reconnect(tr("Could not send the request."));
}

void Connection::receive()
{
    input_ += socket_.read(static_cast<qint64>(ipc::maxResponse + 1) - input_.size());
    if (input_.size() > static_cast<qsizetype>(ipc::maxResponse)) {
        reconnect(tr("Engine response exceeded the size limit."));
        return;
    }
    const auto newline = input_.indexOf('\n');
    if (newline < 0)
        return;

    QJsonParseError error{};
    const auto document = QJsonDocument::fromJson(input_.first(newline), &error);
    const auto response = document.object();
    const auto ok = response.value("ok");
    if (!active_ || error.error != QJsonParseError::NoError || newline + 1 != input_.size() ||
        response.value("version") != int(ipc::version) || response.value("id") != active_->id ||
        !ok.isBool() ||
        (ok.toBool() ? !response.contains("result")
                     : !response.value("error").toObject().value("message").isString())) {
        reconnect(tr("Malformed or unexpected response from the engine."));
        return;
    }
    timeout_.stop();
    input_.clear();
    const auto command = active_->command;
    active_.reset();
    emit completed(command, response);
    sendNext();
    if (!active_)
        emit drained();
}

} // namespace studio

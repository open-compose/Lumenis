// The MOS listener (lumenis/ui/mos_server.h).
#include "lumenis/ui/mos_server.h"

#include <QTcpServer>
#include <QTcpSocket>

namespace lumenis::ui {

MosServer::MosServer(QObject* parent) : QObject(parent) {}

MosServer::~MosServer() { close(); }

bool MosServer::listen(quint16 port, const QString& mosId, QString* error) {
    close();
    store_.setIdentity(mosId, QString());
    server_ = new QTcpServer(this);
    if (!server_->listen(QHostAddress::Any, port)) {
        if (error) *error = tr("The MOS port %1 cannot be listened on: %2").arg(port).arg(server_->errorString());
        delete server_;
        server_ = nullptr;
        return false;
    }
    connect(server_, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket* socket = server_->nextPendingConnection()) {
            buffers_.insert(socket, QString());
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                buffers_.remove(socket);
                socket->deleteLater();
            });
        }
    });
    return true;
}

void MosServer::close() {
    for (auto it = buffers_.begin(); it != buffers_.end(); ++it) {
        it.key()->disconnect(this);
        it.key()->abort();
        it.key()->deleteLater();
    }
    buffers_.clear();
    if (server_) {
        server_->close();
        delete server_;
        server_ = nullptr;
    }
}

bool MosServer::isListening() const { return server_ && server_->isListening(); }
quint16 MosServer::port() const { return server_ ? server_->serverPort() : 0; }

// UCS-2 comes two bytes a character: an odd byte waits for the next read.
void MosServer::read(QTcpSocket* socket) {
    QByteArray bytes = socket->property("pending").toByteArray() + socket->readAll();
    const qsizetype even = bytes.size() - bytes.size() % 2;
    socket->setProperty("pending", bytes.mid(even));
    QString& buffer = buffers_[socket];
    buffer += interop::mos::decode(bytes.left(even));
    bool changedSomething = false;
    for (const interop::mos::Message& m : interop::mos::takeMessages(buffer)) {
        emit activity();
        const int before = store_.revision();
        const QString reply = store_.apply(m);
        if (!reply.isEmpty()) socket->write(interop::mos::encode(reply));
        changedSomething = changedSomething || store_.revision() != before;
    }
    if (changedSomething) emit changed();
}

} // namespace lumenis::ui

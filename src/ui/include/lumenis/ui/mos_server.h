// The MOS listener (ROADMAP 16.7; docs/spec/nrcs.md): the editing system as a MOS device. The newsroom system (the NCS)
// connects to its Running Order port ("MOS Upper Port (10541) is defined as the default TCP/IP port on which the MOS will
// accept connections from the NCS", MOS 2.8.5 "Message Transport") and sends running orders and stories, each answered on
// the same socket (interop::mos::Store makes the replies).
#pragma once

#include "lumenis/interop/mos.h"

#include <QHash>
#include <QObject>

class QTcpServer;
class QTcpSocket;

namespace lumenis::ui {

class MosServer : public QObject {
    Q_OBJECT
public:
    explicit MosServer(QObject* parent = nullptr);
    ~MosServer() override;
    // Listens on `port` (0: one the system picks) as `mosId`. False, with `error`, when the port cannot be had.
    bool listen(quint16 port, const QString& mosId, QString* error = nullptr);
    void close();
    bool isListening() const;
    quint16 port() const;
    const interop::mos::Store& store() const { return store_; }

signals:
    // Running orders or stories changed.
    void changed();
    // A message came (the NRCS tool's green light flashes, p.1010).
    void activity();

private:
    void read(QTcpSocket* socket);

    QTcpServer* server_ = nullptr;
    QHash<QTcpSocket*, QString> buffers_;
    interop::mos::Store store_;
};

} // namespace lumenis::ui

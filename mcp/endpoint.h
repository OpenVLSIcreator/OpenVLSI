#pragma once
// Where a running app serves its API: a local socket named from its workspace file, so openvlsi-mcp on the same workspace finds it.
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QString>

namespace mcp {

inline QString endpointFor(const QString& workspaceFile) {
    const QByteArray key = QFileInfo(workspaceFile).absoluteFilePath().toUtf8();
    const QString name = "openvlsi-" + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha256).toHex().left(16));
#ifdef Q_OS_WIN
    return "\\\\.\\pipe\\" + name;  // a local socket is a named pipe there
#else
    return QDir::tempPath() + "/" + name + ".sock";
#endif
}

}  // namespace mcp

#include "app_state.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>

#include <csignal>
#include <unistd.h>

namespace AppState {

QString filePath()
{
    // Las pruebas apuntan a otro archivo para no pisar el de la app del autor.
    const QString override = qEnvironmentVariable("AULA_ESTADO");
    if (!override.isEmpty()) {
        return override;
    }
    // Ruta fija (no QStandardPaths): la app y la CLI tienen otro nombre de aplicación y
    // tienen que dar con el mismo archivo.
    return QDir::homePath() + "/Library/Application Support/Diez50/Aula122/estado.json";
}

void publish(const QJsonObject& _state)
{
    static QJsonObject last;
    if (_state == last) {
        return;
    }
    last = _state;
    QJsonObject state = _state;
    state["pid"] = qint64(QCoreApplication::applicationPid());
    state["actualizado"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    QDir().mkpath(QFileInfo(filePath()).absolutePath());
    QSaveFile file(filePath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(state).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

QJsonObject read()
{
    QFile file(filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto state = QJsonDocument::fromJson(file.readAll()).object();
    const qint64 pid = state.value("pid").toInteger();
    if (pid <= 0 || ::kill(pid_t(pid), 0) != 0) {
        return {}; // la app se cerró (o se cayó) sin limpiar
    }
    return state;
}

} // namespace AppState

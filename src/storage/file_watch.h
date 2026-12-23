#pragma once

#include <QObject>
#include <QHash>
#include <QStringList>

/**
 * Avisa cuando otro programa cambia un archivo, sin detener a quien lo pide. Decirle a macOS qué vigilar a veces tarda
 * 130 ms (`FSEventStreamFlushSync`), y se hacía al abrir un documento, al pintar una hoja del corcho y después de cada
 * guardado. Aquí se le dice desde otro hilo; se usa igual que QFileSystemWatcher.
 *
 * Un cambio que caiga entre pedirlo y empezar a vigilar también se avisa: se compara la fecha y el tamaño.
 */
class FileWatch : public QObject
{
    Q_OBJECT

public:
    explicit FileWatch(QObject* _parent = nullptr);
    ~FileWatch() override;

    /** Lo que no existe no se vigila. */
    void addPath(const QString& _path);
    void removePaths(const QStringList& _paths);
    /** Lo pedido. Un archivo que se borra o se cambia por otro deja de vigilarse, y se sabe con su aviso. */
    QStringList files() const { return m_files.keys(); }
    QStringList directories() const { return m_directories.keys(); }

signals:
    void fileChanged(const QString& _path);
    void directoryChanged(const QString& _path);

private:
    class Guard;
    void heard(const QString& _path, int _request, bool _directory, bool _still, bool _changed);

    Guard* m_guard; //!< vive en el otro hilo
    QHash<QString, int> m_files, m_directories; //!< con el número de su petición: un aviso de una anterior ya no cuenta
    int m_last = 0;
};

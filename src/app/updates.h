#pragma once

#include <QByteArray>
#include <QString>

#include <QWidget>

#include <functional>
#include <optional>

/**
 * El aviso de versión nueva (el autor, 23-dic). Una vez al día, Aula lee cuál es la última versión publicada en su
 * repositorio público de GitHub; si es más nueva, una ventana dice qué cambió y ofrece descargarla. No manda nada (ni
 * qué Mac es, ni qué versión tiene), no descarga ni instala sola, y se apaga en Ajustes › General.
 */
namespace Updates {

/** El repositorio público con los instaladores. Mientras no exista, no hay respuesta y no se avisa de nada. */
extern const char* const kRepository;

struct Release {
    QString version;  ///< "0.64.0"
    QString notes;    ///< qué cambió, en Markdown
    QString page;     ///< su página
    QString file;     ///< el instalador para este sistema; vacío si esa versión no lo trae
    QString system;   ///< el macOS que pide ("27.0"), si lo dice
};

/** Lo que contesta GitHub. Nada si no se entiende o es un borrador, una prueba o un enlace fuera del repositorio. */
std::optional<Release> parse(const QByteArray& _json);
/** ¿_one es más nueva que _other? Por números: 0.10.0 va después de 0.9.0. */
bool isNewer(const QString& _one, const QString& _other);
/** ¿Toca revisar? Encendido y sin revisar desde hace un día. */
bool isDue();

/** Quién enseña el aviso y cuándo se puede (nada abierto ni a medio camino). */
struct Host {
    std::function<void(const Release&)> show;
    std::function<bool()> isFree;
};
/** Revisa en otro hilo. A mano (_asked) contesta siempre; si no, solo habla cuando hay algo nuevo que no se saltó. */
void check(QWidget* _window, const Host& _host, bool _asked);
/** Revisa al abrir y, si Aula se queda abierta, cada día. */
void watch(QWidget* _window, const Host& _host);

/** Hace _act cuando nadie toque nada y _isFree lo permita. Uno a la vez por _name. */
void whenQuiet(QWidget* _window, const char* _name, const std::function<bool()>& _isFree, const std::function<void()>& _act);

} // namespace Updates

/** Lo que va dentro de la hoja de vidrio (`PageSheet`): qué versión es, qué cambió y qué hacer. */
class UpdateNotice : public QWidget
{
    Q_OBJECT

public:
    UpdateNotice(QWidget* _parent, const Updates::Release& _release);

signals:
    void left();

private:
    void style();
};

#include "projects/cutting_mat.h"
#include "theme/frame_clock.h"
#include "theme/motion.h"
#include "theme/app_style.h"
#include "app/fault_report.h"
#include "app/hitches.h"
#include "app/main_window.h"
#include "app/preferences.h"
#include "theme/theme.h"

#include <QAbstractEventDispatcher>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QStandardPaths>
#include <QTimer>

#include <cmath>
#include <cstdio>
#include <QLocale>
#include <QStyleHints>
#include <QTranslator>

namespace {

/**
 * La bitácora: ~/Library/Logs/Aula 122/aula.log. Avisos de Qt, pausas de la interfaz y lo que
 * hace el editor con el disco (conflictos, recargas). Sirve para entender una falla que no se
 * puede repetir a mano. Pasado 1 MB se guarda como aula.log.1 y empieza de nuevo.
 */
QString logPath()
{
    return QDir::home().filePath("Library/Logs/Aula 122/aula.log");
}

void writeLog(QtMsgType _type, const QMessageLogContext&, const QString& _message)
{
    static QMutex mutex;
    const QMutexLocker locker(&mutex);
    const char* level = _type == QtDebugMsg ? "debug"
        : _type == QtInfoMsg               ? "info"
        : _type == QtWarningMsg            ? "aviso"
                                           : "error";
    const QString line = QString("%1 [%2] %3\n")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs),
                                  level, _message);
    std::fputs(line.toLocal8Bit().constData(), stderr);
    if (_type == QtDebugMsg) {
        return;
    }
    QFile file(logPath());
    if (file.size() > 1024 * 1024) {
        QFile::remove(logPath() + ".1");
        QFile::rename(logPath(), logPath() + ".1");
    }
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        file.write(line.toUtf8());
    }
}

} // namespace

int main(int argc, char* argv[])
{
    QDir().mkpath(QFileInfo(logPath()).absolutePath());
    qInstallMessageHandler(writeLog);
    // Identidad propia: nunca debe compartir ajustes con el fork (STARC Diez50), que usa
    // "Aula 122" como applicationName.
    QApplication::setOrganizationName("Diez50");
    QApplication::setOrganizationDomain("diez50.app");
    QApplication::setApplicationName("Aula122");

    // El tamaño de la interfaz (Ajustes → General) se fija antes de crear la app.
    const double scale = Preferences::interfaceScale();
    if (std::abs(scale - 1.0) > 0.01 && qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR")) {
        qputenv("QT_SCALE_FACTOR", QByteArray::number(scale, 'f', 2));
    }

    // Los menús de macOS no llevan iconos: los de copiar y pegar de Qt sí, y se ven sueltos.
    QApplication::setAttribute(Qt::AA_DontShowIconsInMenus);
    QApplication app(argc, argv);
    QApplication::setApplicationDisplayName("Aula 122");

    // Los textos que pone Qt (menú de la app en macOS, botones de diálogos) en español.
    QTranslator qtTranslator;
    if (qtTranslator.load(":/translations/qtbase_es.qm")) {
        app.installTranslator(&qtTranslator);
    }

    CuttingMat::warmUp();
    Theme::loadFonts();
    FrameClock::install();
    Motion::install();
    QFont uiFont = Theme::font(Theme::FontRole::Body2);
    QApplication::setFont(uiFont);
    QApplication::setStyle(new AppStyle); // antes de la hoja de estilo, que se monta encima
    app.setStyleSheet(Theme::styleSheet());

    MainWindow window;
    window.show();
    FaultReport::started();
    qInfo("Aula 122 %s abierta", qPrintable(QApplication::applicationVersion()));
    // macOS tarda unos segundos en escribir su informe del cierre.
    QTimer::singleShot(4000, &window, [&window] {
        if (FaultReport::crashedLastTime()) {
            qWarning("La vez pasada Aula se cerró de golpe: hay un informe de macOS");
            Motion::toast(&window, QObject::tr("La vez pasada Aula se cerró de golpe. En Ayuda › Reportar un fallo se guarda qué pasó."), true);
        }
    });

    window.watchUpdates(); // aquí y no en la ventana: las pruebas no salen a internet

    // Los tirones cortos, a lo más un renglón cada 10 s.
    Hitches hitches(&app);
    qint64 noted = 0;
    QObject::connect(QAbstractEventDispatcher::instance(), &QAbstractEventDispatcher::aboutToBlock, &app, [&hitches, &noted] {
        const auto& seen = hitches.seen();
        if (seen.count > 0 && Hitches::awake() - noted > 10000) {
            qInfo("Tirones: %d de más de 50 ms; el peor, %lld ms, %lld trabajando (lo último: %s)", seen.count, seen.worst, seen.work,
                  qPrintable(seen.what));
            hitches.forget();
            noted = Hitches::awake();
        }
    });
    // Y si la interfaz deja de responder más de un segundo, cuándo y cuánto.
    qint64 heartbeat = Hitches::awake();
    qint64 workBefore = Hitches::worked();
    QTimer watchdog;
    watchdog.setInterval(250);
    QObject::connect(&watchdog, &QTimer::timeout, [&heartbeat, &workBefore, &hitches] {
        const qint64 now = Hitches::awake();
        const qint64 gap = now - heartbeat;
        heartbeat = now;
        const qint64 work = Hitches::worked();
        const qint64 busy = work - workBefore;
        workBefore = work;
        if (gap > 1250) {
            qWarning("La interfaz estuvo detenida %lld ms, %lld trabajando (lo último: %s)", gap - 250, busy, qPrintable(hitches.lastTouch()));
        }
    });
    watchdog.start();

    // `Aula122 <carpeta>` abre el proyecto directo (útil para pruebas y para Finder más adelante).
    const auto args = QApplication::arguments();
    if (args.size() > 1 && !args.at(1).startsWith('-')) {
        window.openFolder(args.at(1));
    }

    const int result = app.exec();
    FaultReport::ended();
    return result;
}

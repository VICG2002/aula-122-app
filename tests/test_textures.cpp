#include "board/board_texture.h"
#include "editor/cork_paper.h"
#include "editor/cork_texture.h"
#include "projects/cutting_mat.h"
#include "projects/folder_art.h"
#include "theme/ink_wear.h"
#include "theme/parallel.h"
#include "theme/textures.h"
#include "theme/turns.h"

#include <QDir>
#include <QElapsedTimer>
#include <QImageReader>
#include <QPainter>
#include <QStandardPaths>
#include <QtTest>

#include <algorithm>
#include <functional>

/**
 * Qué tan rápido se leen, se hacen y se pintan las texturas (el autor, 23-dic: «quiero que hagas más pruebas de velocidad
 * de las texturas»). Sin fotos (las de Adobe no van en el repositorio) mide lo que se dibuja en código; con
 * AULA_TEXTURAS=<carpeta>, las de verdad. Imprime la tabla; los topes son holgados, para que solo falle lo que se dispara.
 */
class TestTextures : public QObject
{
    Q_OBJECT

    /** La mediana y la peor de _times veces, en milisegundos. */
    struct Took {
        double median = 0, worst = 0;
    };
    static Took time(int _times, const std::function<void()>& _what)
    {
        QVector<double> all;
        for (int i = 0; i < _times; ++i) {
            QElapsedTimer clock;
            clock.start();
            _what();
            all.append(clock.nsecsElapsed() / 1e6);
        }
        std::sort(all.begin(), all.end());
        return { all.at(all.size() / 2), all.last() };
    }
    static void say(const QString& _what, const Took& _took, const QString& _more = {})
    {
        qInfo().noquote() << QStringLiteral("%1 mediana %2 ms · peor %3 ms  %4")
                                 .arg(_what, -44).arg(_took.median, 7, 'f', 2).arg(_took.worst, 7, 'f', 2).arg(_more);
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        qInfo().noquote() << "texturas:" << Textures::folder() << "· hilos:" << QThread::idealThreadCount();
    }

    /** Leer cada foto del disco, una por una. */
    void readingEachPhoto()
    {
        const auto files = QDir(Textures::folder()).entryInfoList({ "*.png" }, QDir::Files);
        if (files.isEmpty()) {
            QSKIP("sin fotos: AULA_TEXTURAS=<carpeta>");
        }
        double all = 0;
        for (const auto& file : files) {
            QImage image;
            const auto took = time(5, [&] { image = QImage(file.filePath()); });
            all += took.median;
            say(file.completeBaseName(), took, QStringLiteral("%1×%2 · %3 bits · %4 KB")
                                                   .arg(image.width()).arg(image.height()).arg(image.depth()).arg(file.size() / 1024));
        }
        qInfo() << "todas, una tras otra:" << all << "ms";
    }

    /** Lo que se hace una vez por sesión, en orden: como al abrir la app en frío. */
    void makingThemOnce()
    {
        say("grano de la tinta", time(1, [] { InkWear::warmUp(); }));
        say("los tres papeles del corcho", time(1, [] { CorkPaper::warmUp(); }));
        say("papel ya hecho, a su escala", time(200, [] { CorkPaper::image(CorkPaper::Grain::Card, 0.7); }));
        const auto ink = [](InkWear::Kind _kind, qreal _perCm) {
            QImage layer(800, 500, QImage::Format_ARGB32_Premultiplied);
            layer.fill(Qt::black);
            InkWear::apply(&layer, QRectF(0, 0, 800, 500), _perCm, _kind, 7);
        };
        say("tinta sobre 800×500, primera vez", time(1, [&] { ink(InkWear::Kind::Print, 60); }));
        const auto again = time(50, [&] { ink(InkWear::Kind::Print, 60); });
        say("tinta sobre 800×500, otra vez", again);
        QVERIFY(again.median < 20);
        int step = 0;
        say("tinta con otro zoom cada vez", time(40, [&] { ink(InkWear::Kind::Pen, 30 * std::pow(1.07, step++)); }));
        QImage photo(900, 300, QImage::Format_ARGB32_Premultiplied);
        photo.fill(Qt::black);
        say("plumón que se corre, 900×300", time(30, [&] { InkWear::bleed(&photo, 60); }));
    }

    /** El tapete: hacerlo, leerlo y pintarlo a pantalla completa en cada zoom, quieto y en movimiento. */
    void theMat()
    {
        const QString kept = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/tapete";
        QVERIFY2(kept.contains("/test_textures/"), qPrintable(kept)); // la caché de las pruebas, nunca la de Aula
        QDir(kept).removeRecursively();
        for (int texels : { 37, 75, 96 }) {
            for (const char* how : { "hacerlo", "leerlo" }) {
                CuttingMat mat;
                int done = 0;
                const auto took = time(1, [&] {
                    mat.preload(texels, [&] { ++done; });
                    QElapsedTimer clock;
                    clock.start();
                    while (done < 2 && clock.elapsed() < 30000) {
                        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5);
                    }
                });
                QCOMPARE(done, 2);
                say(QStringLiteral("tapete a %1 px/cm: %2").arg(texels).arg(how), took);
                Turns::line(Turns::Turn::Quiet).waitForDone();
            }
        }
        CuttingMat mat;
        int done = 0;
        mat.preload(75, [&] { ++done; });
        QTRY_COMPARE_WITH_TIMEOUT(done, 2, 30000);
        const QSize screen(1512, 982);
        QImage canvas(screen * 2, QImage::Format_RGB32);
        canvas.setDevicePixelRatio(2);
        for (const bool settled : { false, true }) {
            for (qreal perCm : { 5.0, 12.0, 25.0, 45.0, 90.0, 180.0 }) {
                const auto one = [&](qreal _at) {
                    QPainter painter(&canvas);
                    painter.scale(perCm, perCm);
                    painter.translate(-_at, -_at / 2);
                    mat.paint(&painter, QRectF(_at, _at / 2, screen.width() / perCm, screen.height() / perCm), perCm, 2, settled);
                };
                one(0);
                QTest::qWait(settled ? 400 : 30); // la exacta, hecha en otro hilo
                qreal at = 0;
                if (qEnvironmentVariableIsSet("AULA_CUADROS")) {
                    QString each;
                    for (int i = 0; i < 40; ++i) {
                        each += QString::number(time(1, [&] { one(at += 0.37); }).median, 'f', 1) + ' ';
                    }
                    qInfo().noquote() << perCm << settled << each;
                }
                const auto took = time(40, [&] { one(at += 0.37); });
                say(QStringLiteral("pintar el tapete a %1 px/cm, %2").arg(perCm).arg(settled ? "quieto" : "en movimiento"), took);
                QVERIFY2(took.median < 40, qPrintable(QString::number(took.median)));
            }
        }
    }

    /** El corcho: leer la foto 4K a cada nivel y pintarla a pantalla completa, quieta y en movimiento. */
    void theCork()
    {
        for (int half : { 0, 1, 2, 3 }) {
            say(QStringLiteral("leer la foto del corcho, 1/%1").arg(1 << half), time(3, [&] {
                    QImageReader reader(":/images/corcho.jpg");
                    const QSize full = reader.size();
                    if (half > 0) {
                        reader.setScaledSize(full / (1 << half));
                    }
                    QVERIFY(!reader.read().isNull());
                }));
        }
        auto& cork = CorkTexture::instance();
        cork.loadAhead();
        const QSize screen(1512, 982);
        QImage canvas(screen * 2, QImage::Format_RGB32);
        canvas.setDevicePixelRatio(2);
        for (const bool settled : { false, true }) {
            for (qreal zoom : { 0.1, 0.25, 0.5, 1.0, 1.6 }) {
                const auto one = [&](qreal _at) {
                    QPainter painter(&canvas);
                    painter.scale(zoom, zoom);
                    painter.translate(-_at, -_at / 2);
                    cork.paint(&painter, QRectF(_at, _at / 2, screen.width() / zoom, screen.height() / zoom), zoom, 2, settled);
                };
                one(0);
                QTest::qWait(settled ? 400 : 60);
                qreal at = 0;
                const auto took = time(40, [&] { one(at += 3.7); });
                say(QStringLiteral("pintar el corcho al %1 %, %2").arg(zoom * 100).arg(settled ? "quieto" : "en movimiento"), took);
                QVERIFY2(took.median < 40, qPrintable(QString::number(took.median)));
            }
        }
    }

    /** Dibujar una carpeta de cada nivel, y leerla ya dibujada. */
    void theFolders()
    {
        ProjectContents one;
        one.exists = true; // si no, se dibuja siempre la carpeta vacía
        one.path = QStringLiteral("/ejemplo/Texturas");
        one.title = QStringLiteral("Una película de prueba");
        one.summary = QStringLiteral("Alguien vuelve a su pueblo y nadie le cree lo que vio.");
        const QColor manila = FolderArt::colors().first().first;
        QList<QImage> looks;
        // AULA_CAPTURA_NIVELES=<carpeta>: cada nivel, de tres proyectos, para comparar antes y después de tocar el dibujo.
        if (const QString out = qEnvironmentVariable("AULA_CAPTURA_NIVELES"); !out.isEmpty()) {
            for (int seed = 0; seed < 3; ++seed) {
                one.path = QStringLiteral("/ejemplo/Texturas %1").arg(seed);
                for (int level = 0; level <= ProjectContents::kLevels; ++level) {
                    one.record = level;
                    QVERIFY(FolderArt::paint(one, manila, 36).save(QStringLiteral("%1/%2-%3.png").arg(out).arg(level).arg(seed)));
                }
            }
            return;
        }
        // AULA_NIVEL=<n>: solo ese, repetido, para verlo con `sample`.
        if (const int only = qEnvironmentVariableIntValue("AULA_NIVEL"); only > 0) {
            one.record = only;
            say(QStringLiteral("nivel %1").arg(only), time(24, [&] { FolderArt::paint(one, manila, 36); }));
            return;
        }
        for (int level : { 0, 3, 5, 6, 9, 10 }) {
            one.record = level;
            QCOMPARE(one.level(), level);
            for (qreal scale : { 12.0, 36.0, 72.0 }) {
                QImage art;
                const auto drawn = time(3, [&] { art = FolderArt::paint(one, manila, scale); });
                if (scale == 12.0) {
                    QVERIFY(!looks.contains(art)); // cada nivel es otro dibujo: se está midiendo el que se dice
                    looks.append(art);
                }
                FolderArt::cached(one, manila, scale);
                FolderArt::waitForCache();
                const auto read = time(5, [&] { FolderArt::saved(one, manila, scale); });
                say(QStringLiteral("carpeta de nivel %1 a %2 px/cm").arg(level).arg(scale), drawn,
                    QStringLiteral("· leerla %1 ms · %2×%3").arg(read.median, 0, 'f', 1).arg(art.width()).arg(art.height()));
                QVERIFY2(read.median < 250, qPrintable(QString::number(read.median)));
            }
        }
    }
};

QTEST_MAIN(TestTextures)
#include "test_textures.moc"

#include <QPdfWriter>
#include <QProcess>
#include <QDesktopServices>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QMutex>
#include <QScrollBar>
#include <QSemaphore>
#include <QThread>
#include <QMenu>

#include <atomic>
#include "editor/credential.h"
#include "theme/turns.h"
#include "theme/sketches.h"
#include "theme/motion.h"
#include "editor/page_format.h"
#include "editor/cork_items.h"
#include "editor/card_deck.h"
#include "editor/carried_card.h"
#include "editor/video_links.h"
#include "storage/safe_write.h"
#include "storage/web.h"
#include "editor/page_editor.h"
#include "editor/cork_texture.h"
#include "editor/cork_documents.h"
#include "editor/page_view.h"
#include "editor/compare_pane.h"
#include "editor/pane_bar.h"
#include "editor/statistics_page.h"
#include "editor/time_view.h"
#include "document/work_time.h"
#include "document/statistics.h"
#include "storage/cork_board.h"
#include "storage/project_folder.h"
#include "theme/theme.h"
#include "theme/desk.h"
#include "theme/glass.h"
#include "theme/parallel.h"

#include <QApplication>
#include <QBuffer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QFile>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QPainter>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QToolButton>
#include <QPushButton>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QRandomGenerator>
#include <QTreeWidget>
#include "theme/glass_panel.h"
#include <QToolTip>
#include <QPdfWriter>
#include <QProcess>
#include <QtTest>
#include <sys/resource.h>
#include <mach/mach.h>

/**
 * El corcho: que se guarde y se reabra igual, que nunca pise lo que otro programa escribió, que
 * no escriba sobre un archivo que no pudo leer, que ⌘Z regrese todo y que se pinte en cualquier
 * zoom. Con AULA_CORCHO_CAPTURAS=<carpeta> deja capturas para revisarlo a ojo.
 */
namespace {
/** Intervalos entre cuadros pintados de un widget mientras dura algo (en ms). */
struct Frames {
    QList<qreal> gaps;
    qreal median() const { return pick(0.5); }
    qreal p95() const { return pick(0.95); }
    qreal pick(qreal _q) const
    {
        if (gaps.isEmpty()) {
            return 0;
        }
        auto sorted = gaps;
        std::sort(sorted.begin(), sorted.end());
        return sorted.at(qMin(int(sorted.size() * _q), int(sorted.size()) - 1));
    }
};
class PaintClock : public QObject
{
public:
    QElapsedTimer clock;
    qint64 last = -1;
    Frames frames;
    bool eventFilter(QObject*, QEvent* _event) override
    {
        if (_event->type() == QEvent::Paint) {
            const qint64 now = clock.nsecsElapsed();
            if (last >= 0) {
                frames.gaps.append((now - last) / 1e6);
            }
            last = now;
        }
        return false;
    }
};
static Frames watchFrames(QWidget* _widget, int _ms)
{
    PaintClock clock;
    clock.clock.start();
    _widget->installEventFilter(&clock);
    QTest::qWait(_ms);
    _widget->removeEventFilter(&clock);
    return clock.frames;
}

} // namespace

/** Recibe los vínculos en lugar del navegador. */
class LinkCatcher : public QObject
{
    Q_OBJECT
public:
    QStringList opened;
public slots:
    void open(const QUrl& _url) { opened << _url.toString(); }
};


/**
 * Cuánta sombra hay debajo de un papel (0 a 1, respecto a la mesa sola), entre su orilla y el final de _band. _with y
 * _bare son el mismo cuadro con los papeles y sin ellos, así que la textura de la mesa se cancela. De lejos la sombra
 * mide un píxel y comparte renglón con el papel: se descuenta lo que el papel cubre de ese renglón.
 */
static qreal shadeOf(const QImage& _with, const QImage& _bare, const QRectF& _band)
{
    const QRectF band(_band.topLeft() * _with.devicePixelRatio(), _band.size() * _with.devicePixelRatio());
    const int left = qCeil(band.left()), right = int(band.right());
    const int top = int(band.top()) - 3, bottom = qCeil(band.bottom()) + 1;
    if (top < 2 || left < 0 || bottom >= _with.height() || right >= _with.width() || right <= left) {
        return -1;
    }
    const auto row = [left, right](const QImage& _image, int _y) {
        qreal sum = 0;
        for (int x = left; x < right; ++x) {
            sum += qGray(_image.pixel(x, _y));
        }
        return sum / (right - left);
    };
    const qreal paper = (row(_with, top - 1) + row(_with, top)) / 2;
    qreal missing = 0, table = 0;
    for (int y = top; y < bottom; ++y) {
        const qreal covered = std::clamp(band.top() - y, 0.0, 1.0);
        const qreal bare = row(_bare, y);
        missing += covered * paper + (1 - covered) * bare - row(_with, y);
        table += (1 - covered) * bare;
    }
    return missing / (table * band.height() / (bottom - band.top()));
}

/** Lo más que brinca la sombra de un cuadro al siguiente, sin contar lo que cambia parejo con el zoom. */
static qreal worstShade(const QVector<qreal>& _shade, int* _at)
{
    qreal worst = 0;
    for (int i = 1; i < _shade.size(); ++i) {
        if (_shade[i] >= 0 && _shade[i - 1] >= 0 && std::abs(_shade[i] - _shade[i - 1]) > worst) {
            worst = std::abs(_shade[i] - _shade[i - 1]);
            *_at = i;
        }
    }
    return worst;
}

class TestCork : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    int m_count = 0;

    ProjectFolder project()
    {
        QString error;
        ++m_count;
        return ProjectFolder::create(m_root.filePath(QString("p%1").arg(m_count)),
                                     QString("Corcho %1").arg(m_count), Manuscript::Kind::Screenplay,
                                     &error);
    }
    QString photo()
    {
        QImage image(1200, 800, QImage::Format_RGB32);
        QPainter painter(&image);
        QLinearGradient gradient(0, 0, 1200, 800);
        gradient.setColorAt(0, QColor("#3B6EA8"));
        gradient.setColorAt(1, QColor("#E7B35A"));
        painter.fillRect(image.rect(), gradient);
        painter.setPen(QPen(Qt::white, 30));
        painter.drawEllipse(QPoint(600, 400), 250, 250);
        painter.end();
        const QString path = m_root.filePath("foto de prueba.jpg");
        image.save(path);
        return path;
    }
    static QByteArray disk(const ProjectFolder& _p)
    {
        QFile file(QDir(_p.path()).filePath(CorkBoard::kFile));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static QList<QGraphicsItem*> notes(CorkPage& _page)
    {
        QList<QGraphicsItem*> list;
        for (auto item : _page.view()->scene()->items()) {
            if (item->type() == QGraphicsItem::UserType + 1) {
                list.append(item);
            }
        }
        return list;
    }

private slots:
    /** La fila única: lo que se ve va primero, lo callado espera a la quietud y cada quien suelta lo suyo. */
    void backgroundWorkTakesTurns()
    {
        using Turns::Turn;
        QMutex lock;
        QStringList order;
        const auto note = [&](const QString& _name) {
            return [&, _name] {
                QMutexLocker on(&lock);
                order << _name;
            };
        };
        // De uno en uno: por prioridad y, a igual prioridad, como llegaron.
        {
            Turns::Line one(Turn::Seen, 1);
            QSemaphore gate;
            one.start([&] { gate.acquire(); });
            one.start(note("a"), 1);
            one.start(note("b"), 1);
            one.start(note("primero"), 5);
            gate.release();
            QVERIFY(one.waitForDone(5000));
            QCOMPARE(order, QStringList({ "primero", "a", "b" }));
        }
        // Algo se mueve: a la vez, solo unos cuantos, y lo callado ni empieza.
        const auto move = [] {
            Turns::moving();
            Turns::moving();
        };
        move();
        QVERIFY(Turns::yielding());
        std::atomic<int> now { 0 }, most { 0 }, quiet { 0 };
        Turns::Line seen(Turn::Seen), still(Turn::Quiet, 1);
        still.start([&] { ++quiet; });
        for (int i = 0; i < 12; ++i) {
            seen.start([&] {
                const int here = ++now;
                for (int top = most; here > top && !most.compare_exchange_weak(top, here);) { }
                QThread::msleep(10);
                --now;
            });
        }
        for (int i = 0; i < 10; ++i) {
            move();
            QTest::qWait(10);
        }
        QVERIFY2(most <= 4, qPrintable(QString::number(most)));
        QCOMPARE(int(quiet), 0);
        QTRY_VERIFY(!Turns::yielding()); // quieto: sale sola, sin que nadie la empuje
        QTRY_COMPARE(int(quiet), 1);
        QVERIFY(seen.waitForDone(5000));
        // Quien espera no se queda atorado aunque algo se mueva.
        move();
        still.start([&] { ++quiet; });
        QVERIFY(still.waitForDone(5000));
        QCOMPARE(int(quiet), 2);
        // Soltar lo propio no toca lo de los demás.
        QSemaphore gate;
        int mine = 0, other = 0;
        Turns::Line a(Turn::Seen, 1), b(Turn::Seen, 1);
        a.start([&] { gate.acquire(); });
        b.start([&] { gate.acquire(); });
        a.start([&] { ++mine; });
        b.start([&] { ++other; });
        a.clear();
        gate.release(2);
        QVERIFY(a.waitForDone(5000) && b.waitForDone(5000));
        QCOMPARE(mine, 0);
        QCOMPARE(other, 1);
    }

    /**
     * Donde algo claro se junta con algo oscuro, el vidrio no enciende lo claro: al bajar el corcho, su orilla cruzaba la
     * cápsula como una raya naranja (el autor, 23-dic). En ningún tono ni forma de vidrio.
     */
    void anEdgeBehindTheGlassDoesNotGlow()
    {
        const auto before = Glass::settings();
        const auto back = qScopeGuard([before] { Glass::setSettings(before); });
        const QColor cork(196, 156, 114), desk(30, 31, 35);
        for (const bool light : { false, true }) {
            for (const QString tone : { "neutro", "azul" }) {
                auto settings = before;
                settings.light = light;
                settings.tone = tone;
                Glass::setSettings(settings);
                QWidget host;
                host.resize(260, 700);
                QWidget pane(&host);
                pane.setGeometry(40, 40, 62, 600);
                auto skin = GlassSkin::install(&pane, 31);
                skin->setVivid(true);
                const auto look = [&](int _edge) {
                    QImage behind(pane.size(), QImage::Format_RGB32);
                    behind.fill(desk);
                    QPainter(&behind).fillRect(0, 0, behind.width(), _edge, cork);
                    skin->setBackdrop(behind);
                    QImage image(pane.size(), QImage::Format_ARGB32_Premultiplied);
                    image.fill(Qt::transparent);
                    pane.render(&image);
                    return image;
                };
                const QImage none = look(0), all = look(600);
                for (const int edge : { 150, 300, 450 }) {
                    const QImage half = look(edge);
                    for (int y = 60; y < 540; ++y) {
                        const auto warm = [y](const QImage& _image) { return qRed(_image.pixel(31, y)) - qBlue(_image.pixel(31, y)); };
                        const auto bright = [y](const QImage& _image) { return qGray(_image.pixel(31, y)); };
                        QVERIFY2(warm(half) <= std::max(warm(none), warm(all)) + 4 && bright(half) <= std::max(bright(none), bright(all)) + 4,
                                 qPrintable(QString("%1 %2, orilla %3, renglón %4: tibio %5 (%6 y %7), claro %8 (%9 y %10)").arg(light).arg(tone)
                                                .arg(edge).arg(y).arg(warm(half)).arg(warm(none)).arg(warm(all)).arg(bright(half)).arg(bright(none)).arg(bright(all))));
                    }
                }
            }
        }
    }

    /** El autor, 23-dic: «se tardó en que se vieran reflejadas las hojas» en el menú de la derecha. */
    void theDrawerIsReadyBeforeItOpens()
    {
        auto p = project();
        QString error, text;
        for (int i = 0; i < 90; ++i) {
            text += QString("INT. CASA %1 - DÍA\n\nAna entra y deja las bolsas en la mesa.\n\nANA\n¿Dónde está?\n\n").arg(i);
        }
        QVERIFY(p.writeDocument("texto.md", text, &error));
        const auto other = p.addDocument(Manuscript::Kind::Screenplay, "Otro guion", text);
        QVERIFY(!other.file.isEmpty());
        QSettings().setValue("corcho/cajon-abierto", false);
        Sketches::clear();
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.setDrawerOpen(false);
        page.setCurrentDocument(other.file); // lo abierto a la izquierda, que no es el principal
        QTest::qWait(1000); // primero termina de bajar el corcho
        QTRY_COMPARE(page.drawerBlanks(), 0);
        page.setDrawerOpen(true);
        QCOMPARE(page.drawerDocument(), other.file);
        QCOMPARE(page.drawerBlanks(), 0); // desde el primer cuadro
        page.setDrawerOpen(false);
        Sketches::waitForDone();
        // Y si se abre antes de que dé tiempo: las de la última vez, nunca en blanco.
        CorkPage again;
        again.resize(1200, 800);
        again.show();
        QVERIFY(again.setProject(p));
        again.setCurrentDocument(other.file);
        again.setDrawerOpen(true);
        QCOMPARE(again.drawerDocument(), other.file);
        QCOMPARE(again.drawerBlanks(), 0);
        again.setDrawerOpen(false);
        QSettings().setValue("corcho/cajon-abierto", false);
    }

    /** Repartir entre núcleos es solo para ir más rápido: ni un píxel puede cambiar. */
    void sharingTheWorkChangesNoPixel()
    {
        const auto both = [](const std::function<QImage()>& _draw) {
            Parallel::setAlone(true);
            const QImage alone = _draw();
            Parallel::setAlone(false);
            for (int i = 0; i < 5; ++i) {
                if (_draw() != alone) {
                    return false;
                }
            }
            return !alone.isNull();
        };
        // El vidrio, sobre un fondo con mucho detalle.
        QImage behind(1200, 900, QImage::Format_RGB32);
        QRandomGenerator random(7);
        for (int y = 0; y < behind.height(); ++y) {
            for (int x = 0; x < behind.width(); ++x) {
                behind.setPixel(x, y, (random.generate() & 0x3f3f3f) + ((x / 40 + y / 40) % 2 ? 0xffa06030 : 0xff204060));
            }
        }
        QVERIFY(both([&] {
            QWidget pane;
            pane.setAttribute(Qt::WA_TranslucentBackground);
            pane.resize(behind.size());
            GlassSkin::install(&pane, 26)->setBackdrop(behind);
            QImage seen(behind.size(), QImage::Format_ARGB32_Premultiplied);
            seen.fill(Qt::transparent);
            pane.render(&seen, {}, {}, QWidget::DrawChildren);
            return seen;
        }));
        // El corcho en movimiento; y además igual a como lo estira QPainter.
        auto& cork = CorkTexture::instance();
        cork.loadAhead();
        for (const qreal zoom : { 0.07, 0.21, 0.5, 0.93, 1.7, 5.2 }) {
            const QPointF corner(-1234.5, 777.25);
            const QSize size(900, 600);
            const auto world = QTransform::fromScale(zoom, zoom).translate(-corner.x(), -corner.y());
            const QRectF scene(corner, QSizeF(size) / zoom);
            const auto draw = [&] {
                QImage image(size, QImage::Format_RGB32);
                image.fill(Qt::magenta);
                QPainter p(&image);
                p.setTransform(world);
                cork.paint(&p, scene, zoom, 1.0, false);
                return image;
            };
            QVERIFY(both(draw));
            const QImage now = draw();
            const auto stretched = [&](bool _smooth) {
                QImage image(size, QImage::Format_RGB32);
                QPainter p(&image);
                p.setTransform(world);
                p.setRenderHint(QPainter::SmoothPixmapTransform, _smooth);
                const QPixmap level = cork.levelPixmap(zoom);
                const QSizeF tile = cork.tileSize();
                for (qreal y = std::floor(scene.top() / tile.height()) * tile.height(); y < scene.bottom(); y += tile.height()) {
                    for (qreal x = std::floor(scene.left() / tile.width()) * tile.width(); x < scene.right(); x += tile.width()) {
                        p.drawPixmap(QRectF(QPointF(x, y), tile), level, QRectF(QPointF(), QSizeF(level.size())));
                    }
                }
                return image;
            };
            // Al estirar sin suavizar, cada quien redondea a su modo el píxel que toma. La vara es la misma foto
            // estirada con suavizado: la de ahora tiene que parecérsele al menos tanto como la de QPainter.
            const auto apart = [&](const QImage& _one, const QImage& _other) {
                qint64 off = 0;
                for (int y = 2; y < size.height() - 2; ++y) {
                    for (int x = 2; x < size.width() - 2; ++x) {
                        off += std::abs(qGray(_one.pixel(x, y)) - qGray(_other.pixel(x, y)));
                    }
                }
                return double(off) / ((size.width() - 4) * (size.height() - 4));
            };
            const QImage fine = stretched(true);
            const double ours = apart(now, fine);
            const double painter = apart(stretched(false), fine);
            qInfo() << "corcho a" << zoom << "lejos de la suavizada: ahora" << ours << "QPainter" << painter;
            for (int y = 0; y < size.height(); ++y) {
                for (int x = 0; x < size.width(); ++x) {
                    QVERIFY(now.pixel(x, y) != QColor(Qt::magenta).rgb());
                }
            }
            QVERIFY2(ours <= painter * 1.05 + 0.05, qPrintable(QString("%1 contra %2").arg(ours).arg(painter)));
        }
    }

    /** Un clic en un vínculo del papel lo abre; en lo demás, elige (el autor, 22-dic). */
    void linksOnThePaperOpen()
    {
        QTemporaryDir dir;
        auto p = ProjectFolder::create(dir.path(), "Vínculos", Manuscript::Kind::Screenplay);
        CorkPage page;
        page.resize(1000, 700);
        QVERIFY(page.setProject(p));
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto note = page.addNote(CorkBoard::Kind::PostIt, QColor("#F9C6D3"), CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        page.finishEditing();
        note->setText("Ver\nhttps://a.test/x");
        page.view()->centerOn(note);
        LinkCatcher catcher;
        QDesktopServices::setUrlHandler("https", &catcher, "open");
        const auto done = qScopeGuard([] { QDesktopServices::unsetUrlHandler("https"); });
        const auto text = note->text();
        const auto pointAt = [&](int _block, int _letter) {
            const auto block = text->document()->findBlockByNumber(_block);
            const auto line = block.layout()->lineAt(0);
            const QPointF at = text->document()->documentLayout()->blockBoundingRect(block).topLeft()
                + QPointF(line.cursorToX(_letter) + 1, line.y() + line.height() / 2);
            return page.view()->mapFromScene(note->mapToScene(text->mapToParent(at)));
        };
        QTest::mouseClick(page.view()->viewport(), Qt::LeftButton, {}, pointAt(0, 1));
        QVERIFY(catcher.opened.isEmpty());
        QTest::mouseClick(page.view()->viewport(), Qt::LeftButton, {}, pointAt(1, 6));
        QCOMPARE(catcher.opened, QStringList{ "https://a.test/x" });
    }

    /** La mesa solo se pinta donde se ve: alrededor de las hojas tiene que ser la misma de siempre. */
    void theDeskAroundTheSheetsIsWhole()
    {
        PageView view;
        view.reset(Manuscript::Kind::Novel, "Times New Roman", {}, nullptr, 12.0)
            ->setParagraphs(Manuscript::parse(Manuscript::Kind::Novel, QString("Un párrafo.\n\n").repeated(120)), false);
        view.resize(1300, 900);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        for (const qreal zoom : { 0.31, 0.77, 1.0 }) {
            view.setZoom(zoom);
            view.verticalScrollBar()->setValue(int(PageFormat::pageSize().height() * zoom * 0.7));
            QTest::qWait(400);
            const QImage seen = view.viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
            QImage desk(seen.size(), QImage::Format_RGB32);
            desk.setDevicePixelRatio(seen.devicePixelRatio());
            {
                QPainter p(&desk);
                Desk::instance()->paint(&p, view.viewport(), view.viewport()->rect());
            }
            const qreal ratio = seen.devicePixelRatio();
            int around = 0, wrong = 0, holes = 0;
            for (int y = 0; y < seen.height(); y += 2) {
                for (int x = 0; x < seen.width(); x += 2) {
                    const QPointF at = view.mapToScene(QPoint(int(x / ratio), int(y / ratio)));
                    const QSizeF page = PageFormat::pageSize();
                    const qreal down = at.y() - std::floor(at.y() / view.pagePitch()) * view.pagePitch();
                    const qreal edge = 30 / zoom; // la sombra de la hoja
                    const bool out = at.x() < -edge || at.x() > page.width() + edge;
                    const qreal in = 5 / zoom;
                    if (out) {
                        ++around;
                        wrong += seen.pixel(x, y) != desk.pixel(x, y);
                    } else if (at.y() > 0 && at.x() > in && at.x() < in + 20 && down > in && down < page.height() - in) {
                        holes += seen.pixel(x, y) != QColor(0xFD, 0xFB, 0xD4).rgb(); // el margen, crema parejo
                    }
                }
            }
            QVERIFY(around > 1000);
            QCOMPARE(wrong, 0);
            QCOMPARE(holes, 0);
        }
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("PruebaAula");
        QCoreApplication::setApplicationName("PruebaCorcho" + qEnvironmentVariable("AULA_PRUEBA"));
        QSettings().clear();
        Theme::loadFonts();
    }

    void jsonRoundTrip()
    {
        CorkBoard board;
        CorkBoard::Item a{ "a", CorkBoard::Kind::PostIt, QRectF(10, 20, 200, 200), QColor("#FDF2A0"),
                           CorkBoard::Ruling::Blank, "Rolán pierde el\ntren", {} };
        CorkBoard::Item b{ "b", CorkBoard::Kind::Card, QRectF(-300, 50, 330, 198), QColor("#FBFAF5"),
                           CorkBoard::Ruling::Lines, "ESCENA 3", {} };
        CorkBoard::Item c{ "c", CorkBoard::Kind::Photo, QRectF(400, 0, 260, 180), {},
                           CorkBoard::Ruling::Blank, {}, "corcho/foto.jpg", QColor("#2F62B0"),
                           CorkBoard::PinStyle::Tape };
        b.pinStyle = CorkBoard::PinStyle::MapPin;
        board.items = { a, b, c };
        board.threads = { { "a", "b", QColor("#B8322A") } };
        CorkBoard back;
        QVERIFY(CorkBoard::fromJson(board.toJson(), &back));
        QCOMPARE(back, board);
        QCOMPARE(back.items.at(2).pin, QColor("#2F62B0"));
        QVERIFY(!back.items.at(0).pin.isValid()); // sin color propio, la chincheta de inicio
        QCOMPARE(back.items.at(1).pinStyle, CorkBoard::PinStyle::MapPin);
        QCOMPARE(back.items.at(2).pinStyle, CorkBoard::PinStyle::Tape);
        QVERIFY(!board.toJson().contains("bola")); // la de siempre no se escribe
        // Vacío es un corcho vacío; basura no es un corcho (y no se toca nada).
        QVERIFY(CorkBoard::fromJson("", &back));
        QVERIFY(back.isEmpty());
        CorkBoard untouched = board;
        QVERIFY(!CorkBoard::fromJson("{ esto no es json", &untouched));
        QCOMPARE(untouched, board);
    }

    void addSaveAndReopen()
    {
        const auto p = project();
        {
            CorkPage page;
            page.resize(1200, 800);
            QVERIFY(page.setProject(p));
            page.addNote(CorkBoard::Kind::PostIt, QColor("#F9C6D3"), CorkBoard::Ruling::Blank,
                         QPointF(0, 0), false);
            page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Grid, QPointF(300, 0), false);
            page.addPhotos({ photo() }, QPointF(700, 100));
            QCOMPARE(page.board().items.size(), 3);
            QVERIFY(page.saveNow());
        }
        // La foto se copió al proyecto; el original sigue donde estaba.
        QVERIFY(QFile::exists(QDir(p.path()).filePath("corcho/foto de prueba.jpg")));
        QVERIFY(QFile::exists(m_root.filePath("foto de prueba.jpg")));
        CorkPage page;
        QVERIFY(page.setProject(p));
        const auto board = page.board();
        QCOMPARE(board.items.size(), 3);
        QCOMPARE(board.items.at(0).color, QColor("#F9C6D3"));
        QCOMPARE(board.items.at(1).ruling, CorkBoard::Ruling::Grid);
        QCOMPARE(board.items.at(2).kind, CorkBoard::Kind::Photo);
        QCOMPARE(board.items.at(2).file, QString("corcho/foto de prueba.jpg"));
    }

    void textIsSavedWhileWriting()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(page.setProject(p));
        auto note = page.addNote(CorkBoard::Kind::PostIt);
        QVERIFY(page.editingText());
        QTest::keyClicks(page.view()->viewport(), "Idea");
        // Aun sin terminar de escribir, guardar lleva el texto.
        QVERIFY(page.saveNow());
        QVERIFY(disk(p).contains("Idea"));
        QVERIFY(note);
    }

    void undoAndRedo()
    {
        const auto p = project();
        CorkPage page;
        QVERIFY(page.setProject(p));
        page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(300, 0), false);
        QCOMPARE(page.board().items.size(), 2);
        page.undo();
        QCOMPARE(page.board().items.size(), 1);
        page.undo();
        QCOMPARE(page.board().items.size(), 0);
        page.redo();
        page.redo();
        QCOMPARE(page.board().items.size(), 2);
        QCOMPARE(page.board().items.at(1).ruling, CorkBoard::Ruling::Lines);
    }

    void neverOverwritesOutsideChanges()
    {
        const auto p = project();
        CorkPage page;
        QVERIFY(page.setProject(p));
        page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        QVERIFY(page.saveNow());
        // Otro programa (Claude, Obsidian) escribe el corcho mientras aquí hay un cambio.
        CorkBoard theirs;
        theirs.items = { { "fuera", CorkBoard::Kind::PostIt, QRectF(0, 0, 200, 200), {},
                           CorkBoard::Ruling::Blank, "de fuera", {} } };
        QFile file(QDir(p.path()).filePath(CorkBoard::kFile));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(theirs.toJson());
        file.close();
        page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(300, 0), false);
        QVERIFY(page.saveNow());
        // Lo de fuera sigue intacto en su lugar y lo de aquí quedó en una copia.
        QVERIFY(disk(p).contains("de fuera"));
        const auto asides = QDir(QDir(p.path()).filePath(".aula"))
                                .entryList({ "corcho (conflicto *).json" }, QDir::Files);
        QCOMPARE(asides.size(), 1);
        CorkBoard mine;
        QFile aside(QDir(p.path()).filePath(".aula/" + asides.first()));
        QVERIFY(aside.open(QIODevice::ReadOnly));
        QVERIFY(CorkBoard::fromJson(aside.readAll(), &mine));
        QCOMPARE(mine.items.size(), 2);
        // Y se ve lo de fuera (lo de aquí se puede recuperar con ⌘Z o de la copia).
        QCOMPARE(page.board().items.size(), 1);
        page.undo();
        QCOMPARE(page.board().items.size(), 2);
    }

    /** El corcho cambia, o se daña, justo cuando Aula lo guarda. */
    void aCorkChangedWhileSavingLosesNothing()
    {
        const auto p = project();
        const auto put = [&](const QByteArray& _what) {
            QFile file(QDir(p.path()).filePath(CorkBoard::kFile));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(_what) == _what.size());
        };
        const auto aside = [&](const QString& _pattern) {
            const QDir dir(QDir(p.path()).filePath(".aula"));
            const auto names = dir.entryList({ _pattern }, QDir::Files);
            QFile file(names.size() == 1 ? dir.filePath(names.first()) : QString());
            return names.size() == 1 && file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        CorkPage page;
        QVERIFY(page.setProject(p));
        page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        QVERIFY(page.saveNow());
        CorkBoard theirs;
        theirs.items = { { "fuera", CorkBoard::Kind::PostIt, QRectF(0, 0, 200, 200), {},
                           CorkBoard::Ruling::Blank, "de fuera", {} } };
        page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(300, 0), false);
        SafeWrite::beforeNextReplace([&] { put(theirs.toJson()); });
        QVERIFY(page.saveNow());
        QVERIFY(disk(p).contains("de fuera"));
        CorkBoard mine;
        QVERIFY(CorkBoard::fromJson(aside("corcho (conflicto *).json"), &mine));
        QCOMPARE(mine.items.size(), 2);

        // Otro programa lo deja a medias con el corcho abierto: queda aparte, entero, y lo de aquí se guarda.
        put("{ \"elementos\": [ a medias");
        page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(600, 0), false);
        QVERIFY(page.saveNow());
        QCOMPARE(aside("corcho (dañado *).json"), QByteArray("{ \"elementos\": [ a medias"));
        QVERIFY(disk(p).contains("de fuera"));
        CorkBoard now;
        QVERIFY(CorkBoard::fromJson(QByteArray(disk(p)), &now));
        QCOMPARE(now.items.size(), 2);
    }

    void unreadableFileIsNotOverwritten()
    {
        const auto p = project();
        QDir(p.path()).mkpath(".aula");
        QFile file(QDir(p.path()).filePath(CorkBoard::kFile));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ \"elementos\": [ medio archivo");
        file.close();
        CorkPage page;
        QString error;
        QVERIFY(!page.setProject(p, &error));
        QVERIFY(!error.isEmpty());
        page.addNote(CorkBoard::Kind::PostIt);
        QVERIFY(page.saveNow());
        QCOMPARE(disk(p), QByteArray("{ \"elementos\": [ medio archivo"));
    }

    void removedItemsGoToTheTrash()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(page.setProject(p));
        auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        note->setSelected(true);
        QTest::keyClick(page.view()->viewport(), Qt::Key_Backspace);
        QCOMPARE(page.board().items.size(), 0);
        QFile trash(QDir(p.path()).filePath("_papelera/corcho.jsonl"));
        QVERIFY(trash.open(QIODevice::ReadOnly));
        QVERIFY(trash.readAll().contains("\"quitado\""));
    }

    void doubleClickOnTheCorkAddsAPostIt()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        QTest::mouseDClick(page.view()->viewport(), Qt::LeftButton, {}, QPoint(500, 400));
        QCOMPARE(page.board().items.size(), 1);
        QCOMPARE(page.board().items.first().kind, CorkBoard::Kind::PostIt);
    }

    void doubleClickWritesWhereClicked()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(-100, -100), false);
        note->setText("uno dos");
        page.commit();
        auto viewport = page.view()->viewport();
        // Un clic solo elige: no se pone a escribir (ni después de un rato).
        const QPoint paper = page.view()->mapFromScene(note->mapToScene(QPointF(100, 150)));
        QTest::mouseClick(viewport, Qt::LeftButton, {}, paper);
        QTest::mouseClick(viewport, Qt::LeftButton, {}, paper);
        QTest::qWait(QApplication::doubleClickInterval() + 100);
        QVERIFY(note->isSelected());
        QVERIFY(!note->editing());
        // Doble clic justo después de «uno»: el cursor queda ahí y lo que se escribe entra ahí.
        auto text = note->text();
        const QTextLine line = text->document()->firstBlock().layout()->lineAt(0);
        const qreal x = line.cursorToX(3);
        const QPointF local = text->mapToParent(QPointF(text->document()->documentMargin() + x + 0.5,
                                                        text->document()->documentMargin() + line.height() / 2));
        QTest::mouseDClick(viewport, Qt::LeftButton, {}, page.view()->mapFromScene(note->mapToScene(local)));
        QVERIFY(note->editing());
        QCOMPARE(text->textCursor().position(), 3);
        QTest::keyClicks(text->scene()->views().first()->viewport(), "!");
        QCOMPARE(text->toPlainText(), QString("uno! dos"));
    }

    void toolbarFollowsTheSelection()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1200, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto card = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        const auto visibleButtons = [&page] {
            QStringList tips;
            for (auto button : page.findChildren<QToolButton*>()) {
                if (button->isVisibleTo(&page)) {
                    tips << button->toolTip().section(". Clic:", 0, 0);
                }
            }
            return tips;
        };
        page.view()->scene()->clearSelection();
        QTest::qWait(20);
        QVERIFY(visibleButtons().contains("Ficha con renglones")); // crear
        card->setSelected(true);
        QTest::qWait(20);
        const QStringList tips = visibleButtons();
        QVERIFY(!tips.contains("Ficha con renglones"));
        QVERIFY(tips.contains("Renglones"));  // el rayado de la ficha elegida
        QVERIFY(tips.contains("Color de la ficha")); // su color, en un desplegable
        // Cambiar el rayado desde la barra.
        for (auto button : page.findChildren<QToolButton*>()) {
            if (button->isVisibleTo(&page) && button->toolTip() == "Renglones") {
                button->click();
                break;
            }
        }
        QCOMPARE(page.board().items.first().ruling, CorkBoard::Ruling::Lines);
        page.undo();
        QCOMPARE(page.board().items.first().ruling, CorkBoard::Ruling::Blank);
    }

    void toastComesAndGoesAndShakeReturns()
    {
        QWidget host;
        host.resize(800, 500);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        Motion::toast(&host, "Exportado: guion.pdf");
        auto toast = host.findChild<QWidget*>("avisoFlotante");
        QVERIFY(toast && toast->isVisible());
        QTest::qWait(300);
        QVERIFY(qAbs(toast->geometry().center().x() - 400) <= 1); // centrado
        QVERIFY(toast->geometry().bottom() < 500);
        if (const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !folder.isEmpty()) {
            host.grab().save(folder + "/aviso.png");
            Motion::toast(&host, "No se pudo guardar", true);
            QTest::qWait(300);
            host.grab().save(folder + "/aviso-error.png");
        }
        QTRY_VERIFY_WITH_TIMEOUT(!toast->isVisible(), 7000); // se va solo
        // La sacudida deja todo donde estaba.
        QWidget child(&host);
        child.setGeometry(100, 100, 50, 20);
        child.show();
        Motion::shake(&child);
        QTest::qWait(80);
        QVERIFY(child.pos() != QPoint(100, 100));
        QTRY_COMPARE_WITH_TIMEOUT(child.pos(), QPoint(100, 100), 1000);
    }

    void maxZoomShowsTheWhole4KCork()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1500, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setZoomCentered(100);
        // Al máximo, la foto 4K entera cabe justo de orilla a orilla.
        const qreal tile = CorkTexture::instance().tileSize().width() * page.view()->zoom();
        QVERIFY2(qAbs(tile - page.view()->viewport()->width()) < 1.0, qPrintable(QString::number(tile)));
    }

    void dragMovesAndPinDragTiesAThread()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto a = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(-400, -100), false);
        auto b = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(100, -100), false);
        auto viewport = page.view()->viewport();
        // Arrastrar desde el centro de A la mueve.
        const QPoint from = page.view()->mapFromScene(a->sceneBoundingRect().center() + QPointF(0, 30));
        const QPointF before = a->pos();
        QTest::mousePress(viewport, Qt::LeftButton, {}, from);
        QTest::mouseMove(viewport, from + QPoint(20, 10));
        QTest::mouseMove(viewport, from + QPoint(60, 40));
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, from + QPoint(60, 40));
        QVERIFY(a->pos() != before);
        // Desde la chincheta de A hasta B: un hilo.
        const QPoint start = page.view()->mapFromScene(a->mapToScene(QPointF(165, 13)));
        const QPoint end = page.view()->mapFromScene(b->sceneBoundingRect().center());
        QTest::qWait(QApplication::doubleClickInterval() + 50); // que no cuente como doble clic
        QTest::mousePress(viewport, Qt::LeftButton, {}, start);
        QTest::mouseMove(viewport, (start + end) / 2);
        QTest::mouseMove(viewport, end);
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, end);
        QCOMPARE(page.board().threads.size(), 1);
        QVERIFY(page.saveNow());
        CorkPage again;
        QVERIFY(again.setProject(p));
        QCOMPARE(again.board().threads.size(), 1);
    }

    void draggingOnTheCorkChoosesAnArea()
    {
        // Como en el escritorio (el autor, 22-dic), y fluido: con 400 papeles, de cerca y de lejos (con el mapa).
        const auto p = project();
        CorkPage page;
        page.resize(1440, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        for (int i = 0; i < 400; ++i) {
            auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank,
                                     QPointF((i % 20) * 240, (i / 20) * 240), false);
            note->setText(QString("Idea %1").arg(i));
        }
        page.commit();
        auto view = page.view();
        auto port = view->viewport();
        const auto send = [&](QEvent::Type _type, const QPoint& _at, Qt::MouseButton _button, Qt::KeyboardModifiers _keys = {}) {
            QMouseEvent event(_type, QPointF(_at), port->mapToGlobal(QPointF(_at)), _button,
                              _type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, _keys);
            QCoreApplication::sendEvent(port, &event);
        };
        for (const qreal zoom : { 0.15, 0.09 }) {
            view->setView(QPointF(2400, 2400), zoom);
            QTest::qWait(900);
            QVector<qint64> area, move;
            const auto drag = [&](QVector<qint64>& _into, const QPoint& _from, const QPoint& _to, Qt::KeyboardModifiers _keys = {}) {
                QTest::qWait(QApplication::doubleClickInterval() + 50);
                send(QEvent::MouseButtonPress, _from, Qt::LeftButton, _keys);
                const QPointF scrolled = view->mapToScene(0, 0);
                for (int i = 1; i <= 50; ++i) {
                    QElapsedTimer clock;
                    clock.start();
                    send(QEvent::MouseMove, _from + (_to - _from) * i / 50, Qt::NoButton, _keys);
                    port->repaint(); // la vista entera: más de lo que cuesta de verdad
                    _into.append(clock.nsecsElapsed() / 1000);
                    QCoreApplication::processEvents();
                }
                QCOMPARE(view->mapToScene(0, 0), scrolled); // el corcho no se desplaza
                QElapsedTimer clock;
                clock.start();
                send(QEvent::MouseButtonRelease, _to, Qt::LeftButton, _keys);
                port->repaint();
                qInfo() << "soltar:" << clock.nsecsElapsed() / 1000 << "µs";
            };
            // De la esquina de afuera a la mitad: 10 por 10.
            const QPoint from = view->mapFromScene(QPointF(-150, -150));
            const QPoint half = view->mapFromScene(QPointF(9.5 * 240 + 100, 9.5 * 240 + 100));
            drag(area, from, half);
            const int chosen = int(page.selectedNotes().size());
            QCOMPARE(chosen, 100);
            // Con ⇧ se suma.
            const QPoint corner = view->mapFromScene(QPointF(20 * 240 + 100, 20 * 240 + 100));
            drag(area, corner, view->mapFromScene(QPointF(19 * 240 - 30, 19 * 240 - 30)), Qt::ShiftModifier);
            QCOMPARE(page.selectedNotes().size(), 101);
            // Se toma uno y van todos; un solo ⌘Z.
            const CorkBoard before = page.board();
            CorkNote* one = page.selectedNotes().first();
            const QPoint grab = view->mapFromScene(one->sceneBoundingRect().center() + QPointF(0, 40));
            drag(move, grab, grab + QPoint(30, 20));
            const CorkBoard after = page.board();
            int moved = 0;
            for (int i = 0; i < after.items.size(); ++i) {
                for (const auto& old : before.items) {
                    moved += old.id == after.items.at(i).id && old.rect != after.items.at(i).rect;
                }
            }
            QCOMPARE(moved, 101);
            page.undo();
            for (const auto& item : page.board().items) {
                for (const auto& old : before.items) {
                    QVERIFY(old.id != item.id || old.rect == item.rect);
                }
            }
            // Un clic en lo vacío suelta todo.
            QTest::qWait(QApplication::doubleClickInterval() + 50);
            send(QEvent::MouseButtonPress, from, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, from, Qt::LeftButton);
            QVERIFY(page.selectedNotes().isEmpty());
            for (auto times : { &area, &move }) {
                std::sort(times->begin(), times->end());
                qInfo() << zoom << (times == &area ? "área" : "mover") << "mediana" << times->at(times->size() / 2) << "µs, p95"
                        << times->at(times->size() * 95 / 100) << "µs, peor" << times->last() << "µs";
                QVERIFY(times->at(times->size() * 95 / 100) < 16700);
            }
        }
    }

    void optionDragLeavesACopyWhereItIsDropped()
    {
        // El autor, 22-dic: ⌥ y arrastrar duplica en el lugar donde se suelta.
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto a = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(-400, -150), false);
        auto b = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Grid, QPointF(-150, -150), false);
        a->setText("Una idea");
        QVERIFY(page.addThread(a, b, QColor("#c0392b")));
        page.commit();
        const CorkBoard before = page.board();
        auto viewport = page.view()->viewport();
        const QPoint from = page.view()->mapFromScene(a->sceneBoundingRect().center() + QPointF(0, 30));
        const auto drag = [&](const QPoint& _by) {
            QTest::qWait(QApplication::doubleClickInterval() + 50);
            QTest::mousePress(viewport, Qt::LeftButton, Qt::AltModifier, from);
            for (const QPoint& at : { from + _by / 2, from + _by }) {
                QMouseEvent move(QEvent::MouseMove, QPointF(at), viewport->mapToGlobal(QPointF(at)), Qt::NoButton,
                                 Qt::LeftButton, Qt::AltModifier);
                QCoreApplication::sendEvent(viewport, &move);
            }
            QTest::mouseRelease(viewport, Qt::LeftButton, Qt::AltModifier, from + _by);
        };
        // Un clic con ⌥, sin arrastrar, no duplica.
        b->setSelected(false);
        a->setSelected(false);
        drag(QPoint(0, 0));
        QCOMPARE(page.board(), before);
        // Uno solo: el original no se mueve, la copia cae donde se suelta, sin su hilo.
        drag(QPoint(60, 250));
        CorkBoard now = page.board();
        QCOMPARE(now.items.size(), 3);
        QCOMPARE(now.threads.size(), 1);
        QCOMPARE(now.items.at(0), before.items.at(0));
        CorkBoard::Item expected = before.items.at(0);
        expected.id = now.items.last().id;
        QVERIFY(expected.id != before.items.at(0).id);
        expected.rect.translate(60, 250);
        QCOMPARE(now.items.last(), expected);
        // Un solo ⌘Z la quita y otro la regresa.
        page.undo();
        QCOMPARE(page.board(), before);
        page.redo();
        QCOMPARE(page.board(), now);
        page.undo();
        // Varios elegidos: se copian juntos, con el hilo que los une.
        a = page.note(before.items.at(0).id);
        b = page.note(before.items.at(1).id);
        a->setSelected(true);
        b->setSelected(true);
        drag(QPoint(80, 250));
        now = page.board();
        QCOMPARE(now.items.size(), 4);
        QCOMPARE(now.threads.size(), 2);
        QVERIFY(page.saveNow());
        CorkPage again;
        QVERIFY(again.setProject(p));
        QCOMPARE(again.board().toJson(), now.toJson());
    }

    void pinIsChosenApartAndHoldingItPullsAThread()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1200, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto a = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(-400, -100), false);
        auto b = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(100, -100), false);
        auto viewport = page.view()->viewport();
        const auto visibleTips = [&page] {
            QStringList tips;
            for (auto button : page.findChildren<QToolButton*>()) {
                if (button->isVisibleTo(&page)) {
                    tips << button->toolTip();
                }
            }
            return tips;
        };
        const QPoint pin = page.view()->mapFromScene(a->pinScene());
        // Un clic en la chincheta: elegida ella, y la barra da sus opciones.
        QTest::mouseClick(viewport, Qt::LeftButton, {}, pin);
        QTest::qWait(30);
        QCOMPARE(page.pinFocus(), a);
        QVERIFY(visibleTips().contains("Tachuela"));
        QVERIFY(visibleTips().contains("Color de la chincheta"));
        const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        const auto shoot = [&](const QString& _name) {
            if (!folder.isEmpty()) {
                QTest::qWait(300);
                page.grab(QRect(150, 0, 900, 320)).save(folder + "/" + _name + ".png");
            }
        };
        shoot("barra-chincheta");
        QVERIFY(!visibleTips().contains("Color de la ficha"));
        // Un clic en el papel: la ficha.
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        QTest::mouseClick(viewport, Qt::LeftButton, {}, page.view()->mapFromScene(a->sceneBoundingRect().center()));
        QTest::qWait(30);
        QCOMPARE(page.pinFocus(), nullptr);
        QVERIFY(visibleTips().contains("Color de la ficha"));
        QVERIFY(!visibleTips().contains("Tachuela"));
        shoot("barra-ficha");
        if (!folder.isEmpty()) {
            for (auto button : page.findChildren<QToolButton*>("desplegableColor")) {
                if (button->isVisibleTo(&page)) {
                    QTimer::singleShot(400, [folder, button] {
                        button->menu()->grab().save(folder + "/desplegable.png");
                        button->menu()->close();
                    });
                    button->showMenu();
                }
            }
        }
        // Mantener presionada la chincheta, sin moverse: sale un hilo; se suelta en B.
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        QTest::mousePress(viewport, Qt::LeftButton, {}, pin);
        QTest::qWait(450);
        QVERIFY(page.threading());
        const QPoint end = page.view()->mapFromScene(b->sceneBoundingRect().center());
        QTest::mouseMove(viewport, end);
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, end);
        QCOMPARE(page.board().threads.size(), 1);
    }

    void draggingAThreadMovesItsNearEnd()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1200, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto a = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(-450, -150), false);
        auto b = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(50, -150), false);
        auto c = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(50, 150), false);
        QVERIFY(page.addThread(a, b, QColor("#262626")));
        const QString aId = a->id(), bId = b->id(), cId = c->id();
        // ⌘Z rehace el tablero: después se buscan los papeles otra vez por su id.
        const auto noteById = [&page](const QString& _id) -> CorkNote* {
            for (auto item : page.view()->scene()->items()) {
                if (item->type() == CorkNote::Type && static_cast<CorkNote*>(item)->id() == _id) {
                    return static_cast<CorkNote*>(item);
                }
            }
            return nullptr;
        };
        auto viewport = page.view()->viewport();
        // Tomar el hilo más cerca de B (en el hueco entre fichas: detrás de ellas no se alcanza) y llevarlo a C: queda A–C, con su color.
        // Un punto sobre el hilo, que cuelga (la misma curva que CorkThread::updateGeometry).
        const auto onThread = [](const QPointF& _a, const QPointF& _b, qreal _t) {
            const qreal sag = qMin<qreal>(60, QLineF(_a, _b).length() * 0.07);
            const QPointF c = (_a + _b) / 2 + QPointF(0, sag * 2);
            return (1 - _t) * (1 - _t) * _a + 2 * _t * (1 - _t) * c + _t * _t * _b;
        };
        const QPoint grab = page.view()->mapFromScene(onThread(a->pinScene(), b->pinScene(), 0.6));
        QTest::mousePress(viewport, Qt::LeftButton, {}, grab);
        QTest::mouseMove(viewport, grab + QPoint(10, 10));
        QVERIFY(page.threading());
        const QPoint end = page.view()->mapFromScene(c->sceneBoundingRect().center());
        QTest::mouseMove(viewport, end);
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, end);
        QTest::qWait(20);
        QCOMPARE(page.board().threads.size(), 1);
        const auto thread = page.board().threads.first();
        QCOMPARE(QSet<QString>({ thread.from, thread.to }), QSet<QString>({ aId, cId }));
        QCOMPARE(thread.color, QColor("#262626"));
        page.undo();
        QCOMPARE(page.board().threads.size(), 1);
        QCOMPARE(QSet<QString>({ page.board().threads.first().from, page.board().threads.first().to }),
                 QSet<QString>({ aId, bId }));
        // Soltarlo en el corcho vacío lo quita (el autor, 20-dic); ⌘Z lo regresa.
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        auto b2 = noteById(bId);
        auto a2 = noteById(aId);
        QVERIFY(a2 && b2);
        const QPoint grab2 = page.view()->mapFromScene(onThread(a2->pinScene(), b2->pinScene(), 0.6));
        QTest::mousePress(viewport, Qt::LeftButton, {}, grab2);
        QTest::mouseMove(viewport, grab2 + QPoint(0, 200));
        QTest::mouseRelease(viewport, Qt::LeftButton, {}, grab2 + QPoint(0, 200));
        QTest::qWait(20);
        QCOMPARE(page.board().threads.size(), 0);
        QVERIFY(QFile(QDir(p.path()).filePath("_papelera/corcho.jsonl")).exists());
        page.undo();
        QCOMPARE(page.board().threads.size(), 1);
        QCOMPARE(QSet<QString>({ page.board().threads.first().from, page.board().threads.first().to }),
                 QSet<QString>({ aId, bId }));
    }

    void toolbarShrinksBackWhenTheSelectionNeedsLess()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1400, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto a = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Blank, QPointF(-400, -100), false);
        auto b = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(100, -100), false);
        QVERIFY(page.addThread(a, b));
        auto toolbar = page.findChild<QFrame*>("widgetFlotante");
        QVERIFY(toolbar);
        const auto widthFor = [&](QGraphicsItem* _item) {
            page.view()->scene()->clearSelection();
            _item->setSelected(true);
            QTest::qWait(300); // que termine de deslizarse
            return toolbar->width();
        };
        CorkThread* thread = nullptr;
        for (auto item : page.view()->scene()->items()) {
            if (item->type() == CorkThread::Type) {
                thread = static_cast<CorkThread*>(item);
            }
        }
        const int threadFirst = widthFor(thread);
        const int card = widthFor(a);
        const int threadAfter = widthFor(thread);
        QVERIFY2(card > threadFirst, qPrintable(QString("%1 %2").arg(card).arg(threadFirst)));
        QCOMPARE(threadAfter, threadFirst); // no se queda con el ancho de la ficha
        QCOMPARE(toolbar->width(), toolbar->sizeHint().width());
    }

    void cursorTellsWhatWillHappen()
    {
        // El autor, 22-dic: «el cursor en algunas cosas se le olvida cambiar de icono según lo que estés moviendo».
        QTemporaryDir dir;
        auto p = ProjectFolder::create(dir.filePath("p"), "Cursores");
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto note = page.addNote(CorkBoard::Kind::PostIt);
        page.finishEditing();
        note->setSelected(false);
        QTest::qWait(400);
        auto surface = page.view()->viewport();
        const auto at = [&](const QPointF& _local) { return page.view()->mapFromScene(note->mapToScene(_local)); };
        const auto over = [&](const QPoint& _at, Qt::KeyboardModifiers _keys = {}) {
            QMouseEvent move(QEvent::MouseMove, QPointF(_at), surface->mapToGlobal(QPointF(_at)), Qt::NoButton, Qt::NoButton, _keys);
            QCoreApplication::sendEvent(surface, &move);
            return surface->cursor().shape();
        };
        const QRectF paper = note->paper();
        QCOMPARE(over(at(paper.center())), Qt::OpenHandCursor);
        QCOMPARE(over(at(paper.center()), Qt::AltModifier), Qt::DragCopyCursor);
        QCOMPARE(over(at(note->pinLocal())), Qt::CrossCursor);
        note->setSelected(true); // la esquina cambia el tamaño de lo elegido
        QCOMPARE(over(at(paper.bottomRight() - QPointF(3, 3))), Qt::SizeFDiagCursor);
        note->setSelected(false);
        QCOMPARE(over(at(paper.topLeft()) - QPoint(60, 60)), Qt::ArrowCursor);
        // Al moverlo, la mano se cierra; al soltarlo, se abre.
        QTest::mousePress(surface, Qt::LeftButton, {}, at(paper.center()));
        const QPoint to = at(paper.center()) + QPoint(40, 30);
        QMouseEvent drag(QEvent::MouseMove, QPointF(to), surface->mapToGlobal(QPointF(to)), Qt::LeftButton, Qt::LeftButton, {});
        QCoreApplication::sendEvent(surface, &drag);
        QCOMPARE(surface->cursor().shape(), Qt::ClosedHandCursor);
        QTest::mouseRelease(surface, Qt::LeftButton, {}, to);
        QCOMPARE(over(at(paper.center())), Qt::OpenHandCursor);
        // Escribiendo, el de texto; al terminar, otra vez la mano.
        note->startEditing();
        QCOMPARE(over(at(paper.center())), Qt::IBeamCursor);
        page.finishEditing();
        QCOMPARE(over(at(paper.center())), Qt::OpenHandCursor);
    }

    void textNeverSitsUnderThePin()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        for (const auto kind : { CorkBoard::Kind::PostIt, CorkBoard::Kind::Card }) {
            for (const auto ruling : { CorkBoard::Ruling::Blank, CorkBoard::Ruling::Grid, CorkBoard::Ruling::Lines }) {
                auto note = page.addNote(kind, {}, ruling, QPointF(0, 0), false);
                note->setText("MMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMMM");
                auto text = note->text();
                const QTextLine line = text->document()->firstBlock().layout()->lineAt(0);
                const qreal baseline = text->pos().y()
                    + text->document()->documentLayout()->blockBoundingRect(text->document()->firstBlock()).top()
                    + line.y() + line.ascent();
                const qreal capTop = baseline - QFontMetricsF(text->font()).capHeight();
                const qreal pinBottom = note->pinLocal().y() + 7.5 * 1.2;
                QVERIFY2(capTop > pinBottom + 2, qPrintable(QString("%1 %2").arg(capTop).arg(pinBottom)));
            }
        }
    }

    void theEditorOpensAndSavesTheCork()
    {
        auto p = project();
        p.writeDocument("texto.md", "INT. CASA - NOCHE\n\nROLÁN dibuja.\n");
        PageEditor editor;
        editor.resize(1400, 860);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        QVERIFY(editor.open(p));
        // «Corcho» está en el panel, en todo proyecto.
        auto tree = editor.findChild<QTreeWidget*>();
        QVERIFY(tree);
        QTreeWidgetItem* cork = nullptr;
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            if ((*it)->text(0) == "Corcho") {
                cork = *it;
            }
        }
        QVERIFY(cork);
        editor.showCork();
        auto page = editor.findChild<CorkPage*>();
        QVERIFY(page && page->isVisible());
        page->addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false)
            ->setText("Una idea");
        page->commit();
        // ⌘Z del menú llega al corcho cuando es lo que se ve.
        editor.undo(); // el texto
        QCOMPARE(page->board().items.size(), 1);
        QCOMPARE(page->board().items.first().text, QString());
        editor.undo(); // el post-it
        QCOMPARE(page->board().items.size(), 0);
        editor.redo();
        editor.redo();
        QCOMPARE(page->board().items.size(), 1);
        QCOMPARE(page->board().items.first().text, QString("Una idea"));
        QVERIFY(editor.saveAll());
        QVERIFY(disk(p).contains("Una idea"));
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        if (!captures.isEmpty()) {
            QTest::qWait(200);
            editor.grab().save(QDir(captures).filePath("editor-con-corcho.png"));
        }
        // Volver al guion y cerrar el proyecto no pierde nada.
        editor.openDocument("texto.md");
        QVERIFY(!page->isVisible());
        editor.closeProject();
        CorkPage again;
        QVERIFY(again.setProject(p));
        QCOMPARE(again.board().items.size(), 1);
    }

    void newFieldsSurviveTheRoundTrip()
    {
        CorkBoard board;
        CorkBoard::Item note{ "n", CorkBoard::Kind::PostIt, QRectF(0, 0, 200, 200), {}, CorkBoard::Ruling::Blank,
                              "Una idea con énfasis", {} };
        note.spans = { { 4, 4, int(Manuscript::Bold) }, { 9, 3, int(Manuscript::Italic | Manuscript::Underline) } };
        note.font = "Georgia";
        note.fontSize = 22;
        note.align = CorkBoard::HAlign::Center;
        note.valign = CorkBoard::VAlign::Bottom;
        CorkBoard::Item photo{ "f", CorkBoard::Kind::Photo, QRectF(300, 0, 333, 240), {}, CorkBoard::Ruling::Blank,
                               {}, "corcho/x.jpg" };
        photo.crop = QRectF(0.1, 0.2, 0.5, 0.5);
        CorkBoard::Item sheet{ "h", CorkBoard::Kind::Page, QRectF(-700, 0, 567, 733), {}, CorkBoard::Ruling::Blank,
                               {}, "texto.md" };
        sheet.page = 3;
        board.items = { note, photo, sheet };
        CorkBoard back;
        QVERIFY(CorkBoard::fromJson(board.toJson(), &back));
        QCOMPARE(back, board);
        QVERIFY(board.toJson().contains("\"hoja\""));
        QVERIFY(board.toJson().contains("\"pagina\": 4")); // en el archivo, contando desde 1
    }

    void everythingHasItsRealSize()
    {
        // La base es el post-it de 3 × 3 pulgadas: 200 unidades. Todo lo demás, a esa escala.
        QCOMPARE(CorkBoard::inches(3), 200.0);
        QCOMPARE(CorkBoard::defaultSize(CorkBoard::Kind::PostIt), QSizeF(200, 200));
        QCOMPARE(CorkBoard::defaultSize(CorkBoard::Kind::Card), QSizeF(CorkBoard::inches(5), CorkBoard::inches(3)));
        QCOMPARE(CorkBoard::defaultSize(CorkBoard::Kind::Page), QSizeF(CorkBoard::inches(8.5), CorkBoard::inches(11)));
        // Una chincheta de 9 mm de cabeza.
        QVERIFY(std::abs(2 * pinRadius(CorkBoard::PinStyle::Ball) - 9 * CorkBoard::kUnitsPerInch / 25.4) < 0.01);
        // Una foto entra del tamaño de una ficha: el lado largo, 5 pulgadas.
        const auto p = project();
        CorkPage page;
        QVERIFY(page.setProject(p));
        page.addPhotos({ photo() }, QPointF(0, 0));
        const QSizeF size = page.board().items.first().rect.size();
        QVERIFY(std::abs(size.width() - CorkBoard::inches(5)) < 0.5);
        QVERIFY(size.height() < size.width());
    }

    void writingStopsWhenThePaperIsFull()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(page.setProject(p));
        auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0));
        QVERIFY(page.editingText());
        for (int i = 0; i < 60; ++i) {
            QTest::keyClicks(page.view()->viewport(), "palabra ");
        }
        QVERIFY(note->textFits());
        const int written = note->current().text.size();
        QVERIFY(written > 40);
        QVERIFY(written < 480); // no entró todo
        // Pegar tampoco se sale: entra lo que cabe.
        QApplication::clipboard()->setText(QString("mucho texto ").repeated(200));
        page.paste();
        QVERIFY(note->textFits());
        // Una letra más grande que ya no cabe se rechaza.
        QVERIFY(!note->setTypography(QString(), 64));
        QVERIFY(note->textFits());
        // Ni se achica el papel por debajo de su texto.
        QVERIFY(!note->setSize(QSizeF(100, 100)));
        QVERIFY(note->textFits());
    }

    void theLimitHasNoHoles()
    {
        // El autor, 22-dic: en post-its y fotos solo se escribe lo que permite la superficie. Los huecos que
        // quedaban: Tab, la negrita (más ancha), el pie de una foto que se achicó y el texto que llega de fuera.
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(page.setProject(p));
        auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0));
        for (int i = 0; i < 200; ++i) {
            QTest::keyClicks(page.view()->viewport(), "mmm ");
        }
        for (int i = 0; i < 40; ++i) {
            QTest::keyClick(page.view()->viewport(), Qt::Key_Tab);
        }
        QVERIFY(note->textFits());
        page.selectAll();
        page.toggleEmphasis(Manuscript::Bold);
        QVERIFY(note->textFits());
        note->stopEditing();
        page.toggleEmphasis(Manuscript::Bold);
        QVERIFY(note->textFits());

        page.addPhotos({ photo() }, QPointF(600, 0));
        auto picture = static_cast<CorkNote*>(page.view()->scene()->selectedItems().first());
        picture->setCaption(true);
        QCOMPARE(picture->current().font, QString("Bradley Hand")); // la letra del plumón que eligió el autor
        picture->startEditing();
        for (int i = 0; i < 60; ++i) {
            QTest::keyClicks(page.view()->viewport(), "verano ");
        }
        QVERIFY(picture->textFits());
        const QString written = picture->current().text;
        QVERIFY(!written.isEmpty() && written.size() < 300);
        picture->stopEditing();
        picture->setCaption(false);
        QVERIFY(picture->setSize(picture->size() * 0.6));
        picture->setCaption(true);
        QVERIFY(picture->textFits());
        QCOMPARE(picture->current().text, written); // achicada la letra, no el texto

        // Lo que llega de fuera y no cabe en un post-it va en fichas, sin perder una palabra.
        const int before = notes(page).size();
        QStringList words;
        for (int i = 0; i < 400; ++i) {
            words.append(QString("palabra%1").arg(i));
        }
        page.addText(words.join(' '), QPointF(0, 900));
        QStringList read;
        QList<CorkNote*> cards;
        for (auto item : notes(page)) {
            auto one = static_cast<CorkNote*>(item);
            if (one->kind() == CorkBoard::Kind::Card) {
                cards.append(one);
            }
        }
        std::sort(cards.begin(), cards.end(), [](CorkNote* _a, CorkNote* _b) { return _a->deckOrder() < _b->deckOrder(); });
        QVERIFY(cards.size() > 3);
        for (auto card : cards) {
            QVERIFY(card->textFits());
            read += card->current().text.split(' ', Qt::SkipEmptyParts);
        }
        QCOMPARE(read, words);
        page.undo(); // un solo paso
        QCOMPARE(notes(page).size(), before);
    }

    void aFullCardContinuesOnTheNext()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(300, 100), 1.0);
        auto first = page.addNote(CorkBoard::Kind::Card, QColor("#DCEBFA"), CorkBoard::Ruling::Lines, QPointF(0, 0));
        QString typed;
        for (int i = 0; page.board().items.size() < 3 && i < 200; ++i) {
            const QString word = QString("idea%1 ").arg(i);
            typed += word;
            QTest::keyClicks(page.view()->viewport(), word);
        }
        const auto cards = page.deckOf(first);
        QCOMPARE(cards.size(), 3);
        QString read;
        for (int i = 0; i < 3; ++i) {
            QVERIFY(cards.at(i)->textFits());
            QCOMPARE(cards.at(i)->deckOrder(), i + 1);
            QCOMPARE(cards.at(i)->deckTotal(), 3);
            QCOMPARE(cards.at(i)->item().color, first->item().color);
            read += (i ? " " : "") + cards.at(i)->current().text;
            if (i > 0) {
                QVERIFY(cards.at(i)->x() > cards.at(i - 1)->x() + cards.at(i - 1)->size().width()); // a la derecha
                QCOMPARE(cards.at(i)->y(), cards.at(0)->y());
            }
        }
        QCOMPARE(read.simplified(), typed.simplified());
        QVERIFY(cards.last()->editing()); // se sigue escribiendo en la nueva
        // Escribir en medio de la primera empuja a la segunda; no nace otra ni se pierde nada.
        cards.last()->stopEditing();
        first->setSelected(true);
        first->startEditing();
        auto cursor = first->text()->textCursor();
        cursor.setPosition(0);
        first->text()->setTextCursor(cursor);
        QTest::keyClicks(page.view()->viewport(), "nuevo ");
        QVERIFY(first->editing());
        QCOMPARE(first->text()->textCursor().position(), 6);
        QCOMPARE(page.deckOf(first).size(), 3);
        read.clear();
        for (auto card : page.deckOf(first)) {
            QVERIFY(card->textFits());
            read += card->current().text + " ";
        }
        QCOMPARE(read.simplified(), "nuevo " + typed.simplified());
        // Se guarda y se vuelve a abrir igual.
        first->stopEditing();
        page.commit();
        const CorkBoard now = page.board();
        QVERIFY(page.saveNow());
        CorkPage again;
        QVERIFY(again.setProject(p));
        QCOMPARE(again.board().toJson(), now.toJson());
        // El color es de todas; el rayado, de cada una.
        cards.first()->setSelected(true);
        while (page.board().items.size() > 1) {
            const auto left = page.board();
            page.undo();
            QVERIFY(!(page.board() == left)); // ⌘Z siempre avanza
        }
        for (int i = 0; i < 400; ++i) {
            page.redo();
        }
        QVERIFY(page.board() == now);
    }

    void cardsComeCloseAndScroll()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(500, 100), 0.6);
        QList<CorkNote*> cards;
        const QStringList texts = { "Llega a la casa", "Encuentra la carta", "Se va sin decir nada" };
        for (int i = 0; i < 3; ++i) {
            auto card = page.addNote(CorkBoard::Kind::Card, i ? QColor("#FFFFFF") : QColor("#FBE3E4"),
                                     CorkBoard::Ruling(i), QPointF(i * 380, i * 15), false);
            card->setText(texts.at(i));
            cards.append(card);
        }
        page.commit();
        page.makeDeck({ cards.at(2), cards.at(0), cards.at(1) });
        page.commit();
        for (int i = 0; i < 3; ++i) {
            QCOMPARE(cards.at(i)->deckOrder(), i + 1); // como se leen en el corcho
            QCOMPARE(cards.at(i)->item().color, QColor("#FBE3E4")); // comparten color
            QCOMPARE(int(cards.at(i)->item().ruling), i); // no el diseño
        }
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        const auto capture = [&](const QString& _name) {
            if (!captures.isEmpty()) {
                page.grab().save(QDir(captures).filePath(_name));
            }
        };
        page.view()->scene()->clearSelection();
        QTest::qWait(300);
        capture("conjunto-corcho.png");
        const QPoint second = page.view()->mapFromScene(cards.at(1)->sceneBoundingRect().center());
        QTest::mouseDClick(page.view()->viewport(), Qt::LeftButton, {}, second);
        QVERIFY(page.deckOpen());
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        auto deck = page.deck();
        QCOMPARE(deck->current(), cards.at(1)->id());
        const QRectF close = deck->cardRect(cards.at(1)->id());
        QVERIFY(close.width() > cards.at(1)->size().width() * 0.6 * 2); // se acercó de verdad
        QVERIFY(std::abs(close.center().x() - page.width() / 2.0) < 3);
        QVERIFY(std::abs(close.center().y() - page.height() / 2.0) < 3);
        // Se escribe en la ampliada y llega a la del corcho.
        page.selectAll();
        QTest::keyClicks(deck->viewport(), "Quema la carta");
        QCOMPARE(cards.at(1)->current().text, QString("Quema la carta"));
        capture("conjunto-abierto.png");
        // Tab y el desplazamiento llevan a las demás; la barra sigue a la que se ve.
        QTest::keyClick(deck, Qt::Key_Tab);
        QTRY_COMPARE(deck->current(), cards.at(2)->id());
        QTRY_VERIFY(std::abs(deck->cardRect(cards.at(2)->id()).center().y() - page.height() / 2.0) < 3);
        QVERIFY(cards.at(2)->isSelected());
        deck->editingNote()->stopEditing();
        // Desplazarse manda aunque la ficha todavía se esté deslizando.
        for (int i = 0; i < 12; ++i) {
            QWheelEvent wheel(QPointF(deck->viewport()->rect().center()), deck->viewport()->mapToGlobal(QPointF(deck->viewport()->rect().center())),
                              QPoint(0, 400), QPoint(0, 400 * 8), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(deck->viewport(), &wheel);
        }
        QTRY_COMPARE(deck->current(), cards.at(0)->id());
        QTRY_VERIFY(cards.at(0)->isSelected());
        // Desbordarla ampliada crea la siguiente ahí mismo y se sigue escribiendo.
        deck->write(cards.at(2)->id());
        for (int i = 0; page.deckOf(cards.at(0)).size() == 3 && i < 100; ++i) {
            QTest::keyClicks(deck->viewport(), QString("algo%1 ").arg(i));
        }
        QCOMPARE(page.deckOf(cards.at(0)).size(), 4);
        QCOMPARE(deck->ids().size(), 4);
        QCOMPARE(deck->current(), deck->ids().last());
        QVERIFY(deck->editingNote());
        QTest::qWait(400);
        capture("conjunto-desbordado.png");
        // ⌘Z: primero lo escrito, luego la ficha que nació; ⇧⌘Z la regresa.
        for (int i = 0; page.deckOf(cards.at(0)).size() == 4 && i < 50; ++i) {
            page.undo();
        }
        QCOMPARE(deck->ids().size(), 3);
        page.redo();
        QCOMPARE(deck->ids().size(), 4);
        // Esc regresa la ficha a su lugar; nada queda escondido.
        QTest::keyClick(deck, Qt::Key_Escape);
        QTRY_VERIFY(!page.deckOpen());
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        for (auto item : notes(page)) {
            QCOMPARE(item->opacity(), 1.0);
        }
        QVERIFY(page.saveNow());
        // Al quedar una sola, deja de ser conjunto.
        const auto left = page.deckOf(static_cast<CorkNote*>(page.view()->scene()->selectedItems().first()));
        page.view()->scene()->clearSelection();
        for (int i = 1; i < left.size(); ++i) {
            left.at(i)->setSelected(true);
        }
        QTest::keyClick(page.view(), Qt::Key_Delete);
        QCOMPARE(left.first()->deckTotal(), 0);
        QVERIFY(left.first()->deck().isEmpty());
    }

    void emphasisReachesTheCork()
    {
        const auto p = project();
        PageEditor editor;
        editor.resize(1300, 850);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        QVERIFY(editor.open(p));
        editor.showCork();
        auto cork = editor.findChild<CorkPage*>();
        QVERIFY(cork && cork->isVisible());
        auto note = cork->addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0));
        QTest::keyClicks(cork->view()->viewport(), "hola mundo");
        auto cursor = note->text()->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(4, QTextCursor::KeepAnchor);
        note->text()->setTextCursor(cursor);
        // ⌘B pasa por el editor (el menú Formato) y llega al post-it.
        editor.toggleEmphasis(Manuscript::Bold);
        auto item = note->current();
        QCOMPARE(item.spans.size(), 1);
        QCOMPARE(item.spans.first().start, 0);
        QCOMPARE(item.spans.first().length, 4);
        QCOMPARE(item.spans.first().style, int(Manuscript::Bold));
        // Con el papel elegido (sin escribir), cambia todo su texto.
        note->stopEditing();
        note->setSelected(true);
        editor.toggleEmphasis(Manuscript::Italic);
        item = note->current();
        bool allItalic = false;
        for (const auto& span : item.spans) {
            allItalic = allItalic || ((span.style & Manuscript::Italic) && span.length >= 4);
        }
        QVERIFY(allItalic);
        QVERIFY(editor.saveAll());
    }

    void documentSheetsComeFromTheProject()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", "INT. CASA - NOCHE\n\nRolán abre la puerta.\n\nROLÁN\nYa llegué.\n"));
        CorkPage page;
        page.resize(1300, 850);
        page.show();
        QVERIFY(page.setProject(p));
        const QString file = p.documents().first().file;
        auto sheet = page.addPage(file, 0, QPointF(0, 0));
        QVERIFY(sheet);
        QCOMPARE(sheet->kind(), CorkBoard::Kind::Page);
        QCOMPARE(page.board().items.first().file, file);
        // La hoja se pinta con la tinta del documento.
        QVERIFY(page.documents()->pageCount(file) >= 1);
        const QImage ink = page.documents()->render(file, 0, 400);
        QVERIFY(!ink.isNull());
        int inked = 0;
        for (int y = 0; y < ink.height(); y += 2) {
            for (int x = 0; x < ink.width(); x += 2) {
                inked += qAlpha(ink.pixel(x, y)) > 100;
            }
        }
        QVERIFY(inked > 50);
        // Un documento que no es del proyecto no se clava.
        QVERIFY(!page.addPage("no existe.md", 0));
        // El panel de la derecha se abre y se cierra.
        page.setDrawerOpen(true);
        QVERIFY(page.drawerOpen());
        QTRY_VERIFY(page.drawer()->isVisible());
        page.setDrawerOpen(false);
        QVERIFY(!page.drawerOpen());
        // Editar la hoja abre el documento encima del corcho; cerrarlo guarda.
        page.editDocument(sheet);
        QVERIFY(page.documentView());
        page.documentView()->writer()->textCursor();
        QVERIFY(page.closeDocument());
        QVERIFY(!page.documentView());
        QVERIFY(page.saveNow());
    }

    /** Un guion largo: _scenes escenas con acción y diálogo (unas tres por página). */
    static QString longScreenplay(int _scenes, const QString& _tag = {})
    {
        QString text;
        for (int i = 1; i <= _scenes; ++i) {
            text += QString("INT. CASA %1 - NOCHE\n\nRolán cruza el pasillo número %1%2 y mira la puerta cerrada.\n\n"
                            "ROLÁN\nYa llegué, otra vez, a la escena %1.\n\n")
                        .arg(i)
                        .arg(_tag);
        }
        return text;
    }

    void drawerThumbnailsDoNotBlinkWhenTheDocumentIsSaved()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(80)));
        QSettings().remove("corcho/cajon-abierto");
        CorkPage page;
        page.resize(1300, 850);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.setCurrentDocument("texto.md");
        page.setDrawerOpen(true);
        const auto thumbs = [&] { return page.drawer()->findChildren<QLabel*>("paginaCajon"); };
        QTRY_VERIFY(thumbs().size() > 10);
        const auto allDrawn = [&] {
            const auto list = thumbs();
            return std::all_of(list.cbegin(), list.cend(), [](QLabel* _t) { return !_t->pixmap().isNull(); });
        };
        QTRY_VERIFY(allDrawn());
        auto scroll = page.drawer()->findChild<QScrollArea*>();
        QVERIFY(scroll);
        scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum() / 2);
        const int at = scroll->verticalScrollBar()->value();
        QVERIFY(at > 0);
        // Se guarda el documento (desde la hoja del corcho o el editor): justo después, ninguna
        // miniatura está vacía y la lista sigue donde estaba.
        const int before = thumbs().size();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(80, " OTRO")));
        page.documentChanged("texto.md");
        const auto after = thumbs();
        for (int i = 0; i < qMin(before, int(after.size())); ++i) {
            // Las páginas que ya estaban (las nuevas, si el texto creció, se dibujan enseguida).
            QVERIFY2(!after.at(i)->pixmap().isNull(), qPrintable(QString("la miniatura %1 quedó vacía al guardar").arg(i + 1)));
        }
        QCOMPARE(scroll->verticalScrollBar()->value(), at);
        QTest::qWait(400);
        QCOMPARE(scroll->verticalScrollBar()->value(), at);
        page.setDrawerOpen(false);
        QSettings().remove("corcho/cajon-abierto");
    }

    /** El lápiz abre bajo la foto un espacio para escribir, como en una polaroid, y lo quita (el autor, 21-dic). */
    void aPhotoOpensASpaceToWrite()
    {
        const auto p = project();
        QImage picture(800, 600, QImage::Format_RGB32);
        picture.fill(QColor("#567"));
        const QString source = QDir(p.path()).filePath("fuera.jpg");
        QVERIFY(picture.save(source));
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.addPhotos({ source }, QPointF(0, 0));
        auto item = [&] { return page.board().items.last(); };
        const QSizeF plain = item().rect.size();
        const auto pencil = [&]() -> QToolButton* {
            QToolButton* found = nullptr;
            for (auto b : page.findChildren<QToolButton*>("lapizFoto")) {
                found = b->isVisible() ? b : found;
            }
            return found;
        };
        QTRY_VERIFY(pencil());
        pencil()->click();
        QVERIFY(item().caption);
        QCOMPARE(item().rect.width(), plain.width()); // la foto no cambia: solo crece el papel, hacia abajo
        QVERIFY(item().rect.height() > plain.height() + 40);
        // Se escribe de inmediato.
        QTest::qWait(50);
        QTest::keyClicks(page.view()->viewport(), "Los tres en la azotea");
        QCOMPARE(item().text, QString("Los tres en la azotea"));
        { // Renglones juntos, con la mitad del aire de antes (el autor, 22-dic).
            auto note = page.note(item().id);
            QGraphicsTextItem* written = nullptr;
            for (auto child : note->childItems()) {
                written = child->type() == QGraphicsTextItem::Type ? static_cast<QGraphicsTextItem*>(child) : written;
            }
            QVERIFY(written);
            const QTextBlockFormat format = written->document()->begin().blockFormat();
            QFont font(note->fontFamily());
            font.setPixelSize(qMax(6, qRound(note->fontSize())));
            const QFontMetricsF metrics(font);
            const qreal letters = metrics.tightBoundingRect("dbÁpg").height();
            QCOMPARE(format.lineHeightType(), int(QTextBlockFormat::FixedHeight));
            QVERIFY(qAbs(format.lineHeight() - letters - (metrics.height() - letters) / 2) < 0.6);
            page.finishEditing();
            note->startEditing();
            QTest::keyClick(page.view()->viewport(), Qt::Key_End, Qt::ControlModifier);
            QTest::keyClicks(page.view()->viewport(), " a las ocho de la noche del domingo, antes de que lloviera");
            QTest::qWait(30);
        }
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        if (!captures.isEmpty()) {
            QTest::qWait(500);
            page.finishEditing();
            QTest::qWait(500);
            page.grab().save(QDir(captures).filePath("polaroid.png"));
        }
        QVERIFY(page.saveNow());
        CorkBoard saved;
        QFile file(QDir(p.path()).filePath(CorkBoard::kFile));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(CorkBoard::fromJson(file.readAll(), &saved));
        QVERIFY(saved.items.last().caption);
        QCOMPARE(saved.items.last().text, item().text);
        const QString all = item().text;
        QVERIFY(all.startsWith("Los tres en la azotea"));
        QCOMPARE(saved.items.last().font, item().font);
        QCOMPARE(qRound(saved.items.last().rect.height()), qRound(item().rect.height()));
        // El mismo lápiz lo quita; lo escrito espera por si se vuelve a poner.
        page.finishEditing();
        QTRY_VERIFY(pencil() && pencil()->isChecked());
        pencil()->click();
        QVERIFY(!item().caption);
        QCOMPARE(item().rect.size(), plain);
        QCOMPARE(item().text, all);
        page.undo();
        QVERIFY(item().caption);
        QCOMPARE(item().text, all);
        // Otro tamaño de verdad y el recorte cuentan con el espacio.
        QTRY_VERIFY(pencil());
        QTRY_VERIFY(pencil()->isChecked());
        pencil()->click();
        QTRY_VERIFY(pencil() && !pencil()->isChecked());
        pencil()->click();
        QCOMPARE(item().rect.width(), plain.width());
        QCOMPARE(item().text, all);
    }

    /** Quieto el corcho, nada se pinta: ni de lejos ni de cerca (una hoja se pedía sin parar). */
    void aStillCorkDoesNotRepaint()
    {
        struct Counter : QObject {
            int paints = 0;
            bool eventFilter(QObject*, QEvent* _event) override
            {
                paints += _event->type() == QEvent::Paint;
                return false;
            }
        } counter;
        auto p = project();
        QString error;
        QVERIFY(p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "PIRRO", &error));
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        QVERIFY(page.addPage("texto.md", 0, QPointF(0, 0)));
        QVERIFY(page.addCredential(p.memoryEntries(ProjectFolder::kCharactersFolder).value(0).file, QPointF(0, 0)));
        page.view()->scene()->clearSelection();
        for (const qreal zoom : { 0.13, 0.2, 0.6, 1.25 }) {
            page.view()->setZoomCentered(zoom);
            QTest::qWait(1200);
            counter.paints = 0;
            page.view()->viewport()->installEventFilter(&counter);
            QTest::qWait(400);
            page.view()->viewport()->removeEventFilter(&counter);
            QVERIFY2(counter.paints <= 3, qPrintable(QStringLiteral("a %1: %2 cuadros").arg(zoom).arg(counter.paints)));
        }
    }

    /** La credencial de un personaje en el corcho: se guarda, sigue a su ficha y se repinta si ella cambia. */
    void aCredentialFollowsItsFicha()
    {
        auto p = project();
        QString error;
        QVERIFY(p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "PIRRO", &error));
        const QString file = p.memoryEntries(ProjectFolder::kCharactersFolder).value(0).file;
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        QVERIFY(page.addCredential(file, QPointF(0, 0)));
        const auto item = page.board().items.last();
        // De verdad: 8,56 × 5,4 cm.
        QCOMPARE(qRound(item.rect.width() / CorkBoard::kUnitsPerInch * 254), 856);
        QCOMPARE(qRound(item.rect.height() / CorkBoard::kUnitsPerInch * 254), 540);
        QTest::qWait(600);
        if (const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !captures.isEmpty()) {
            QImage face(900, 1200, QImage::Format_RGB32);
            face.fill(QColor("#9FB4C4"));
            QPainter paint(&face);
            paint.setRenderHint(QPainter::Antialiasing);
            paint.setPen(Qt::NoPen);
            paint.setBrush(QColor("#3A2A26"));
            paint.drawEllipse(QPointF(450, 460), 250, 300);
            paint.setBrush(QColor("#7A3040"));
            paint.drawEllipse(QPointF(450, 1220), 400, 360);
            paint.setBrush(QColor("#D9A583"));
            paint.drawEllipse(QPointF(450, 500), 190, 240);
            paint.end();
            Credential::Data data;
            data.name = "Ana Lucía Rangel Montes";
            data.address = "Calle 5 de Mayo 122, col. Centro, Puebla";
            data.birth = "14/03/2008";
            data.birthPlace = "Puebla";
            data.gender = "femenino";
            data.age = "18";
            data.job = "Estudiante de preparatoria";
            data.role = "principal";
            data.project = "Los perdidos";
            data.photoPath = QDir(p.path()).filePath("cara.png");
            QVERIFY(face.save(data.photoPath));
            for (const int width : { 1600, 688, 256 }) {
                QElapsedTimer clock;
                clock.start();
                Credential::render(data, width);
                const qint64 first = clock.restart();
                const QImage card = Credential::render(data, width);
                qInfo("credencial de %d: la primera %lld ms, luego %lld ms", width, first, clock.elapsed());
                QVERIFY(card.save(QDir(captures).filePath(QStringLiteral("credencial-%1.png").arg(width))));
            }
        }
        const QImage before = page.view()->viewport()->grab().toImage();
        QVERIFY(p.writeDocument(file, p.readDocument(file) + "\n## Nombre real\nPirro Montaño de la Garza\n"));
        page.refreshCredentials();
        QTRY_VERIFY(page.view()->viewport()->grab().toImage() != before);
        QVERIFY(page.saveNow());
        QVERIFY(p.renameDocument(file, "PIETRO", &error));
        const QString moved = p.memoryEntries(ProjectFolder::kCharactersFolder).value(0).file;
        page.fileRenamed(file, moved);
        QCOMPARE(page.board().items.last().file, moved);
        CorkBoard saved;
        QFile disk(QDir(p.path()).filePath(CorkBoard::kFile));
        QVERIFY(disk.open(QIODevice::ReadOnly));
        QVERIFY(CorkBoard::fromJson(disk.readAll(), &saved));
        QCOMPARE(saved.items.last().kind, CorkBoard::Kind::Credential);
        QCOMPARE(saved.items.last().file, moved);
        page.undo(); // deshacer quita la credencial
        QVERIFY(page.board().items.isEmpty());
    }

    /**
     * Todo papel del corcho nace con lo último que se vio de él: ninguno sale en blanco al volver a abrir (el autor, 22-dic: «cada
     * que agregamos un nuevo elemento parece que iniciamos de cero»). **Un tipo nuevo se agrega aquí** y ya debe pasar.
     */
    void writingGoesOnAfterMovingThePaper()
    {
        // El autor, 23-dic: «intento escribir y no me deja», «poder mover el post-it y continuar escribiendo».
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(-100, -100), false);
        auto viewport = page.view()->viewport();
        const auto onPaper = [&](const QPointF& _local) { return page.view()->mapFromScene(note->mapToScene(_local)); };
        const auto drag = [&](const QPoint& _from, const QPoint& _by) {
            QTest::qWait(QApplication::doubleClickInterval() + 50);
            QTest::mousePress(viewport, Qt::LeftButton, {}, _from);
            for (const QPoint& at : { _from + _by / 2, _from + _by }) {
                QMouseEvent move(QEvent::MouseMove, QPointF(at), viewport->mapToGlobal(QPointF(at)), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(viewport, &move);
            }
            QTest::mouseRelease(viewport, Qt::LeftButton, {}, _from + _by);
        };
        const QPointF below(100, 170); // en el papel, debajo de los renglones
        QTest::mouseDClick(viewport, Qt::LeftButton, {}, onPaper(QPointF(100, 60)));
        QVERIFY(note->editing());
        QTest::keyClicks(viewport, "uno");
        // Un clic en el papel, fuera de los renglones: se sigue escribiendo.
        drag(onPaper(below), QPoint(0, 0));
        QVERIFY(note->editing());
        QTest::keyClicks(viewport, " dos");
        QCOMPARE(note->current().text, QString("uno dos"));
        // Se mueve mientras se escribe: tampoco termina.
        const QPointF before = note->pos();
        drag(onPaper(below), QPoint(80, 40));
        QCOMPARE(note->pos(), before + QPointF(80, 40));
        QVERIFY(note->editing());
        QTest::keyClicks(viewport, " tres");
        QCOMPARE(note->current().text, QString("uno dos tres"));
        // Terminado con Esc y movido: teclear sigue donde se quedó el cursor, sin doble clic.
        for (int i = 0; i < 5; ++i) {
            QTest::keyClick(viewport, Qt::Key_Left);
        }
        QTest::keyClick(viewport, Qt::Key_Escape);
        QVERIFY(!note->editing());
        drag(onPaper(below), QPoint(-30, 10));
        QVERIFY(!note->editing());
        QTest::keyClicks(viewport, "y");
        QVERIFY(note->editing());
        QCOMPARE(note->current().text, QString("uno dosy tres"));
        // Los atajos no son escritura, y con varios elegidos no se adivina en cuál.
        QTest::keyClick(viewport, Qt::Key_Escape);
        QTest::keyClick(viewport, Qt::Key_K, Qt::ControlModifier);
        QVERIFY(!note->editing());
        auto other = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(200, -100), false);
        note->setSelected(true);
        QTest::keyClicks(viewport, "x");
        QVERIFY(!note->editing() && !other->editing());
        // Un clic en el corcho vacío sí termina.
        QTest::mouseDClick(viewport, Qt::LeftButton, {}, onPaper(QPointF(60, 60)));
        QVERIFY(note->editing());
        QTest::mouseClick(viewport, Qt::LeftButton, {}, QPoint(30, 600));
        QVERIFY(!note->editing());
        // Una ficha elegida se acerca y recibe la letra.
        auto card = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(-400, 100), false);
        QTest::keyClicks(viewport, "h");
        QVERIFY(page.deckOpen());
        QCOMPARE(card->current().text, QString("h"));
    }

    void whatIsTypedOnACloseCardIsWhole()
    {
        // El autor, 23-dic: «no sale la línea parpadeante» y «la letra aparece a la mitad». Solo pasa a 2×: ahí se repite.
        if (qApp->devicePixelRatio() < 2) {
            QProcess again;
            auto environment = QProcessEnvironment::systemEnvironment();
            environment.insert("QT_SCALE_FACTOR", "2");
            again.setProcessEnvironment(environment);
            again.setProcessChannelMode(QProcess::MergedChannels);
            again.start(QCoreApplication::applicationFilePath(), { "whatIsTypedOnACloseCardIsWhole" });
            QVERIFY(again.waitForFinished(60000));
            QVERIFY2(again.exitCode() == 0, again.readAll().constData());
            return;
        }
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto card = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(-160, -100), false);
        page.openDeck(card, QPointF(60, 60));
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        auto deck = page.deck();
        const auto seen = [&] { return deck->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32); };
        for (const char* piece : { "H", "ola", " a", "l", " mundo" }) {
            seen();
            QTest::keyClicks(deck->viewport(), piece);
            const QImage live = seen(); // con lo que Qt repuso de su imagen
            auto text = deck->editingNote()->text();
            text->update(); // y rehecho entero
            const QImage whole = seen();
            int wrong = 0;
            for (int y = 0; y < whole.height(); ++y) {
                for (int x = 0; x < whole.width(); ++x) {
                    wrong += std::abs(qGray(live.pixel(x, y)) - qGray(whole.pixel(x, y))) > 40;
                }
            }
            QVERIFY2(wrong < 20, qPrintable(QString("tras «%1», %2 puntos distintos").arg(piece).arg(wrong)));
        }
    }

    void thePaperKeepsItsGrainAtAnyZoom()
    {
        // El autor, 23-dic: «las texturas de los post-its cambiaron, como que giró la textura del papel».
        cork::NoteLook look;
        look.item.id = "siempre-el-mismo";
        look.size = QSizeF(200, 200);
        for (auto kind : { CorkBoard::Kind::PostIt, CorkBoard::Kind::Card }) {
            look.item.kind = kind;
            // Solo el grano: lo que se aparta de su alrededor.
            const auto grain = [&](qreal _scale) {
                const QImage whole = look.drawn(_scale).scaled(226, 228, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                const QImage soft = whole.scaled(28, 28, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                        .scaled(226, 228, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                const QImage fine = whole.scaled(113, 114, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                        .scaled(226, 228, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                QVector<double> values;
                for (int y = 50; y < 180; ++y) {
                    for (int x = 30; x < 190; ++x) {
                        values.append(qGray(fine.pixel(x, y)) - qGray(soft.pixel(x, y)));
                    }
                }
                return values;
            };
            const auto alike = [](const QVector<double>& _a, const QVector<double>& _b) {
                double ab = 0, aa = 0, bb = 0;
                for (int i = 0; i < _a.size(); ++i) {
                    ab += _a.at(i) * _b.at(i);
                    aa += _a.at(i) * _a.at(i);
                    bb += _b.at(i) * _b.at(i);
                }
                return ab / std::sqrt(std::max(1e-9, aa * bb));
            };
            const auto reference = grain(2.0);
            for (qreal scale : { 1.0, 1.5, 3.0, 4.0 }) {
                const double match = alike(reference, grain(scale));
                QVERIFY2(match > 0.4, qPrintable(QString("a %1: %2").arg(scale).arg(match)));
            }
        }
    }

    void loosePinsHoldThreads()
    {
        // El autor, 23-dic: «poner pines individuales en el corcho y que se le puedan anclar hilos».
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        auto note = page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(-350, -100), false);
        auto button = page.findChild<QToolButton*>("botonChincheta");
        QVERIFY(button);
        button->click();
        QCOMPARE(page.selectedNotes().size(), 1);
        auto pin = page.selectedNotes().first();
        QVERIFY(pin->isPin());
        pin->setPos(100, 0);
        page.commit();
        auto viewport = page.view()->viewport();
        const auto at = [&](const QPointF& _scene) { return page.view()->mapFromScene(_scene); };
        const auto drag = [&](const QPoint& _from, const QPoint& _to, int _hold) {
            QTest::qWait(QApplication::doubleClickInterval() + 50);
            QTest::mousePress(viewport, Qt::LeftButton, {}, _from);
            QTest::qWait(_hold);
            for (const QPoint& to : { (_from + _to) / 2, _to }) {
                QMouseEvent move(QEvent::MouseMove, QPointF(to), viewport->mapToGlobal(QPointF(to)), Qt::NoButton, Qt::LeftButton, {});
                QCoreApplication::sendEvent(viewport, &move);
            }
            QTest::mouseRelease(viewport, Qt::LeftButton, {}, _to);
        };
        // Arrastrada, se mueve.
        const QPointF before = pin->pos();
        drag(at(pin->pinScene()), at(pin->pinScene()) + QPoint(60, 50), 0);
        QCOMPARE(pin->pos(), before + QPointF(60, 50));
        QCOMPARE(page.board().threads.size(), 0);
        // Sostenida, suelta un hilo; no se mueve.
        const QPointF still = pin->pos();
        drag(at(pin->pinScene()), at(note->sceneBoundingRect().center()), 420);
        QCOMPARE(pin->pos(), still);
        QCOMPARE(page.board().threads.size(), 1);
        // Y desde un papel, el hilo llega a otra suelta.
        auto other = page.addNote(CorkBoard::Kind::Pin, {}, CorkBoard::Ruling::Blank, QPointF(200, -200), false);
        drag(at(note->pinScene()), at(other->pinScene()), 0);
        QCOMPARE(page.board().threads.size(), 2);
        // Movida, lleva sus hilos; guardada y reabierta, todo sigue.
        QVERIFY(page.saveNow());
        const CorkBoard saved = page.board();
        CorkBoard again;
        QVERIFY(CorkBoard::fromJson(saved.toJson(), &again));
        QCOMPARE(again.items.size(), 3);
        QCOMPARE(again.threads.size(), 2);
        QCOMPARE(int(again.items.last().kind), int(CorkBoard::Kind::Pin));
        // Un ⌘Z por paso, y el hilo amarillo existe.
        page.undo();
        QCOMPARE(page.board().threads.size(), 1);
        const auto colors = CorkBoard::threadColors();
        QVERIFY(std::any_of(colors.cbegin(), colors.cend(), [](const auto& _one) { return _one.second == QString("Amarillo"); }));
        if (const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !captures.isEmpty()) {
            page.redo();
            QTest::qWait(400);
            page.grab().save(QDir(captures).filePath("chinchetas-sueltas.png"));
        }
    }

    // --- Links de video y elementos que se toman del widget (el autor, 23-dic) ---
    /** Contesta como YouTube: el nombre y una miniatura de _size. Cuenta las preguntas. */
    static void pretendYouTube(const QString& _name, const QSize& _size, std::atomic<int>* _asked, std::atomic_bool* _online)
    {
        QImage image(_size, QImage::Format_RGB32);
        image.fill(QColor(20, 110, 190));
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "JPG");
        Web::pretend([=](const QString& _url) -> QByteArray {
            ++*_asked;
            if (!*_online) {
                return {};
            }
            if (_url.contains("oembed")) {
                return QJsonDocument(QJsonObject{ { "title", _name }, { "thumbnail_url", "https://i.ytimg.com/x.jpg" } }).toJson();
            }
            return _url.endsWith("maxresdefault.jpg") ? jpeg : QByteArray();
        });
    }

    void videoLinksAreRecognized()
    {
        QCOMPARE(VideoLinks::service("https://www.youtube.com/watch?v=aqz-KE-bpKQ&t=10s"), QString("YouTube"));
        QCOMPARE(VideoLinks::service("https://youtu.be/aqz-KE-bpKQ?si=abc"), QString("YouTube"));
        QCOMPARE(VideoLinks::service("https://m.youtube.com/shorts/aqz-KE-bpKQ"), QString("YouTube"));
        QCOMPARE(VideoLinks::service("https://vimeo.com/1084537"), QString("Vimeo"));
        QCOMPARE(VideoLinks::service("https://vimeo.com/channels/staffpicks/1084537"), QString("Vimeo"));
        QCOMPARE(VideoLinks::service("https://www.tiktok.com/@a.b/video/6718335390845095173"), QString("TikTok"));
        QCOMPARE(VideoLinks::service("https://www.instagram.com/reel/Cabc_-1/"), QString("Instagram"));
        for (const char* no : { "https://www.youtube.com/@BlenderOfficial", "https://vimeo.com/about", "https://a.test/watch?v=aqz-KE-bpKQ",
                                "https://www.instagram.com/diez50/", "https://notyoutube.com/watch?v=aqz-KE-bpKQ", "file:///a/video/12345" }) {
            QVERIFY2(VideoLinks::service(no).isEmpty(), no);
        }
        // Solo si no hay otra cosa: un texto que menciona un video sigue siendo texto.
        QCOMPARE(VideoLinks::in(" youtu.be/aqz-KE-bpKQ\nhttps://vimeo.com/1084537 ").size(), 2);
        QVERIFY(VideoLinks::in("mira https://youtu.be/aqz-KE-bpKQ").isEmpty());
        QVERIFY(VideoLinks::in("").isEmpty());
    }

    void aVideoLinkIsAPhotoWithItsName()
    {
        const auto p = project();
        const QString link = "https://www.youtube.com/watch?v=aqz-KE-bpKQ", name = "Big Buck Bunny: «un corto» / 60 cuadros";
        std::atomic<int> asked = 0;
        std::atomic_bool online = true;
        pretendYouTube(name, { 1280, 720 }, &asked, &online);
        LinkCatcher catcher;
        QDesktopServices::setUrlHandler("https", &catcher, "open");
        const auto done = qScopeGuard([] {
            Web::pretend({});
            QDesktopServices::unsetUrlHandler("https");
        });
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        QApplication::clipboard()->setText(link);
        page.paste();
        QCOMPARE(page.selectedNotes().size(), 1);
        auto note = page.selectedNotes().first();
        QCOMPARE(int(note->kind()), int(CorkBoard::Kind::Photo));
        QCOMPARE(note->current().text, QString("Video de YouTube")); // nunca la dirección
        const QSizeF before = note->size();
        QTRY_COMPARE(note->current().text, name);
        QVERIFY(note->textFits());
        QVERIFY(!note->item().file.isEmpty());
        QVERIFY(QFileInfo::exists(QDir(p.path()).filePath(note->item().file))); // en el proyecto: se ve sin internet
        QTRY_VERIFY(note->photoWidth() > 0);
        QVERIFY(std::abs(note->size().height() - before.height()) < 1); // no brinca al llegar
        QVERIFY(note->text()->issues().isEmpty());
        // Todo el nombre es azul, y un clic en él abre el video; en la imagen, no.
        const auto formats = note->text()->document()->firstBlock().layout()->formats();
        QCOMPARE(formats.size(), 1);
        QCOMPARE(formats.first().length, int(name.size()));
        QCOMPARE(formats.first().format.foreground().color(), Links::onPaper());
        page.view()->scene()->clearSelection();
        page.view()->centerOn(note);
        const auto at = [&](const QPointF& _local) { return page.view()->mapFromScene(note->mapToScene(_local)); };
        QTest::mouseClick(page.view()->viewport(), Qt::LeftButton, {}, at(note->photoRect().center()));
        QVERIFY(catcher.opened.isEmpty());
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        const auto text = note->text();
        const auto line = text->document()->firstBlock().layout()->lineAt(0);
        const QPointF word = text->document()->documentLayout()->blockBoundingRect(text->document()->firstBlock()).topLeft()
            + QPointF(line.cursorToX(4), line.y() + line.height() / 2);
        QTest::mouseClick(page.view()->viewport(), Qt::LeftButton, {}, at(text->mapToParent(word)));
        QCOMPARE(catcher.opened, QStringList{ link });
        // Su nombre no fue un paso aparte: un ⌘Z lo quita y ⇧⌘Z lo regresa completo, sin preguntar otra vez.
        const int questions = asked;
        page.undo();
        QCOMPARE(page.board().items.size(), 0);
        page.redo();
        QCOMPARE(page.board().items.size(), 1);
        QCOMPARE(page.board().items.first().text, name);
        QVERIFY(!page.board().items.first().file.isEmpty());
        // ⌘C lleva el link, no el nombre.
        page.selectAll();
        page.copy();
        QCOMPARE(QApplication::clipboard()->text(), link);
        // Sin nada escrito abajo, es una foto; de regreso, sigue siendo su vínculo.
        note = page.selectedNotes().first();
        note->setCaption(false);
        QVERIFY(note->linkAt(note->paper().center()).isEmpty());
        note->setCaption(true);
        QCOMPARE(note->current().text, name);
        QCOMPARE(note->text()->document()->firstBlock().layout()->formats().size(), 1);
        page.commit();
        QVERIFY(page.saveNow());
        const auto saved = page.board();
        page.closeProject();
        online = false;
        QVERIFY(page.setProject(p));
        QCOMPARE(page.board().toJson(), saved.toJson()); // en el archivo, las medidas van a décimas
        QTest::qWait(100);
        QCOMPARE(int(asked), questions);
    }

    void aVideoPastedOfflineIsCompletedLater()
    {
        const auto p = project();
        std::atomic<int> asked = 0;
        std::atomic_bool online = false;
        pretendYouTube(QString("Un nombre larguísimo que no se acaba ").repeated(12).trimmed(), { 720, 1280 }, &asked, &online);
        const auto done = qScopeGuard([] { Web::pretend({}); });
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        page.addVideos({ "https://youtu.be/aqz-KE-bpKQ" }, QPointF(0, 0));
        QTRY_VERIFY(asked >= 4);
        QTest::qWait(100);
        QCOMPARE(page.board().items.first().text, QString("Video de YouTube"));
        QVERIFY(page.board().items.first().file.isEmpty());
        QCOMPARE(page.photosPending(), 0); // no busca una foto que no hay
        const qreal pin = page.board().items.first().rect.center().x();
        QVERIFY(page.saveNow());
        page.closeProject();
        online = true;
        QVERIFY(page.setProject(p));
        QTRY_VERIFY(!page.board().items.first().file.isEmpty());
        const auto item = page.board().items.first();
        // Vertical: el papel se angosta sin mover su chincheta, y el nombre cabe aunque termine en puntos.
        QVERIFY(item.rect.height() > item.rect.width());
        QVERIFY(std::abs(item.rect.center().x() - pin) < 0.5);
        QVERIFY(item.text.endsWith(QChar(0x2026)));
        QVERIFY(page.note(item.id)->textFits());
    }

    void aVideoLinkUnderAPhotoKeepsThePhoto()
    {
        const auto p = project();
        std::atomic<int> asked = 0;
        std::atomic_bool online = true;
        pretendYouTube("El video", { 1280, 720 }, &asked, &online);
        const auto done = qScopeGuard([] { Web::pretend({}); });
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.addPhotos({ photo() }, QPointF(0, 0));
        auto note = page.selectedNotes().first();
        const QString file = note->item().file;
        note->setCaption(true);
        page.view()->setFocus();
        note->startEditing();
        QApplication::clipboard()->setText("https://youtu.be/aqz-KE-bpKQ");
        page.paste();
        QTRY_COMPARE(note->current().text, QString("El video"));
        QCOMPARE(note->item().file, file);
        QCOMPARE(page.board().items.size(), 1);
        QCOMPARE(QDir(QDir(p.path()).filePath("corcho")).entryList(QDir::Files).size(), 1); // no baja una que no va a usar
    }

    void thingsAreCarriedFromTheBar()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1100, 760);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 0.9);
        auto window = page.windowHandle();
        const auto center = [&](const char* _button) {
            auto button = page.findChild<QToolButton*>(_button);
            return button->mapTo(&page, button->rect().center());
        };
        const auto hand = [&] { return page.findChild<QWidget*>("papelEnLaMano"); };
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        const auto capture = [&](const QString& _name) {
            if (!captures.isEmpty()) {
                page.grab().save(QDir(captures).filePath(_name));
            }
        };
        // Sostenido, sin moverlo: queda en la mano. Se suelta donde se quiera, por su chincheta.
        const QPoint from = center("botonPostit"), to(720, 420);
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QVERIFY(!hand());
        QTRY_VERIFY(hand());
        for (int i = 1; i <= 12; ++i) {
            QTest::mouseMove(window, from + (to - from) * i / 12);
            QTest::qWait(16);
            if (i == 3 || i == 8) {
                capture(QString("en-la-mano-%1.png").arg(i));
            }
        }
        QCOMPARE(page.board().items.size(), 0);
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        QCOMPARE(page.board().items.size(), 1);
        auto note = page.selectedNotes().first();
        const QPointF pin = page.view()->viewport()->mapTo(&page, page.view()->mapFromScene(note->pinScene()));
        QVERIFY2(QLineF(pin, to).length() < 2, qPrintable(QString("%1, %2").arg(pin.x()).arg(pin.y())));
        QTRY_VERIFY(!hand());
        QCOMPARE(note->opacity(), 1.0);
        QVERIFY(note->editing()); // listo para escribir, como con el clic
        capture("en-la-mano-posado.png");
        QTest::keyClicks(page.view()->viewport(), "Idea");
        QCOMPARE(note->current().text, QString("Idea"));
        page.finishEditing();
        page.view()->scene()->clearSelection();
        QTest::qWait(50);

        // El botón no se quedó con el ratón: lo siguiente llega a donde se hace clic.
        QTest::mouseClick(window, Qt::LeftButton, {}, to + QPoint(0, 60));
        QCOMPARE(page.selectedNotes().size(), 1);
        QCOMPARE(page.board().items.size(), 1);
        page.view()->scene()->clearSelection();
        QTest::qWait(50);

        // Arrastrado, sin esperar. Soltado en la barra, o con Esc, regresa y no queda nada.
        for (const bool escape : { false, true }) {
            const QPoint pinButton = center("botonChincheta");
            QTest::mousePress(window, Qt::LeftButton, {}, pinButton);
            QTest::mouseMove(window, pinButton + QPoint(0, 90));
            QVERIFY(hand());
            QTest::qWait(60);
            if (escape) {
                QTest::keyClick(window, Qt::Key_Escape);
            }
            QTest::mouseMove(window, pinButton);
            QTest::mouseRelease(window, Qt::LeftButton, {}, pinButton);
            QTRY_VERIFY(!hand());
            QCOMPARE(page.board().items.size(), 1);
            QVERIFY(!QApplication::overrideCursor());
        }
        // La chincheta, en su lugar.
        QTest::mousePress(window, Qt::LeftButton, {}, center("botonChincheta"));
        QTest::mouseMove(window, QPoint(300, 300));
        QTest::mouseMove(window, QPoint(300, 500));
        QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(300, 500));
        QCOMPARE(page.board().items.size(), 2);
        QVERIFY(QLineF(page.view()->viewport()->mapTo(&page, page.view()->mapFromScene(page.selectedNotes().first()->pinScene())),
                       QPointF(300, 500)).length() < 2);
        QTRY_VERIFY(!hand());
        page.view()->scene()->clearSelection();
        QTest::qWait(50);
        // Un clic rápido sigue haciendo lo de siempre, y cerrar con algo en la mano no deja nada colgado.
        QTest::mouseClick(window, Qt::LeftButton, {}, center("botonPostit"));
        QCOMPARE(page.board().items.size(), 3);
        page.finishEditing();
        page.view()->scene()->clearSelection();
        QTest::qWait(50);
        QTest::mousePress(window, Qt::LeftButton, {}, center("botonFoto"));
        QTest::mouseMove(window, QPoint(500, 400));
        QVERIFY(hand());
        page.closeProject();
        QVERIFY(!hand());
        QVERIFY(!QApplication::overrideCursor());
        QTest::mouseRelease(window, Qt::LeftButton, {}, QPoint(500, 400));
    }

    /** Con internet de verdad: AULA_INTERNET=1, y AULA_CORCHO_CAPTURAS=<carpeta> para verlo. */
    void videosFromTheInternet()
    {
        if (!qEnvironmentVariableIsSet("AULA_INTERNET")) {
            QSKIP("solo con AULA_INTERNET=1");
        }
        const auto p = project();
        CorkPage page;
        page.resize(1250, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 1.0);
        page.addVideos({ "https://www.youtube.com/watch?v=aqz-KE-bpKQ" }, QPointF(-380, -300));
        page.addVideos({ "https://vimeo.com/1084537" }, QPointF(0, -300));
        page.addVideos({ "https://www.tiktok.com/@scout2015/video/6718335390845095173" }, QPointF(330, -300));
        page.addPhotos({ photo() }, QPointF(-380, 20));
        page.view()->scene()->clearSelection();
        QTest::qWait(300);
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        if (!captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("videos-esperando.png"));
        }
        QTest::qWait(9000);
        for (const auto& item : page.board().items) {
            qInfo() << item.link << item.text << item.file << item.rect << item.fontSize;
        }
        if (!captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("videos.png"));
        }
    }

    void everyPaperIsBornWithItsSketch()
    {
        auto p = project();
        QString error;
        QVERIFY(p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "ANA", &error));
        QImage picture(3000, 2000, QImage::Format_RGB32);
        picture.fill(QColor(30, 90, 200));
        const QString photo = QDir(p.path()).filePath("foto.png");
        QVERIFY(picture.save(photo));
        Sketches::clear();
        const auto shot = [](CorkPage& _page, CorkNote* _note) {
            const QRect place = _page.view()->mapFromScene(_note->sceneBoundingRect()).boundingRect();
            return _page.view()->grab(place).toImage().scaled(64, 64, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        };
        QHash<QString, QImage> sharp;
        {
            CorkPage page;
            page.resize(1400, 900);
            page.show();
            QVERIFY(QTest::qWaitForWindowExposed(&page));
            QVERIFY(page.setProject(p));
            auto idea = page.addNote(CorkBoard::Kind::PostIt);
            idea->setText("una idea");
            page.addNote(CorkBoard::Kind::Card)->setText("una ficha");
            page.addPhotos({ photo });
            QVERIFY(page.addPage("texto.md", 0, QPointF()));
            QVERIFY(page.addCredential(p.memoryEntries(ProjectFolder::kCharactersFolder).first().file, QPointF()));
            page.addNote(CorkBoard::Kind::Pin, {}, CorkBoard::Ruling::Blank, QPointF(), false);
            QList<CorkNote*> notes;
            for (auto item : page.view()->scene()->items()) {
                if (item->type() == CorkNote::Type) {
                    notes << static_cast<CorkNote*>(item);
                    notes.last()->setPos((notes.size() - 1) % 3 * 420, (notes.size() - 1) / 3 * 620);
                }
            }
            QCOMPARE(notes.size(), 6);
            page.view()->scene()->clearSelection();
            QVERIFY(page.saveNow());
            page.view()->setView(QPointF(560, 480), 0.6);
            for (auto note : std::as_const(notes)) {
                QTRY_VERIFY2(note->isComplete() && note->isSharp(0.6 * page.devicePixelRatioF()), qPrintable(note->item().file));
            }
            QTest::qWait(600);
            for (auto note : std::as_const(notes)) {
                sharp.insert(note->id(), shot(page, note));
            }
        }
        Sketches::waitForDone();
        CorkPage page;
        page.resize(1400, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(560, 480), 0.6);
        page.view()->grab(); // el primer cuadro: sin que haya corrido nada más
        for (auto it = sharp.cbegin(); it != sharp.cend(); ++it) {
            auto note = page.note(it.key());
            QVERIFY(note);
            const QImage now = shot(page, note);
            qint64 off = 0;
            for (int y = 0; y < 64; ++y) {
                for (int x = 0; x < 64; ++x) {
                    off += std::abs(qGray(now.pixel(x, y)) - qGray(it.value().pixel(x, y)));
                }
            }
            QVERIFY2(off / 4096.0 < 9, qPrintable(QString("tipo %1: %2").arg(int(note->item().kind)).arg(off / 4096.0)));
        }
        for (auto it = sharp.cbegin(); it != sharp.cend(); ++it) {
            auto note = page.note(it.key());
            QTRY_VERIFY(note->isSharp(0.6 * page.devicePixelRatioF()) && !note->sketched()); // y luego, nítido
        }
    }

    /**
     * El autor, 23-dic: «los pdfs, las ines y documentos tardan en verse la primer vez que abres el corcho». Baja como una foto, así
     * que lo que le falte al empezar se ve vacío todo el camino: ya tiene que traer sus páginas, también la primera vez de todas y al
     * volver a abrir la app. Y volver a mostrarlo no rehace lo que no cambió.
     */
    void pagesAndCredentialsArriveReady()
    {
        auto p = project();
        QString error;
        QVERIFY(p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "ANA", &error));
        const QString source = QDir(p.path()).filePath("contrato-original.pdf");
        {
            QPdfWriter writer(source);
            writer.setResolution(72);
            QPainter painter(&writer);
            painter.fillRect(QRect(40, 60, 400, 500), QColor(150, 190, 225));
            painter.drawText(60, 100, "Un contrato");
        }
        const QString pdf = p.addPdf(source, &error).file;
        QVERIFY2(!pdf.isEmpty(), qPrintable(error));
        const QString ficha = p.memoryEntries(ProjectFolder::kCharactersFolder).first().file;
        QWidget window;
        window.resize(1400, 900);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        {
            CorkPage page(&window);
            page.setGeometry(window.rect());
            page.show();
            QVERIFY(page.setProject(p));
            QVERIFY(page.addPage("texto.md", 0, QPointF(0, 0)));
            QVERIFY(page.addPage(pdf, 0, QPointF(700, 0)));
            QVERIFY(page.addCredential(ficha, QPointF(1200, 0)));
            page.view()->scene()->clearSelection();
            QVERIFY(page.saveNow());
            page.view()->setView(QPointF(600, 0), 0.6);
            page.closeProject();
        }
        Sketches::clear(); // una Mac que nunca las ha visto
        for (const QString when : { "la primera vez", "al reabrir la app" }) {
            CorkPage page(&window);
            page.hide();
            page.readAhead(p); // al abrir el proyecto
            QVERIFY(page.setProject(p));
            page.refreshCredentials();
            page.refreshSheets();
            page.arriveComplete(); // y al picarle al corcho, sin que haya corrido nada más
            QList<CorkNote*> notes;
            for (auto item : page.view()->scene()->items()) {
                if (item->type() == CorkNote::Type) {
                    notes << static_cast<CorkNote*>(item);
                }
            }
            QCOMPARE(notes.size(), 3);
            for (auto note : std::as_const(notes)) {
                if (when == "la primera vez" && note->kind() == CorkBoard::Kind::Credential) {
                    QVERIFY2(note->documentImageWidth() > 0, "la credencial, en blanco"); // sus datos; la foto se funde encima
                    continue;
                }
                QVERIFY2(note->isComplete() && note->isSharp(0.6 * page.devicePixelRatioF()), qPrintable(when + ": " + note->item().file + " " + note->state()));
            }
            page.show();
            QTest::qWait(700);
            QHash<CorkNote*, QString> before;
            for (auto note : std::as_const(notes)) {
                before.insert(note, note->state().section(',', 0, 0)); // la versión de lo que se ve
            }
            page.hide();
            page.refreshSheets();
            page.arriveComplete();
            page.show();
            QTest::qWait(300);
            for (auto note : std::as_const(notes)) {
                QCOMPARE(note->state().section(',', 0, 0), before.value(note));
            }
            page.closeProject();
            Sketches::forgetMemory(); // como al salir de la app
        }
    }

    void credentialsAppearAtOnce()
    {
        // El autor, 22-dic: «las ines tardaron en abrir en el corcho». Con fotos como las suyas (PNG 4K), sin nada en memoria:
        // la primera vez se ven sin esperar a la foto y, al volver a abrir, borrosas desde el primer cuadro; la nítida
        // llega después, sin que ningún cuadro se trabe.
        auto p = project();
        QImage big(3840, 2160, QImage::Format_RGB32);
        for (int y = 0; y < big.height(); ++y) {
            auto line = reinterpret_cast<QRgb*>(big.scanLine(y));
            for (int x = 0; x < big.width(); ++x) {
                const int n = (x * 7919 + y * 104729) % 23;
                line[x] = qRgb((x * 255 / 3840 + n) & 255, (y * 255 / 2160 + n) & 255, 120 + n);
            }
        }
        const QStringList names { "ANA", "BRUNO", "CARLA", "DIEGO", "ELENA", "FIDEL", "GINA", "HUGO" };
        QString error;
        QStringList photos;
        for (const auto& name : names) {
            QVERIFY(p.ensureMemoryEntry(ProjectFolder::kCharactersFolder, name, &error));
            photos << QDir(p.path()).filePath(QString(ProjectFolder::kCharactersFolder) + '/' + name + ".png");
            QVERIFY(photos.size() == 1 ? big.save(photos.first(), "PNG", 60) : QFile::copy(photos.first(), photos.last()));
        }
        {
            CorkPage page;
            page.resize(1200, 800);
            QVERIFY(page.setProject(p));
            int k = 0;
            for (const auto& entry : p.memoryEntries(ProjectFolder::kCharactersFolder)) {
                QVERIFY(page.addCredential(entry.file, QPointF(260 * (k % 4), 180 * (k / 4))));
                ++k;
            }
            QCOMPARE(k, 8);
            QVERIFY(page.saveNow());
        }
        Sketches::clear();
        for (const bool again : { false, true }) {
            // Otra fecha: así no salen de la memoria, como al abrir la app.
            for (const auto& path : std::as_const(photos)) {
                QFile file(path);
                QVERIFY(file.open(QIODevice::ReadWrite));
                QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(again ? -50 : -100), QFileDevice::FileModificationTime));
            }
            CorkPage page;
            page.resize(1200, 800);
            page.show();
            QVERIFY(QTest::qWaitForWindowExposed(&page));
            QElapsedTimer clock, frame;
            clock.start();
            QVERIFY(page.setProject(p));
            page.view()->setView(QPointF(390, 90), 1.0);
            qint64 opened = clock.elapsed(), any = -1, sharp = -1, worst = 0;
            int frames = 0, seenAtFirst = 0;
            QVector<QImage> film;
            while ((sharp < 0 || clock.elapsed() < sharp + 500) && clock.elapsed() < 10000) {
                frame.start();
                film << page.view()->viewport()->grab().toImage();
                QCoreApplication::processEvents();
                worst = std::max(worst, frame.elapsed());
                int seen = 0, good = 0;
                for (auto item : page.view()->scene()->items()) {
                    if (auto note = dynamic_cast<CorkNote*>(item); note && note->kind() == CorkBoard::Kind::Credential) {
                        seen += note->documentImageWidth() > 0;
                        good += note->documentImageWidth() >= 256 && !note->documentStale();
                    }
                }
                if (frames++ == 0) {
                    seenAtFirst = seen;
                }
                if (any < 0 && seen == 8) {
                    any = clock.elapsed();
                }
                if (good == 8 && sharp < 0) {
                    sharp = clock.elapsed();
                }
                QTest::qWait(2);
            }
            qInfo("credenciales, %s: abrir %lld ms, se ven todas a los %lld, nítidas a los %lld; en el primer cuadro %d de 8; peor cuadro %lld ms",
                  again ? "otra vez" : "primera vez", opened, any, sharp, seenAtFirst, worst);
            if (!qEnvironmentVariableIsSet("AULA_SOLO_MEDIR")) {
                QVERIFY(sharp >= 0);
                QCOMPARE(seenAtFirst, again ? 8 : seenAtFirst);
                // Al fundirse, la tarjeta solo se acerca a como queda; y su sombra no se mueve.
                CorkNote* card = nullptr;
                for (auto item : page.view()->scene()->items()) {
                    if (auto note = dynamic_cast<CorkNote*>(item); note && !card) {
                        card = note;
                    }
                }
                const auto far = [&](const QImage& _one, const QImage& _other, const QRectF& _area) {
                    const qreal ratio = _one.devicePixelRatio();
                    const QRectF at = page.view()->viewportTransform().mapRect(card->mapRectToScene(_area));
                    qint64 sum = 0, count = 0;
                    for (int y = qCeil(at.top() * ratio); y < int(at.bottom() * ratio); ++y) {
                        for (int x = qCeil(at.left() * ratio); x < int(at.right() * ratio); ++x) {
                            sum += std::abs(qGray(_one.pixel(x, y)) - qGray(_other.pixel(x, y)));
                            ++count;
                        }
                    }
                    return count ? sum / qreal(count) : 0;
                };
                const QRectF paper = card->paper();
                const QRectF shadow(paper.left() + 20, paper.bottom() + 2, paper.width() - 40, 8);
                qreal before = 1e9, shade = 1e9, back = 0, moved = 0;
                const int from = 6; // ya asentada la vista
                for (int i = from; i < film.size(); ++i) {
                    const qreal now = far(film[i], film.last(), paper.adjusted(2, 2, -2, -2));
                    back = std::max(back, now - before);
                    before = now;
                    const qreal under = far(film[i], film.last(), shadow); // baja: la textura del corcho también se asienta
                    moved = std::max(moved, under - shade);
                    shade = under;
                }
                qInfo("%lld cuadros: la tarjeta retrocede %.2f y su sombra %.2f (de 255)", qint64(film.size()), back, moved);
                QVERIFY2(back < 0.7, "la credencial parpadea al llegar la nítida");
                QVERIFY2(moved < 0.7, "la sombra de la credencial parpadea");
                if (const QString to = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !to.isEmpty()) {
                    film.first().save(QDir(to).filePath(QString("ines-%1-0.png").arg(again)));
                    film.last().save(QDir(to).filePath(QString("ines-%1-9.png").arg(again)));
                }
                QVERIFY2(worst < 60, "la interfaz esperó a las credenciales");
            }
        }
    }

    void drawerWidthScalesThePages()
    {
        // El autor, 21-dic: según el ancho del cajón, la hoja más grande o más chica; a lo máximo, dos.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(40)));
        QSettings().remove("corcho/ancho-cajon");
        CorkPage page;
        page.resize(1500, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.setCurrentDocument("texto.md");
        page.setDrawerOpen(true);
        const auto thumbs = [&] { return page.drawer()->findChildren<QLabel*>("paginaCajon"); };
        QTRY_VERIFY(thumbs().size() > 3);
        QTRY_VERIFY(!static_cast<GlassPanel*>(page.drawer())->isMoving()); // ya terminó de crecer
        // Centrado a lo alto y despegado de la orilla (el autor, 21-dic).
        const QRect open = page.drawer()->geometry();
        QVERIFY(std::abs(open.center().y() - page.rect().center().y()) <= 1);
        QCOMPARE(open.width(), page.drawerWidth());
        QCOMPARE(page.width() - open.right() - 1, 20);
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        // Angosto: una por fila.
        const int narrow = thumbs().first()->width();
        QCOMPARE(thumbs().at(1)->mapTo(page.drawer(), QPoint()).x(), thumbs().at(0)->mapTo(page.drawer(), QPoint()).x());
        if (!captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("cajon-angosto.png"));
        }
        // Arrastrando la orilla: más ancho, hojas más grandes, todavía una por fila.
        auto drawer = page.drawer();
        const auto dragTo = [&](int _width) {
            // Lo que de verdad queda debajo del ratón en la orilla, con su cursor.
            QWidget* grip = drawer->childAt(8, drawer->height() / 2);
            QCOMPARE(grip->objectName(), QString("agarraderaCajon"));
            QCOMPARE(grip->cursor().shape(), Qt::SizeHorCursor);
            const QPoint at(8, grip->height() / 2);
            const QPointF to(at.x() - (_width - drawer->width()), at.y());
            QTest::mousePress(grip, Qt::LeftButton, {}, at);
            QMouseEvent move(QEvent::MouseMove, to, grip->mapToGlobal(to), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(grip, &move);
            QTest::mouseRelease(grip, Qt::LeftButton, {}, at);
            QTest::qWait(300);
        };
        dragTo(320); // (dos por fila, desde 330)
        QTRY_COMPARE(page.drawerWidth(), 320);
        QVERIFY2(thumbs().first()->width() > narrow * 1.5, qPrintable(QString::number(thumbs().first()->width())));
        QCOMPARE(thumbs().at(1)->mapTo(drawer, QPoint()).x(), thumbs().at(0)->mapTo(drawer, QPoint()).x());
        // A lo máximo: dos por fila.
        dragTo(2000);
        QCOMPARE(page.drawerWidth(), 720);
        QVERIFY(thumbs().at(1)->mapTo(drawer, QPoint()).x() > thumbs().at(0)->mapTo(drawer, QPoint()).x());
        QCOMPARE(thumbs().at(1)->mapTo(drawer, QPoint()).y(), thumbs().at(0)->mapTo(drawer, QPoint()).y());
        QTRY_VERIFY(!thumbs().first()->pixmap().isNull());
        if (!captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("cajon-ancho.png"));
        }
        // Es de vidrio: lo que hay debajo se nota. Con un papel azul detrás, el mismo punto cambia de color
        // (la luz casi no: el vidrio la empareja para que lo escrito siempre se lea).
        {
            const auto shown = thumbs();
            const QPoint gap((shown.at(0)->mapTo(&page, QPoint(shown.at(0)->width(), 0)).x()
                              + shown.at(1)->mapTo(&page, QPoint()).x()) / 2, page.height() / 2);
            const qreal ratio = page.devicePixelRatioF();
            const auto color = [&] { return page.grab().toImage().pixelColor((QPointF(gap) * ratio).toPoint()); };
            const QColor before = color();
            auto paper = page.addNote(CorkBoard::Kind::PostIt, QColor("#A9D3F2"), CorkBoard::Ruling::Blank,
                                      page.view()->mapToScene(page.view()->mapFrom(&page, gap)), false);
            paper->setSelected(false);
            QTest::qWait(300);
            const QColor after = color();
            const int bluer = (after.blue() - after.red()) - (before.blue() - before.red());
            QVERIFY2(bluer >= 10, qPrintable(before.name() + " a " + after.name()));
        }
        // Se recuerda.
        QCOMPARE(QSettings().value("corcho/ancho-cajon").toInt(), 720);
        // Doble clic: angosto y otra vez ancho.
        QTest::mouseDClick(drawer->childAt(8, drawer->height() / 2), Qt::LeftButton);
        QCOMPARE(page.drawerWidth(), 196);
        QTest::mouseDClick(drawer->childAt(8, drawer->height() / 2), Qt::LeftButton);
        QCOMPARE(page.drawerWidth(), 460);
        dragTo(100);
        QCOMPARE(page.drawerWidth(), 140);
        dragTo(720);
        // Nunca tapa todo el corcho.
        page.resize(800, 900);
        QVERIFY(page.drawerWidth() <= 800 - 220);
        page.setDrawerOpen(false);
        QSettings().remove("corcho/ancho-cajon");
        QSettings().remove("corcho/cajon-abierto");
    }

    void drawerChoosesAndRemembersTheDocument()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(30)));
        const auto synopsis = p.addDocument(Manuscript::Kind::Novel, "Sinopsis", "Una historia de pasillos.");
        QVERIFY(!synopsis.file.isEmpty());
        const auto v2 = p.addVersion("texto.md", "V.2.0");
        QVERIFY(!v2.file.isEmpty());
        CorkPage page;
        page.resize(1300, 850);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        // Sigue lo abierto a la izquierda.
        page.setCurrentDocument(v2.file);
        page.setDrawerOpen(true);
        QTRY_COMPARE(page.drawerDocument(), v2.file);
        // Elegir otro lo muestra, y se recuerda aunque a la izquierda cambie.
        page.chooseDrawerDocument(synopsis.file);
        QCOMPARE(page.drawerDocument(), synopsis.file);
        page.setCurrentDocument("texto.md");
        QCOMPARE(page.drawerDocument(), synopsis.file);
        {
            CorkPage again;
            again.resize(1300, 850);
            again.show();
            QVERIFY(again.setProject(p));
            again.setDrawerOpen(true);
            QTRY_COMPARE(again.drawerDocument(), synopsis.file);
            // El cajón quedó abierto: al volver a mostrarse, se abre solo.
        }
        QVERIFY(QSettings().value("corcho/cajon-abierto").toBool());
        // Volver a seguir la izquierda.
        page.chooseDrawerDocument({});
        QCOMPARE(page.drawerDocument(), QString("texto.md"));
        // Un documento que desapareció: vuelve a lo de la izquierda.
        page.chooseDrawerDocument("ya no existe.md");
        QCOMPARE(page.drawerDocument(), QString("texto.md"));
        // Las páginas que se ofrecen son las del documento elegido.
        QTRY_VERIFY(page.drawer()->findChildren<QLabel*>("paginaCajon").size() == page.documents()->pageCount("texto.md"));
        if (const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !folder.isEmpty()) {
            QTest::qWait(400);
            page.grab().save(QDir(folder).filePath("cajon.png"));
        }
        page.setDrawerOpen(false);
    }

    void draggedSheetIsLetterSizeAtTheCorkScale()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(12)));
        CorkPage page;
        page.resize(1300, 850);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        const QSizeF letter = CorkBoard::defaultSize(CorkBoard::Kind::Page);
        const QSizeF postIt = CorkBoard::defaultSize(CorkBoard::Kind::PostIt);
        // Carta junto al post-it: 8,5 / 3 de ancho (21,6 cm contra 7,6 cm).
        QVERIFY(qAbs(letter.width() / postIt.width() - 8.5 / 3) < 0.01);
        for (const qreal zoom : { 0.25, 0.5, 1.0 }) {
            page.view()->setZoomCentered(zoom);
            const auto [pixmap, hotSpot] = page.dragSheet("texto.md", 1);
            QVERIFY(!pixmap.isNull());
            const QSizeF shown = QSizeF(pixmap.size()) / pixmap.devicePixelRatio();
            // Mide lo que medirá en el corcho (más la sombra).
            QVERIFY2(qAbs(shown.width() - 20 - letter.width() * zoom) < 3,
                     qPrintable(QString("%1 vs %2").arg(shown.width()).arg(letter.width() * zoom)));
            // Se toma de arriba al centro, donde cae.
            QVERIFY(qAbs(hotSpot.x() - shown.width() / 2) < 2);
        }
        // Soltarla deja la hoja con su página.
        auto sheet = page.addPage("texto.md", 1, QPointF(100, 100));
        QCOMPARE(sheet->documentPage(), 1);
        QCOMPARE(sheet->size(), letter);
    }

    void editingASheetSavesTheOriginalAndKeepsItsPage()
    {
        // El ejemplo del autor: la página 34 se clava; se escribe desde ahí; lo que pasa de página
        // se va a la 35, y la hoja del corcho sigue siendo la 34.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(240)));
        CorkPage page;
        page.resize(1300, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        const int pagesBefore = page.documents()->pageCount("texto.md");
        QVERIFY2(pagesBefore >= 36, qPrintable(QString::number(pagesBefore)));
        const int index = 33; // la página 34
        auto sheet = page.addPage("texto.md", index, QPointF(0, 0));
        const QImage before = page.documents()->render("texto.md", index, 300);
        const QImage nextBefore = page.documents()->render("texto.md", index + 1, 300);
        page.editDocument(sheet);
        QVERIFY(page.documentView());
        auto writer = page.documentView()->writer();
        // El cursor quedó en esa página, no al principio del documento.
        const auto layout = writer->document()->documentLayout();
        const qreal pageHeight = writer->document()->pageSize().height();
        const qreal cursorY = layout->blockBoundingRect(writer->textCursor().block()).top();
        QVERIFY2(cursorY >= pageHeight * (index - 1) && cursorY < pageHeight * (index + 1),
                 qPrintable(QString("%1 en hojas de %2").arg(cursorY).arg(pageHeight)));
        const QString blockText = writer->textCursor().block().text();
        // Se escribe ahí: una acción larga que empuja lo demás.
        QTextCursor cursor = writer->textCursor();
        cursor.movePosition(QTextCursor::StartOfBlock);
        writer->setTextCursor(cursor);
        QTest::keyClicks(page.documentView()->viewport(), "AGREGADO DESDE EL CORCHO ");
        for (int i = 0; i < 6; ++i) {
            QTest::keyClicks(page.documentView()->viewport(),
                             QString(" Una linea mas que empuja el texto hacia la pagina siguiente, numero %1.").arg(i));
        }
        QVERIFY(page.closeDocument());
        QVERIFY(!page.documentView());
        // El .md original tiene lo escrito.
        const QString saved = p.readDocument("texto.md");
        QVERIFY(saved.contains("AGREGADO DESDE EL CORCHO"));
        QVERIFY(saved.contains("numero 5.", Qt::CaseInsensitive)); // en un encabezado, va en mayúsculas
        QVERIFY(!blockText.isEmpty());
        // La hoja sigue siendo la 34, y la 34 ahora se ve distinta; la 35 también (lo empujado).
        QCOMPARE(sheet->documentPage(), index);
        QCOMPARE(page.board().items.first().page, index);
        QTRY_VERIFY(page.documents()->render("texto.md", index, 300) != before);
        QVERIFY(page.documents()->render("texto.md", index + 1, 300) != nextBefore);
        QVERIFY(page.documents()->pageCount("texto.md") >= pagesBefore);
        // ⌘Z en el corcho no deshace el texto (eso vive en el documento).
        QVERIFY(page.saveNow());
        QVERIFY(p.readDocument("texto.md").contains("AGREGADO DESDE EL CORCHO"));
        // Cambios hechos fuera del corcho (en el editor, en otro programa) también se ven en la hoja.
        QVERIFY(p.writeDocument("texto.md", longScreenplay(240, " CAMBIADO")));
        page.hide();
        page.show();
        QTRY_VERIFY(page.documents()->render("texto.md", index, 300) != before);
    }

    /** Abre la hoja `_index` de texto.md encima del corcho, con el cursor al principio del renglón. */
    static WriterItem* openSheet(CorkPage& _page, CorkNote* _sheet)
    {
        _page.editDocument(_sheet);
        if (!_page.documentView()) {
            return nullptr;
        }
        auto writer = _page.documentView()->writer();
        QTextCursor cursor = writer->textCursor();
        cursor.movePosition(QTextCursor::StartOfBlock);
        writer->setTextCursor(cursor);
        return writer;
    }

    void aSheetOnTheEdgeKeepsItsShape()
    {
        // El autor, 21-dic: una hoja a la orilla de la ventana se distorsionaba al acomodarse: su copia
        // era solo lo visible, estirado a la hoja entera.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(60)));
        CorkPage page;
        page.resize(1400, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 3, QPointF(0, 0));
        page.view()->scene()->clearSelection();
        const auto flying = [&page] { return page.findChild<QLabel*>("hojaEnVuelo"); };
        // Lo que se ve de la hoja al despegar, contra cómo se ve entera: la misma escala.
        page.view()->setView(sheet->sceneBoundingRect().center(), 0.6);
        QTest::qWait(500);
        const QImage whole = page.pinnedLook(sheet->id()).toImage();
        QVERIFY(!whole.isNull());
        const QSizeF seen = sheet->sceneBoundingRect().size() * 0.6;
        const QPointF center = sheet->sceneBoundingRect().center();
        const QList<QPointF> edges { { 1400 / 0.6 / 2, 0 }, { -1400 / 0.6 / 2, 0 }, { 0, 900 / 0.6 / 2 }, { 0, -900 / 0.6 / 2 },
                                     { 1400 / 0.6 / 2, 900 / 0.6 / 2 } };
        for (const QPointF& edge : edges) {
            page.view()->setView(center + edge, 0.6);
            QTest::qWait(300);
            const QImage cut = page.pinnedLook(sheet->id()).toImage();
            QVERIFY2(qAbs(cut.width() - whole.width()) <= 3 && qAbs(cut.height() - whole.height()) <= 3,
                     qPrintable(QString("%1x%2 en la orilla, %3x%4 entera").arg(cut.width()).arg(cut.height()).arg(whole.width()).arg(whole.height())));
            // Y es la misma hoja, no un pedazo estirado.
            const QImage a = cut.scaled(80, 104, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
            const QImage b = whole.scaled(80, 104, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
            qint64 off = 0;
            for (int y = 4; y < 100; ++y) {
                for (int x = 4; x < 76; ++x) {
                    off += qAbs(a.constScanLine(y)[x] - b.constScanLine(y)[x]);
                }
            }
            const qreal mean = off / qreal(96 * 72);
            QVERIFY2(mean < 4, qPrintable(QString("la copia se parece poco a la hoja: %1").arg(mean)));
            page.editDocument(sheet);
            QVERIFY(flying());
            QTRY_VERIFY(!flying());
            QVERIFY(page.closeDocument());
            QVERIFY(flying());
            QTRY_VERIFY(!flying());
        }
    }

    void aSheetFliesOpenWithoutGraySides()
    {
        // El autor, 21-dic: sin la ventana gris a los lados; la hoja viaja del corcho a su lugar en
        // el documento, y al cerrar regresa a su papel.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(60)));
        CorkPage page;
        page.resize(1400, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 3, QPointF(-500, 100));
        page.view()->setView(QPointF(0, 300), 0.6);
        page.view()->scene()->clearSelection();
        QTest::qWait(300);
        const QImage before = page.grab().toImage();
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        page.editDocument(sheet);
        QVERIFY(page.documentView());
        auto flight = page.findChild<QLabel*>("hojaEnVuelo");
        QVERIFY2(flight && flight->isVisible(), "la hoja no vuela");
        const QRectF start = flight->property("hoja").toRectF();
        QTest::qWait(130);
        if (!captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("hoja-volando.png"));
        }
        QTest::qWait(400);
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        QVERIFY(!page.documentEditor()->graphicsEffect()); // el documento se ve entero
        // Terminó en la página 4 del documento.
        auto view = page.documentView();
        const QRectF target = view->pageRectOnScreen(3).translated(view->viewport()->mapTo(&page, QPoint()));
        QVERIFY(QRectF(view->viewport()->rect()).translated(view->viewport()->mapTo(&page, QPoint())).intersects(target));
        QVERIFY(start.width() < target.width());
        const QImage open = page.grab().toImage();
        if (!captures.isEmpty()) {
            open.save(QDir(captures).filePath("hoja-abierta.png"));
        }
        // A los lados se ve el corcho, un poco más oscuro (énfasis en la hoja), no una ventana gris:
        // sigue siendo café (más rojo que azul) y apenas más oscuro.
        const qreal dpr = open.devicePixelRatio();
        for (const QPoint at : { QPoint(30, 450), QPoint(60, 850) }) {
            const QColor a = before.pixelColor(at * dpr);
            const QColor b = open.pixelColor(at * dpr);
            QVERIFY2(b.lightness() < a.lightness() - 8 && b.lightness() > a.lightness() * 0.5 && b.red() > b.blue() + 10,
                     qPrintable(QString("en %1,%2: %3 antes, %4 abierta").arg(at.x()).arg(at.y()).arg(a.name(), b.name())));
        }
        // La barra de desplazamiento del documento va pegada a la orilla derecha.
        auto bar = view->verticalScrollBar();
        QVERIFY(bar->isVisible());
        QVERIFY2(bar->mapTo(&page, QPoint(bar->width(), 0)).x() >= page.width() - 2,
                 qPrintable(QString::number(bar->mapTo(&page, QPoint(bar->width(), 0)).x())));
        // Un clic en el corcho a un lado de la hoja cierra.
        {
            QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, QPoint(8, view->viewport()->height() / 2));
            QTRY_VERIFY(!page.documentView() || !page.documentEditor()->isVisible());
            QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
            page.editDocument(sheet);
            QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        }
        // Al cerrar, regresa a su papel.
        QVERIFY(page.closeDocument());
        flight = page.findChild<QLabel*>("hojaEnVuelo");
        QVERIFY2(flight, "la hoja no regresa volando");
        QTest::qWait(130);
        if (!captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("hoja-regresando.png"));
        }
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        QCOMPARE(sheet->opacity(), 1.0);
    }

    void animationsRunAt60fps()
    {
        // El autor, 21-dic: «el software debe correr a 60 fps». Un cuadro cada 16,7 ms; con el reloj
        // de las animaciones (que no va pegado a la pantalla) se acepta una mediana ≤ 17,5 ms y un
        // p95 ≤ 25 ms. Sobre un corcho con 60 papeles y 6 fotos grandes.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(80)));
        CorkPage page;
        page.resize(1500, 950);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        QStringList photos;
        for (int i = 0; i < 6; ++i) {
            QImage image(4000, 3000, QImage::Format_RGB32);
            QPainter painter(&image);
            QLinearGradient gradient(0, 0, 4000, 3000);
            gradient.setColorAt(0, QColor::fromHsv(i * 50, 120, 200));
            gradient.setColorAt(1, QColor::fromHsv(i * 50 + 120, 160, 120));
            painter.fillRect(image.rect(), gradient);
            painter.end();
            const QString file = m_root.filePath(QString("fps %1.jpg").arg(i));
            image.save(file, "JPG", 90);
            photos << file;
        }
        page.addPhotos(photos, QPointF(400, 0));
        for (int i = 0; i < 60; ++i) {
            page.addNote(i % 2 ? CorkBoard::Kind::PostIt : CorkBoard::Kind::Card, QStringLiteral("idea %1").arg(i),
                         CorkBoard::Ruling::Lines, QPointF(-900 + (i % 10) * 230, -500 + (i / 10) * 230), false);
        }
        auto sheet = page.addPage("texto.md", 2, QPointF(-300, 300));
        page.setDrawerOpen(true);
        page.goHome();
        // Que terminen de leerse las fotos y de rehacerse los papeles (eso va en otros hilos y
        // en pedazos; aquí se mide la animación, no la carga).
        const auto photosLoaded = [&] {
            const auto all = notes(page); // una lista guardada: begin y end de dos copias distintas truenan
            return std::all_of(all.begin(), all.end(), [](QGraphicsItem* _item) {
                auto note = static_cast<CorkNote*>(_item);
                return note->kind() != CorkBoard::Kind::Photo || !note->photoSource().isEmpty();
            });
        };
        QTRY_VERIFY_WITH_TIMEOUT(photosLoaded(), 20000);
        QTest::qWait(2500);
        page.view()->scene()->clearSelection();

        struct Result { QString name; Frames frames; };
        QList<Result> results;
        // El vuelo al abrir (y, de paso, el cajón que se va y el corcho que se oscurece).
        page.editDocument(sheet);
        auto flight = page.findChild<QLabel*>("hojaEnVuelo");
        QVERIFY(flight);
        results << Result{ "vuelo al abrir", watchFrames(flight, 430) };
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        QTest::qWait(200);
        QVERIFY(page.closeDocument());
        results << Result{ "vuelo al cerrar", watchFrames(page.findChild<QLabel*>("hojaEnVuelo"), 430) };
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        QTest::qWait(300);
        page.setDrawerOpen(false);
        results << Result{ "cajón que se va", watchFrames(page.drawer(), 240) };
        QTest::qWait(200);
        page.setDrawerOpen(true);
        results << Result{ "cajón que llega", watchFrames(page.drawer(), 240) };
        QTest::qWait(300);
        bool ok = true;
        for (const auto& result : std::as_const(results)) {
            const auto& f = result.frames;
            qInfo().noquote() << QStringLiteral("%1: %2 cuadros, mediana %3 ms, p95 %4 ms")
                                     .arg(result.name)
                                     .arg(f.gaps.size())
                                     .arg(f.median(), 0, 'f', 1)
                                     .arg(f.p95(), 0, 'f', 1);
            if (qEnvironmentVariableIsSet("AULA_CUADROS")) {
                QStringList all;
                for (qreal g : f.gaps) {
                    all << QString::number(g, 'f', 1);
                }
                qInfo().noquote() << "   " << all.join(' ');
            }
            // El reloj de las animaciones de Qt no va pegado a la pantalla (late cada 16 ms y la
            // pantalla cada 16,7; alterna ~19 y ~8 ms). Pintar la hoja cuesta 1–5 ms: el resto es ese
            // desfase. Se pide mediana de un refresco (≤ 18,5 ms), casi todos los cuadros a tiempo y ninguno que pierda más de
            // uno. El primer intervalo es el arranque (lo que tarda en empezar a moverse), aparte.
            const QList<qreal> moving = f.gaps.mid(1);
            const int late = std::count_if(moving.begin(), moving.end(), [](qreal _g) { return _g > 21; });
            const qreal worst = moving.isEmpty() ? 0 : *std::max_element(moving.begin(), moving.end());
            qInfo().noquote() << QStringLiteral("   arranque %1 ms; tarde %2 de %3; el peor %4 ms")
                                     .arg(f.gaps.value(0), 0, 'f', 1).arg(late).arg(moving.size()).arg(worst, 0, 'f', 1);
            ok = ok && f.gaps.size() >= 8 && f.median() <= 18.5 && late <= qMax(2, int(moving.size()) / 5) && worst <= 34
                && f.gaps.value(0) <= 40;
        }
        QVERIFY2(ok, "alguna animación no llega a 60 cuadros por segundo");
        page.setDrawerOpen(false);
        QSettings().remove("corcho/cajon-abierto");
    }

    /** Cuánta tinta (texto oscuro) hay en un rectángulo de una captura, de 0 a 1. */
    static qreal inkIn(const QImage& _frame, const QRectF& _rect)
    {
        const qreal ratio = _frame.devicePixelRatio();
        const QRect r = QRectF(_rect.topLeft() * ratio, _rect.size() * ratio).toAlignedRect().intersected(_frame.rect());
        int ink = 0, all = 0;
        for (int y = r.top(); y < r.bottom(); y += 2) {
            for (int x = r.left(); x < r.right(); x += 2) {
                ++all;
                if (_frame.pixelColor(x, y).lightness() < 110) {
                    ++ink;
                }
            }
        }
        return all ? qreal(ink) / all : 0;
    }

    /** Diferencia media (0–255) entre dos capturas dentro de un rectángulo. */
    static qreal differenceIn(const QImage& _a, const QImage& _b, const QRectF& _rect)
    {
        const qreal ratio = _a.devicePixelRatio();
        const QRect r = QRectF(_rect.topLeft() * ratio, _rect.size() * ratio).toAlignedRect()
                            .intersected(_a.rect()).intersected(_b.rect());
        qreal sum = 0;
        int all = 0;
        for (int y = r.top(); y < r.bottom(); y += 2) {
            for (int x = r.left(); x < r.right(); x += 2) {
                const QColor a = _a.pixelColor(x, y), b = _b.pixelColor(x, y);
                sum += (std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue())) / 3.0;
                ++all;
            }
        }
        return all ? sum / all : 0;
    }

    void editingAndPagingNeverBlink()
    {
        // El autor, 21-dic: «la hoja parece parpadear cuando le haces zoom para editar, o al cambiar
        // de hoja». Se graba cuadro por cuadro y se mide la tinta dentro de la hoja: un cuadro en
        // blanco, o uno que se sale de la tendencia de sus vecinos, es un parpadeo.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(80)));
        CorkPage page;
        page.resize(1400, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 2, QPointF(0, 0));
        page.view()->setView(QPointF(0, 300), 0.9);
        page.view()->scene()->clearSelection();
        QTest::qWait(600);
        const auto record = [&](int _ms, const std::function<QRectF()>& _where) {
            QList<qreal> inks;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < _ms) {
                inks << inkIn(page.grab().toImage(), _where());
                QTest::qWait(4);
            }
            return inks;
        };
        const auto describe = [](const QList<qreal>& _inks) {
            QStringList all;
            for (qreal v : _inks) {
                all << QString::number(v * 100, 'f', 1);
            }
            return all.join(' ');
        };
        // 1) Cambiar de página con las flechas: nunca una hoja sin texto.
        sheet->setSelected(true);
        QTest::qWait(200);
        const auto noteRect = [&] { return page.noteRectOnPage(sheet->id()).adjusted(20, 30, -20, -30); };
        for (int i = 0; i < 3; ++i) {
            const qreal before = inkIn(page.grab().toImage(), noteRect());
            QVERIFY(before > 0.01);
            QToolButton* next = nullptr;
            for (auto button : page.findChildren<QToolButton*>()) {
                if (button->toolTip() == QStringLiteral("Página siguiente") && button->isVisible()) {
                    next = button;
                }
            }
            QVERIFY(next);
            next->click();
            const auto inks = record(260, noteRect);
            const qreal low = *std::min_element(inks.begin(), inks.end());
            if (qEnvironmentVariableIsSet("AULA_CUADROS")) {
                qInfo().noquote() << "página:" << QString::number(before * 100, 'f', 1) << "|" << describe(inks);
            }
            QVERIFY2(low > before * 0.4, qPrintable("cambio de página: " + describe(inks)));
        }
        // 2) Abrir para editar (el autor, 21-dic: «¿no le falta un merge entre los dos estados?»).
        //    Al despegar, la hoja que vuela es idéntica al papel del corcho; al llegar, cuadro a
        //    cuadro, lo que se ve en su página no se aleja de cómo queda (ni se transparenta).
        page.view()->scene()->clearSelection();
        QTest::qWait(300);
        const QRectF pinnedRect = page.noteRectOnPage(sheet->id());
        const QImage beforeOpen = page.grab().toImage();
        page.editDocument(sheet);
        const QImage takeOff = page.grab().toImage();
        const qreal openJump = differenceIn(beforeOpen, takeOff, pinnedRect.adjusted(2, 2, -2, -2));
        auto view = page.documentView();
        QVERIFY(view);
        const int pinned = sheet->documentPage();
        const auto target = [&] {
            return view->pageRectOnScreen(pinned).translated(view->viewport()->mapTo(&page, QPoint())).adjusted(4, 4, -4, -4);
        };
        QList<QImage> landedFrames;
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 1100) {
            const QImage frame = page.grab().toImage();
            auto flight = page.findChild<QLabel*>("hojaEnVuelo");
            const QRectF at = flight ? flight->property("hoja").toRectF() : QRectF();
            const QRectF goal = target().adjusted(-4, -4, 4, 4);
            if (!flight || (QLineF(at.topLeft(), goal.topLeft()).length() < 2 && std::abs(at.width() - goal.width()) < 2)) {
                landedFrames << frame;
            }
            QTest::qWait(4);
        }
        QVERIFY2(landedFrames.size() >= 10, qPrintable(QString::number(landedFrames.size())));
        QList<qreal> openLanding;
        for (const auto& frame : landedFrames) {
            openLanding << differenceIn(frame, landedFrames.last(), target());
        }
        // 3) Cerrar: igual, de vuelta.
        QTest::qWait(300);
        const QRectF openRect = target().adjusted(-4, -4, 4, 4);
        const QImage beforeClose = page.grab().toImage();
        QVERIFY(page.closeDocument());
        const QImage leave = page.grab().toImage();
        const qreal closeJump = differenceIn(beforeClose, leave, openRect.adjusted(2, 2, -2, -2));
        const QRectF home = page.noteRectOnPage(sheet->id()).adjusted(2, 2, -2, -2);
        QList<QImage> homeFrames;
        clock.restart();
        while (clock.elapsed() < 1200) {
            const QImage frame = page.grab().toImage();
            auto flight = page.findChild<QLabel*>("hojaEnVuelo");
            const QRectF at = flight ? flight->property("hoja").toRectF() : QRectF();
            if (!flight || (QLineF(at.topLeft(), home.topLeft()).length() < 4 && std::abs(at.width() - home.width()) < 6)) {
                homeFrames << frame;
                if (qEnvironmentVariableIsSet("AULA_CAPAS")) {
                    QStringList layers;
                    for (auto child : page.findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
                        if (child->isVisible() && child->geometry().intersects(home.toRect())) {
                            layers << child->objectName() + "/" + child->metaObject()->className()
                                          + (child->graphicsEffect() ? "*" : "");
                        }
                    }
                    auto n = page.note(sheet->id());
                    qInfo().noquote() << clock.elapsed() << "nota" << (n ? n->opacity() : -1) << layers.join(", ");
                }
            }
            QTest::qWait(4);
        }
        QTRY_VERIFY(!page.findChild<QLabel*>("hojaEnVuelo"));
        QTest::qWait(200);
        const QImage settledHome = page.grab().toImage();
        QList<qreal> closeLanding;
        for (const auto& frame : homeFrames) {
            closeLanding << differenceIn(frame, settledHome, home);
        }
        const auto worst = [](const QList<qreal>& _l) { return _l.isEmpty() ? 0.0 : *std::max_element(_l.begin(), _l.end()); };
        const QString report = QStringLiteral("despegue %1 · llegada %2 · regreso %3 · posarse %4 (diferencia media, 0–255)")
                                   .arg(openJump, 0, 'f', 1).arg(worst(openLanding), 0, 'f', 1)
                                   .arg(closeJump, 0, 'f', 1).arg(worst(closeLanding), 0, 'f', 1);
        qInfo().noquote() << report;
        if (const QString dir = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !dir.isEmpty()) {
            const auto save = [&](const QImage& _f, const QRectF& _r, const QString& _name) {
                const qreal k = _f.devicePixelRatio();
                _f.copy(QRectF(_r.topLeft() * k, _r.size() * k).toAlignedRect()).save(QDir(dir).filePath(_name));
            };
            const int worstOpen = openLanding.indexOf(worst(openLanding));
            save(landedFrames.value(worstOpen), target(), "vuelo-llegada-peor.png");
            save(landedFrames.last(), target(), "vuelo-llegada-final.png");
            save(beforeClose, openRect, "vuelo-regreso-antes.png");
            save(leave, openRect, "vuelo-regreso-despues.png");
            const int worstHome = closeLanding.indexOf(worst(closeLanding));
            save(homeFrames.value(worstHome), home, "vuelo-posarse-peor.png");
            save(settledHome, home, "vuelo-posarse-final.png");
        }
        if (qEnvironmentVariableIsSet("AULA_CUADROS")) {
            qInfo().noquote() << "llegada:" << describe(openLanding);
            qInfo().noquote() << "posarse:" << describe(closeLanding);
        }
        // Al posarse lo que se ve solo se acerca a como queda: si vuelve a alejarse (una
        // transparencia, un cuadro distinto), es un parpadeo.
        const auto rebound = [](const QList<qreal>& _l) {
            qreal low = 1e9, worstRise = 0;
            for (qreal v : _l) {
                low = qMin(low, v);
                worstRise = qMax(worstRise, v - low);
            }
            return worstRise;
        };
        qInfo().noquote() << QStringLiteral("rebote al llegar %1 · al posarse %2")
                                 .arg(rebound(openLanding), 0, 'f', 1).arg(rebound(closeLanding), 0, 'f', 1);
        QVERIFY2(openJump < 4 && closeJump < 4 && rebound(openLanding) < 1.5 && rebound(closeLanding) < 1.5
                     && worst(openLanding) < 12 && worst(closeLanding) < 12,
                 qPrintable(report));
    }

    void changingTheSheetPageShowsAtOnce()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(120)));
        CorkPage page;
        page.resize(1300, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 5, QPointF(0, 0));
        page.view()->setView(sheet->sceneBoundingRect().center(), 0.8);
        QTRY_COMPARE(sheet->shownDocumentPage(), 5);
        const auto button = [&](const QString& _tip) {
            for (auto b : page.findChildren<QToolButton*>()) {
                if (b->toolTip() == _tip && b->isVisible()) {
                    return b;
                }
            }
            return static_cast<QToolButton*>(nullptr);
        };
        for (int i = 0; i < 6; ++i) {
            QTRY_VERIFY(button("Página siguiente"));
            QElapsedTimer clock;
            clock.start();
            button("Página siguiente")->click();
            QTRY_COMPARE_WITH_TIMEOUT(sheet->shownDocumentPage(), 6 + i, 300);
            QVERIFY2(clock.elapsed() < 150, qPrintable(QString("tardó %1 ms").arg(clock.elapsed())));
        }
        button("Página anterior")->click();
        QTRY_COMPARE_WITH_TIMEOUT(sheet->shownDocumentPage(), 10, 300);
    }

    void copiesOfASheetChangeTogether()
    {
        // El autor, 22-dic: «que se actualicen sin retraso al mismo tiempo los documentos duplicados en el corcho».
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(200)));
        CorkPage page;
        page.resize(1600, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.view()->setView(QPointF(0, 0), 0.6);
        auto sheet = page.addPage("texto.md", 4, QPointF(-1250, -350));
        QTRY_VERIFY(sheet->documentImageWidth() > 0);
        QTest::qWait(400);
        // Duplicada con ⌥: la copia nace con su página, no en blanco.
        page.m_scene->clearSelection();
        sheet->setSelected(true);
        const auto viewport = page.view()->viewport();
        const QPoint from = page.view()->mapFromScene(sheet->sceneBoundingRect().center());
        const QPoint to = page.view()->mapFromScene(sheet->sceneBoundingRect().center() + QPointF(1900, 0));
        QTest::mousePress(viewport, Qt::LeftButton, Qt::AltModifier, from);
        QMouseEvent move(QEvent::MouseMove, QPointF(to), viewport->mapToGlobal(QPointF(to)), Qt::NoButton, Qt::LeftButton,
                         Qt::AltModifier);
        QCoreApplication::sendEvent(viewport, &move);
        QCOMPARE(page.selectedNotes().size(), 1);
        CorkNote* copy = page.selectedNotes().first();
        QVERIFY(copy != sheet);
        QVERIFY(copy->documentImageWidth() > 0);
        QCOMPARE(copy->documentImage(), sheet->documentImage());
        QTest::mouseRelease(viewport, Qt::LeftButton, Qt::AltModifier, to);
        QCOMPARE(page.board().items.size(), 2);
        QTest::qWait(300);

        QVERIFY(openSheet(page, sheet));
        QTest::qWait(900); // que termine de volar
        const QImage before = copy->documentImage();
        const QRect place = page.noteRectOnPage(copy->id()).toAlignedRect().intersected(page.rect());
        QVERIFY(place.width() > 100);
        const QImage seen = page.m_documentBackdrop->grab(place).toImage();
        const QString disk = p.readDocument("texto.md");
        // Mientras se escribe, la copia que se ve detrás cambia ya, sin esperar al guardado.
        QElapsedTimer clock;
        clock.start();
        QTest::keyClicks(page.documentView()->viewport(), "AL MISMO TIEMPO ");
        while (copy->documentImage() == before && clock.elapsed() < 2000) {
            QTest::qWait(1);
        }
        const qint64 delay = clock.elapsed();
        QVERIFY(copy->documentImage() != before);
        QCOMPARE(p.readDocument("texto.md"), disk); // todavía no se guardaba
        QVERIFY(page.m_documentBackdrop->grab(place).toImage() != seen);
        clock.restart();
        page.freshenSheets("texto.md", false);
        qInfo() << "la copia cambió a los" << delay << "ms de empezar a escribir; revisarla cuesta" << clock.elapsed() << "ms";
        QVERIFY2(delay < 250, qPrintable(QString::number(delay)));

        // Al cerrar, las dos con lo último desde el primer momento, y no vuelven a separarse ni a cambiar.
        QTest::keyClicks(page.documentView()->viewport(), "Y AL CERRAR ");
        QVERIFY(page.closeDocument());
        const QImage closed = copy->documentImage();
        QCOMPARE(sheet->documentImage(), closed);
        for (clock.restart(); clock.elapsed() < 1200;) {
            QTest::qWait(3);
            QCOMPARE(sheet->documentImage(), copy->documentImage());
            QCOMPARE(copy->documentImage(), closed);
        }
        QVERIFY(p.readDocument("texto.md").contains("Y AL CERRAR", Qt::CaseInsensitive));

        // Lo que cambie otro programa también llega a las dos, y a la vez.
        QVERIFY(p.writeDocument("texto.md", "INT. OTRA COSA - DÍA\n\n" + p.readDocument("texto.md")));
        for (clock.restart(); copy->documentImage() == closed && clock.elapsed() < 5000;) {
            QTest::qWait(3);
            QCOMPARE(sheet->documentImage(), copy->documentImage());
        }
        QVERIFY(copy->documentImage() != closed);
    }

    void undoInsideASheetLeavesTheFileAsItWas()
    {
        const auto p = project();
        const QString original = longScreenplay(120);
        QVERIFY(p.writeDocument("texto.md", original));
        CorkPage page;
        page.resize(1300, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 10, QPointF(0, 0));
        auto writer = openSheet(page, sheet);
        QVERIFY(writer);
        const QString before = writer->document()->toPlainText();
        QTest::keyClicks(page.documentView()->viewport(), "algo que luego se deshace ");
        QTest::keyClick(page.documentView()->viewport(), Qt::Key_Return);
        QTest::keyClicks(page.documentView()->viewport(), "y otro renglon");
        QVERIFY(writer->document()->toPlainText() != before);
        for (int i = 0; i < 20 && writer->document()->toPlainText() != before; ++i) {
            writer->undo();
        }
        QCOMPARE(writer->document()->toPlainText(), before);
        // Rehacer lo regresa y deshacer otra vez lo quita.
        writer->redo();
        QVERIFY(writer->document()->toPlainText() != before);
        for (int i = 0; i < 20 && writer->document()->toPlainText() != before; ++i) {
            writer->undo();
        }
        QVERIFY(page.closeDocument());
        // Nada cambió: el .md queda igual, byte por byte.
        QCOMPARE(p.readDocument("texto.md"), original);
        QCOMPARE(sheet->documentPage(), 10);
    }

    void anOutsideChangeWhileEditingASheetLosesNothing()
    {
        // El autor escribe en la hoja del corcho y, mientras, otro programa (Obsidian en el teléfono)
        // cambia el mismo .md. Ninguna de las dos versiones se pierde.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(60)));
        CorkPage page;
        page.resize(1300, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 3, QPointF(0, 0));
        QVERIFY(openSheet(page, sheet));
        QTest::keyClicks(page.documentView()->viewport(), "LO MIO DESDE EL CORCHO ");
        const QString theirs = longScreenplay(60, " DE FUERA");
        QTest::qWait(1100); // otra fecha en el disco
        QVERIFY(p.writeDocument("texto.md", theirs));
        QTest::qWait(300);
        page.closeDocument();
        QTest::qWait(300);
        QString all;
        for (const auto& f : QDir(p.path()).entryInfoList({ "*.md" }, QDir::Files)) {
            QFile file(f.filePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            all += QString::fromUtf8(file.readAll());
        }
        QVERIFY2(all.contains("LO MIO DESDE EL CORCHO", Qt::CaseInsensitive), "se perdió lo escrito en el corcho");
        QVERIFY2(all.contains("DE FUERA"), "se perdió lo de fuera");
        // Lo de fuera nunca se pisa: el .md conserva lo que escribió el otro programa.
        QVERIFY(p.readDocument("texto.md").contains("DE FUERA"));
    }

    void aSheetThatCannotBeSavedStaysOpen()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(40)));
        CorkPage page;
        page.resize(1300, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto sheet = page.addPage("texto.md", 2, QPointF(0, 0));
        QVERIFY(openSheet(page, sheet));
        QTest::keyClicks(page.documentView()->viewport(), "NO SE PUEDE PERDER ");
        // La carpeta del proyecto deja de aceptar escritura.
        QFile::setPermissions(p.path(), QFile::ReadOwner | QFile::ExeOwner);
        QVERIFY(!page.closeDocument());
        QVERIFY(page.documentView()); // sigue abierta con lo escrito
        QVERIFY(page.documentView()->writer()->document()->toPlainText().contains("NO SE PUEDE PERDER",
                                                                                  Qt::CaseInsensitive));
        QFile::setPermissions(p.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QVERIFY(page.closeDocument());
        QVERIFY(p.readDocument("texto.md").contains("NO SE PUEDE PERDER", Qt::CaseInsensitive));
    }

    void twoSheetsOfOneDocumentFollowTheEdits()
    {
        // La 5 y la 6 del mismo guion clavadas; se edita desde la 5: las dos se repintan y cada una
        // sigue siendo su número. Luego se edita desde la 6.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(80)));
        CorkPage page;
        page.resize(1300, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto five = page.addPage("texto.md", 4, QPointF(0, 0));
        auto six = page.addPage("texto.md", 5, QPointF(700, 0));
        const QImage fiveBefore = page.documents()->render("texto.md", 4, 300);
        const QImage sixBefore = page.documents()->render("texto.md", 5, 300);
        QVERIFY(openSheet(page, five));
        for (int i = 0; i < 4; ++i) {
            QTest::keyClicks(page.documentView()->viewport(), QString("Empuje %1 con bastante texto para mover renglones. ").arg(i));
        }
        QVERIFY(page.closeDocument());
        QTRY_VERIFY(page.documents()->render("texto.md", 4, 300) != fiveBefore);
        QVERIFY(page.documents()->render("texto.md", 5, 300) != sixBefore);
        QCOMPARE(five->documentPage(), 4);
        QCOMPARE(six->documentPage(), 5);
        QVERIFY(openSheet(page, six));
        QTest::keyClicks(page.documentView()->viewport(), "DESDE LA SEIS ");
        QVERIFY(page.closeDocument());
        const QString saved = p.readDocument("texto.md");
        QVERIFY(saved.contains("Empuje 3", Qt::CaseInsensitive));
        QVERIFY(saved.contains("DESDE LA SEIS", Qt::CaseInsensitive));
        // Abrir otra hoja mientras una está abierta guarda la primera.
        QVERIFY(openSheet(page, five));
        QTest::keyClicks(page.documentView()->viewport(), "PRIMERA ");
        QVERIFY(openSheet(page, six));
        QTest::keyClicks(page.documentView()->viewport(), "SEGUNDA ");
        QVERIFY(page.closeDocument());
        const QString both = p.readDocument("texto.md");
        QVERIFY(both.contains("PRIMERA", Qt::CaseInsensitive));
        QVERIFY(both.contains("SEGUNDA", Qt::CaseInsensitive));
        // Lo editado nunca cambia el tablero (el corcho no guarda texto de las hojas).
        QCOMPARE(page.board().items.size(), 2);
    }

    void locationButtonBringsTheThingsBack()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(900, 400), false);
        // Perdido muy lejos.
        page.view()->setView(QPointF(150000, -120000), 0.6);
        page.goHome();
        QTest::qWait(700);
        const QRectF visible = page.view()->mapToScene(page.view()->viewport()->rect()).boundingRect();
        for (auto item : notes(page)) {
            QVERIFY(visible.contains(item->sceneBoundingRect()));
        }
        QVERIFY(page.view()->zoom() <= 1.0);
        // Un corcho vacío: al origen.
        const auto empty = project();
        CorkPage blank;
        blank.resize(800, 600);
        blank.show();
        QVERIFY(blank.setProject(empty));
        blank.view()->setView(QPointF(5000, 5000), 0.5);
        blank.goHome();
        QTest::qWait(700);
        QVERIFY(QLineF(blank.view()->center(), QPointF(0, 0)).length() < 2);
    }

    void toolbarStartsReducedAndRemembersAndShowsTheDisk()
    {
        QSettings().remove("corcho/barra-ampliada");
        const auto p = project();
        auto page = std::make_unique<CorkPage>();
        page->resize(1600, 800);
        page->show();
        QVERIFY(QTest::qWaitForWindowExposed(page.get()));
        QVERIFY(page->setProject(p));
        auto note = page->addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
        note->setSelected(true);
        const auto visibleMore = [&] {
            for (auto b : page->findChildren<QToolButton*>("botonMas")) {
                if (b->isVisible()) {
                    return b;
                }
            }
            return static_cast<QToolButton*>(nullptr);
        };
        // Reducida aunque haya espacio.
        QTRY_VERIFY(visibleMore());
        QVERIFY(!page->toolbarExpanded());
        QVERIFY(!page->findChild<QFrame*>("widgetFlotanteMas")->isVisible());
        // Ampliada: con espacio, todo en la barra.
        visibleMore()->click();
        QTRY_VERIFY(page->toolbarExpanded());
        QVERIFY(QSettings().value("corcho/barra-ampliada").toBool());
        // El disquete: rojo al cambiar, verde al guardar.
        auto disk = page->findChildren<QWidget*>("disqueteCorcho");
        QVERIFY(!disk.isEmpty());
        page->commit();
        note->setText("Algo nuevo");
        page->commit();
        QTRY_VERIFY(disk.first()->toolTip().contains("Sin guardar"));
        QVERIFY(page->saveNow());
        QTRY_VERIFY(disk.first()->toolTip().contains("guardado"));
        // Otra página (al volver a abrir la app) empieza ampliada, como se dejó.
        page.reset();
        CorkPage again;
        again.resize(1600, 800);
        again.show();
        QVERIFY(again.setProject(p));
        QVERIFY(again.toolbarExpanded());
        QSettings().remove("corcho/barra-ampliada");
    }

    void photosCanBeCropped()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(page.setProject(p));
        page.addPhotos({ photo() }, QPointF(0, 0));
        auto photoNote = static_cast<CorkNote*>(notes(page).first());
        page.setCropping(photoNote, true);
        QVERIFY(photoNote->cropping());
        photoNote->setCropZoom(2);
        page.setCropping(photoNote, false);
        QVERIFY(!photoNote->cropping());
        const QRectF crop = page.board().items.first().crop;
        QVERIFY(!crop.isEmpty());
        QVERIFY(crop.width() < 0.6);
        page.undo();
        QVERIFY(page.board().items.first().crop.isEmpty());
    }

    void cropFrameChangesWidthAndHeight()
    {
        // El autor, 21-dic: el recorte solo dejaba acercar; el marco se jala de sus orillas y esquinas.
        const auto p = project();
        CorkPage page;
        page.resize(1200, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.addPhotos({ photo() }, QPointF(0, 0));
        auto note = static_cast<CorkNote*>(notes(page).first());
        QTRY_VERIFY(!note->photoSource().isEmpty());
        page.view()->centerOn(note);
        note->setSelected(true);
        page.setCropping(note, true);
        QTest::qWait(100);
        auto viewport = page.view()->viewport();
        const auto drag = [&](const QPointF& _from, const QPointF& _to) {
            const QPoint a = page.view()->mapFromScene(note->mapToScene(_from));
            const QPoint b = page.view()->mapFromScene(note->mapToScene(_to));
            QTest::mousePress(viewport, Qt::LeftButton, {}, a);
            for (int i = 1; i <= 6; ++i) {
                const QPointF at = a + (b - a) * (i / 6.0);
                QMouseEvent move(QEvent::MouseMove, at, viewport->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
                QApplication::sendEvent(viewport, &move);
            }
            QTest::mouseRelease(viewport, Qt::LeftButton, {}, b);
            QTest::qWait(50);
        };
        const QSizeF before = note->size();
        const QPointF posBefore = note->pos();
        const QRectF wholeBefore = note->mapRectToScene(note->wholePhotoRect());
        // La orilla derecha, hacia dentro: más angosta, la altura igual, la foto quieta.
        const QRectF r = QRectF(QPointF(), before);
        drag(QPointF(r.right() - 2, r.center().y()), QPointF(r.right() - 2 - before.width() * 0.3, r.center().y()));
        QVERIFY2(note->size().width() < before.width() * 0.8, qPrintable(QString::number(note->size().width())));
        QCOMPARE(note->size().height(), before.height());
        QVERIFY(QLineF(note->mapRectToScene(note->wholePhotoRect()).topLeft(), wholeBefore.topLeft()).length() < 0.5);
        // La de arriba, hacia abajo: más bajita, el marco baja y la foto sigue donde estaba.
        const QSizeF mid = note->size();
        drag(QPointF(mid.width() / 2 + 40, 2), QPointF(mid.width() / 2 + 40, 2 + mid.height() * 0.25));
        QVERIFY2(note->size().height() < mid.height() * 0.85, qPrintable(QString::number(note->size().height())));
        QVERIFY(note->pos().y() > posBefore.y());
        QVERIFY(QLineF(note->mapRectToScene(note->wholePhotoRect()).topLeft(), wholeBefore.topLeft()).length() < 0.5);
        // La esquina de abajo a la izquierda, hacia fuera: no pasa de la foto entera.
        const QSizeF small = note->size();
        drag(QPointF(2, small.height() - 2), QPointF(-4000, small.height() + 4000));
        const QRectF inner = note->mapRectToScene(note->photoRect());
        const QRectF whole = note->mapRectToScene(note->wholePhotoRect());
        QVERIFY(inner.left() >= whole.left() - 0.5 && inner.bottom() <= whole.bottom() + 0.5);
        if (const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !captures.isEmpty()) {
            page.grab().save(QDir(captures).filePath("recorte-orillas.png"));
        }
        page.setCropping(note, false);
        const QRectF crop = page.board().items.first().crop;
        QVERIFY(crop.width() < 1 || crop.height() < 1);
        // ⌘Z regresa el último jalón.
        const QRectF last = page.board().items.first().crop;
        page.undo();
        QVERIFY(!page.board().items.isEmpty());
        QVERIFY(page.board().items.first().crop != last);
    }

    void projectDateCountsEverySave()
    {
        const auto p = project();
        const QDateTime before = p.lastModified();
        // Guardar solo el corcho (o una ficha, u otra versión) también cuenta como trabajo.
        QTest::qWait(1100);
        {
            CorkPage page;
            QVERIFY(page.setProject(p));
            page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0), false);
            QVERIFY(page.saveNow());
        }
        QVERIFY(p.lastModified() > before);
    }

    void workTimeCountsTheCork()
    {
        // El tiempo en el corcho también es trabajo, y se guarda con su lugar.
        auto p = project();
        p.writeDocument("texto.md", "INT. CASA - NOCHE\n\nROLÁN dibuja.\n");
        PageEditor editor;
        editor.resize(1400, 860);
        editor.show();
        editor.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&editor));
        QVERIFY(editor.open(p));
        editor.showCork();
        auto cork = editor.findChild<CorkPage*>();
        cork->addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(0, 0));
        for (int i = 0; i < 3; ++i) {
            QTest::keyClicks(cork->view()->viewport(), "idea ");
            QTest::qWait(1000);
        }
        QVERIFY(editor.saveAll());
        const auto days = WorkTime::load(p.path());
        QVERIFY(!days.isEmpty());
        const auto place = days.last().places.value(WorkTime::kCork);
        QVERIFY2(place.writing >= 2, qPrintable(QString::number(place.writing)));
        QVERIFY(!days.last().places.contains("texto.md") || days.last().places.value("texto.md").writing == 0);

        // Captura de la pestaña Tiempo con un mes de datos de ejemplo.
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        if (!captures.isEmpty()) {
            QVector<WorkTime::Day> sample;
            const QDate today = QDate::currentDate();
            for (int i = 120; i >= 0; --i) {
                if ((i * 7) % 5 == 0) {
                    continue;
                }
                WorkTime::Day day{ today.addDays(-i), (i * 523) % 5400, (i * 911) % 7200, {}, {} };
                if (i < 30) {
                    day.places.insert("texto.md", { day.writing * 6 / 10, day.thinking / 2 });
                    day.places.insert("sinopsis.md", { day.writing / 5, day.thinking / 6 });
                    day.places.insert(WorkTime::kCork, { day.writing / 10, day.thinking / 4 });
                    day.places.insert("personajes/ROLÁN.md", { day.writing / 10, day.thinking / 12 });
                }
                if (i < 30) { // de noche, sobre todo
                    for (const auto& [hour, share] : { std::pair(9, 10), std::pair(16, 15), std::pair(21, 45), std::pair(22, 30) }) {
                        day.hours.insert(hour, { day.writing * share / 100, 0 });
                    }
                }
                sample.append(day);
            }
            StatisticsPage page;
            page.resize(1200, 2700);
            QMap<QString, StatisticsPage::Place> names = {
                { "texto.md", { "La casa del faro  V.6.0", "Documentos" } },
                { "sinopsis.md", { "Sinopsis  V.12", "Documentos" } },
                { WorkTime::kCork, { "Corcho", "Corcho" } },
            };
            page.setWorkTime(sample, 1500, 2100, { { "texto.md", { 1200, 1500 } }, { WorkTime::kCork, { 300, 600 } } },
                             names);
            page.setHabits(WorkTime::habits(sample, today));
            for (auto button : page.findChildren<QPushButton*>()) {
                if (button->text() == "Tiempo") {
                    button->click();
                }
            }
            page.QWidget::show();
            QTest::qWait(200);
            page.grab().save(QDir(captures).filePath("tiempo.png"));
            auto time = page.findChild<TimeView*>();
            time->resize(1000, time->heightForWidth(1000));
            time->grab().save(QDir(captures).filePath("tiempo-entero.png"));
            time->resize(560, time->heightForWidth(560));
            time->grab().save(QDir(captures).filePath("tiempo-angosto.png"));
            // Las otras pestañas, con un guion de verdad (solo se lee).
            if (const QString guion = qEnvironmentVariable("AULA_ESTADISTICAS_GUION"); !guion.isEmpty()) {
                QFile file(guion);
                QVERIFY(file.open(QIODevice::ReadOnly));
                const auto paragraphs = Manuscript::parse(Manuscript::Kind::Screenplay, QString::fromUtf8(file.readAll()));
                page.resize(1200, 1100);
                page.setVersions({ { "texto.md", "V.1" } }, "texto.md",
                                 [&](const QString&) { return Statistics::compute(paragraphs); });
                for (auto button : page.findChildren<QPushButton*>()) {
                    button->click();
                    QTest::qWait(100);
                    page.grab().save(QDir(captures).filePath("estadisticas-" + button->text() + ".png"));
                }
            }
        }
    }

    /** Pintar la pestaña Tiempo no escribe los globos de sus 200 días: solo el del día señalado. */
    void markerLetters()
    {
        // La misma foto con cada letra de mano, para elegir la del plumón: AULA_CAPTURA_PLUMON=<png>.
        const QString out = qEnvironmentVariable("AULA_CAPTURA_PLUMON");
        if (out.isEmpty()) {
            QSKIP("AULA_CAPTURA_PLUMON=<png> para verla");
        }
        const auto p = project();
        const QStringList fonts { "Marker Felt", "Bradley Hand", "Noteworthy", "Chalkboard SE", "SignPainter", "Brush Script MT" };
        QDir(p.path()).mkpath("corcho");
        QVERIFY(QFile::copy(photo(), QDir(p.path()).filePath("corcho/plumon.jpg")));
        CorkBoard board;
        for (int i = 0; i < fonts.size(); ++i) {
            CorkBoard::Item item;
            item.id = CorkBoard::newId();
            item.kind = CorkBoard::Kind::Photo;
            item.file = "corcho/plumon.jpg";
            item.caption = true;
            item.font = fonts.at(i);
            item.align = CorkBoard::HAlign::Center;
            item.valign = CorkBoard::VAlign::Middle;
            item.text = QStringLiteral("La azotea, mañana 7:40");
            item.rect = QRectF(QPointF((i % 3) * 390, (i / 3) * 360), QSizeF(CorkBoard::inches(5), CorkBoard::inches(4.2)));
            board.items.append(item);
        }
        QDir(p.path()).mkpath(".aula");
        {
            QFile file(QDir(p.path()).filePath(CorkBoard::kFile));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(board.toJson());
        }
        CorkPage page;
        page.resize(1500, 1000);
        page.show();
        QVERIFY(page.setProject(p));
        page.goHome();
        QTest::qWait(1500);
        QVERIFY(page.grab().save(out));
    }

    /** La lista «Dónde» no crece por estarla mirando: el segundo que cuenta Estadísticas ya tenía su renglón. */
    void theTimeTabDoesNotGrowWhileWatched()
    {
        const QDate today = QDate::currentDate();
        const QMap<QString, TimeView::Place> names = { { "texto.md", { "Guion", "Documentos" } },
                                                       { WorkTime::kStatistics, { "Estadísticas", "Proyecto" } } };
        const auto day = [&](int _watching) {
            WorkTime::Day one { today, 600, 0, {}, {} };
            one.places["texto.md"].writing = 600;
            if (_watching > 0) {
                one.places[WorkTime::kStatistics].thinking = _watching;
                one.thinking = _watching;
            }
            return QVector<WorkTime::Day> { one };
        };
        TimeView view;
        view.setData(day(0), {}, {}, names);
        const int before = view.heightForWidth(1200);
        for (int seconds : { 1, 30, 90 }) {
            view.setData(day(seconds), {}, {}, names);
            QCOMPARE(view.heightForWidth(1200), before);
        }
    }

    void theTimeTabWritesOnlyTheDayUnderTheMouse()
    {
        const QDate today = QDate::currentDate();
        QVector<WorkTime::Day> days;
        for (int i = 200; i >= 0; --i) {
            days.append({ today.addDays(-i), 600 + i * 7, 900, {}, {} });
        }
        TimeView view;
        view.setData(days, {}, {}, {});
        view.resize(1200, view.heightForWidth(1200));
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QImage sheet(view.size() * 2, QImage::Format_ARGB32_Premultiplied);
        sheet.setDevicePixelRatio(2);
        qint64 best = 1000000;
        for (int i = 0; i < 9; ++i) {
            QElapsedTimer clock;
            clock.start();
            view.render(&sheet);
            best = std::min(best, clock.nsecsElapsed() / 1000);
        }
        qInfo() << "pintar la pestaña Tiempo:" << best / 1000.0 << "ms";
        QVERIFY2(best < 20000, qPrintable(QString("%1 ms").arg(best / 1000.0)));

        // Cada día dice lo suyo: se recorre la hoja y se comparan los globos con las fechas.
        QSet<QString> withYear, plain;
        QString before;
        for (int y = 0; y < view.height(); y += 9) {
            for (int x = 0; x < view.width(); x += 9) {
                const QPointF at(x, y);
                QMouseEvent move(QEvent::MouseMove, at, view.mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(&view, &move);
                const QString text = QToolTip::isVisible() ? QToolTip::text() : QString();
                if (text != before) {
                    before = text;
                    (text.contains(QString::number(today.year())) || text.contains(QString::number(today.year() - 1)) ? withYear : plain).insert(text);
                }
            }
        }
        const auto expected = [&](int _ago, const char* _format) {
            const auto& d = days.at(200 - _ago);
            return QLocale().toString(d.date, _format) + QString("\n%1 en total\n%2 escribiendo\n%3 pensando")
                .arg(WorkTime::format(d.writing + d.thinking), WorkTime::format(d.writing), WorkTime::format(d.thinking));
        };
        for (int ago : { 0, 1, 12, 29 }) {
            QVERIFY2(plain.contains(expected(ago, "dddd d 'de' MMMM")), qPrintable(expected(ago, "dddd d 'de' MMMM")));
        }
        for (int ago : { 0, 1, 29, 90, 170 }) {
            QVERIFY2(withYear.contains(expected(ago, "dddd d 'de' MMMM yyyy")), qPrintable(expected(ago, "dddd d 'de' MMMM yyyy")));
        }
    }

    void toolbarFoldsWhenTheCorkIsNarrow()
    {
        const auto p = project();
        QSettings().remove("corcho/barra-ampliada");
        CorkPage page;
        page.resize(1600, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto card = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(0, 0), false);
        card->setSelected(true);
        QTest::qWait(50);
        const auto more = [&] {
            for (auto b : page.findChildren<QToolButton*>("botonMas")) {
                if (b->isVisible()) {
                    return b;
                }
            }
            return static_cast<QToolButton*>(nullptr);
        };
        const auto toolbar = [&] {
            for (auto frame : page.findChildren<QFrame*>("widgetFlotante")) {
                if (frame->isVisible() && frame->y() < 30) {
                    return frame;
                }
            }
            return static_cast<QFrame*>(nullptr);
        };
        // De inicio, reducida: «más» a la vista y nada debajo.
        QTRY_VERIFY(more());
        QVERIFY(!more()->isChecked());
        QVERIFY(!page.findChild<QFrame*>("widgetFlotanteMas")->isVisible());
        // Ampliada y ancha: todo en la misma barra.
        more()->click();
        QTest::qWait(50);
        QVERIFY(!page.findChild<QFrame*>("widgetFlotanteMas")->isVisible());
        QVERIFY(toolbar()->width() <= page.width());
        // Angosta: la letra y el tamaño bajan a la segunda barra y la de arriba cabe.
        page.resize(640, 800);
        QTRY_VERIFY(page.findChild<QFrame*>("widgetFlotanteMas")->isVisible());
        QTRY_VERIFY(toolbar()->width() <= page.width() - 20);
        if (const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !folder.isEmpty()) {
            page.grab(QRect(0, 0, 640, 160)).save(QDir(folder).filePath("barra-angosta.png"));
        }
        // Con espacio otra vez, vuelve a estar completa.
        page.resize(1600, 800);
        QTRY_VERIFY(!page.findChild<QFrame*>("widgetFlotanteMas")->isVisible());
        QSettings().remove("corcho/barra-ampliada");
    }

    void sheetWidgetFitsANarrowPane()
    {
        // El widget de las hojas (el mismo de comparar y del documento sobre el corcho) se
        // simplifica en una hoja angosta: los bloques sin atajo y sin el nombre del documento.
        auto p = project();
        p.writeDocument("texto.md", "INT. CASA - NOCHE\n\nROLÁN dibuja.\n");
        ComparePane pane;
        pane.resize(1100, 700);
        pane.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pane));
        QVERIFY(pane.open(p, "texto.md", "Courier New"));
        pane.bar()->setName("La casa del faro  V.6.0", true);
        pane.bar()->place();
        const int wide = pane.bar()->width();
        pane.resize(330, 700);
        QTest::qWait(50);
        pane.bar()->place();
        QVERIFY2(pane.bar()->width() < wide, qPrintable(QString("%1 → %2").arg(wide).arg(pane.bar()->width())));
        QVERIFY2(pane.bar()->width() <= pane.view()->viewport()->width(),
                 qPrintable(QString("%1 > %2").arg(pane.bar()->width()).arg(pane.view()->viewport()->width())));
        pane.resize(1100, 700);
        QTest::qWait(50);
        pane.bar()->place();
        QCOMPARE(pane.bar()->width(), wide);
        QVERIFY(pane.close());
    }

    void novelSheetsHaveTextTools()
    {
        // Novela y poema: «⋯» abre la letra del documento, B/I/U y la alineación del párrafo
        // (el autor, 21-dic). Cerrada de inicio, se recuerda; la letra va en .aula/letra.json y la
        // alineación en el .md.
        QSettings().remove("hojas/letra-abierta");
        auto p = project();
        const auto essay = p.addDocument(Manuscript::Kind::Novel, "Ensayo",
                                         "# Título\n\nPrimer párrafo del ensayo.\n\nSegundo párrafo.\n");
        QVERIFY(!essay.file.isEmpty());
        {
            ComparePane pane;
            pane.resize(1100, 800);
            pane.show();
            QVERIFY(QTest::qWaitForWindowExposed(&pane));
            QVERIFY(pane.open(p, essay.file, "Times New Roman"));
            auto more = pane.bar()->findChild<QToolButton*>("botonMasHoja");
            QVERIFY(more);
            QTRY_VERIFY(more->isVisible());
            QVERIFY(!pane.bar()->textToolsOpen());
            QVERIFY(!pane.bar()->textTools()->isVisible());
            more->click();
            QTRY_VERIFY(pane.bar()->textTools()->isVisible());
            QVERIFY(QSettings().value("hojas/letra-abierta").toBool());
            // Debajo de la barra, sin salirse de la hoja.
            QVERIFY(pane.bar()->textTools()->y() > pane.bar()->y() + pane.bar()->height() - 2);
            // Centrar el segundo párrafo.
            auto writer = pane.view()->writer();
            QTextCursor cursor(writer->document()->findBlockByNumber(2));
            writer->setTextCursor(cursor);
            pane.bar()->refreshText();
            QToolButton* center = nullptr;
            for (auto b : pane.bar()->textTools()->findChildren<QToolButton*>()) {
                if (b->property("alineacion").toInt() == int(Manuscript::Align::Center)) {
                    center = b;
                }
            }
            QVERIFY(center);
            center->click();
            QCOMPARE(writer->currentAlign(), Manuscript::Align::Center);
            QVERIFY(writer->document()->findBlockByNumber(2).blockFormat().alignment() & Qt::AlignHCenter);
            // ⌘Z lo regresa, ⇧⌘Z lo vuelve a poner.
            const auto alignOfBlock = [writer](int _n) {
                return PageFormat::shownAlign(Manuscript::Kind::Novel,
                                              writer->document()->findBlockByNumber(_n).blockFormat());
            };
            writer->undo();
            QCOMPARE(alignOfBlock(2), Manuscript::Align::Left);
            writer->redo();
            QCOMPARE(alignOfBlock(2), Manuscript::Align::Center);
            writer->setTextCursor(QTextCursor(writer->document()->findBlockByNumber(2)));
            // Un Intro al final sigue centrado (como en Word).
            cursor = writer->textCursor();
            cursor.movePosition(QTextCursor::EndOfBlock);
            writer->setTextCursor(cursor);
            QTest::keyClick(pane.view()->viewport(), Qt::Key_Return);
            QTest::keyClicks(pane.view()->viewport(), "Nuevo");
            QCOMPARE(writer->currentAlign(), Manuscript::Align::Center);
            // Tamaño 14 y otra letra: el documento cambia y se guarda aparte.
            auto size = pane.bar()->textTools()->findChild<QToolButton*>("tamanoHoja");
            QVERIFY(size && size->menu());
            emit size->menu()->aboutToShow();
            for (auto action : size->menu()->actions()) {
                if (action->text() == "14") {
                    action->trigger();
                }
            }
            QTRY_COMPARE(writer->fontSize(), 14.0);
            QCOMPARE(p.documentTypography(essay.file).size, 14.0);
            auto family = pane.bar()->textTools()->findChild<QToolButton*>("letraHoja");
            emit family->menu()->aboutToShow();
            QString other;
            for (auto action : family->menu()->actions()) {
                if (action->text() != "Times New Roman" && other.isEmpty()) {
                    other = action->text();
                    action->trigger();
                }
            }
            if (!other.isEmpty()) {
                QTRY_COMPARE(writer->fontFamily(), other);
                QCOMPARE(p.documentTypography(essay.file).family, other);
            }
            QVERIFY(pane.close());
        }
        const QString saved = p.readDocument(essay.file);
        QVERIFY2(saved.contains("> Segundo párrafo. <"), qPrintable(saved));
        QVERIFY2(saved.contains("> Nuevo <"), qPrintable(saved));
        QVERIFY(saved.startsWith("# Título\n\nPrimer párrafo del ensayo.\n"));
        {
            // Al volver a abrir: la barra abierta, la letra y el tamaño de este documento.
            ComparePane again;
            again.resize(1100, 800);
            again.show();
            QVERIFY(again.open(p, essay.file, "Times New Roman"));
            QTRY_VERIFY(again.bar()->textTools()->isVisible());
            QCOMPARE(again.view()->writer()->fontSize(), 14.0);
            QCOMPARE(again.view()->writer()->paragraphs().at(2).align, Manuscript::Align::Center);
            if (const QString own = p.documentTypography(essay.file).family; !own.isEmpty()) {
                QCOMPARE(again.view()->writer()->fontFamily(), own);
            }
            // Todo el texto a 14 puntos, también los títulos.
            for (auto block = again.view()->writer()->document()->begin(); block.isValid(); block = block.next()) {
                for (auto it = block.begin(); !it.atEnd(); ++it) {
                    QCOMPARE(it.fragment().charFormat().fontPointSize(), 14.0);
                }
            }
            QVERIFY(again.close());
        }
        // Una versión nueva se ve como su origen.
        const auto v2 = p.addVersion(essay.file, "V.2.0");
        QCOMPARE(p.documentTypography(v2.file).size, 14.0);
        // El guion no tiene «⋯».
        ComparePane screenplay;
        screenplay.resize(1100, 800);
        screenplay.show();
        QVERIFY(screenplay.open(p, "texto.md", "Courier New"));
        QTest::qWait(30);
        QVERIFY(!screenplay.bar()->findChild<QToolButton*>("botonMasHoja")->isVisible());
        QVERIFY(!screenplay.bar()->textTools()->isVisible());
        QVERIFY(screenplay.close());
        if (const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !folder.isEmpty()) {
            ComparePane shot;
            shot.resize(1000, 700);
            shot.show();
            QVERIFY(shot.open(p, essay.file, "Times New Roman"));
            QTest::qWait(300);
            shot.grab().save(QDir(folder).filePath("ensayo-letra.png"));
            QVERIFY(shot.close());
        }
        QSettings().remove("hojas/letra-abierta");
    }

    void postItAndCardTurnIntoEachOther()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1400, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        auto card = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(0, 0), false);
        card->setText("ROLÁN llega tarde");
        card->setSelected(true);
        QTest::qWait(50);
        QToolButton* toPostIt = nullptr;
        for (auto b : page.findChildren<QToolButton*>()) {
            if (b->isVisible() && b->toolTip() == "Volverlo post-it") {
                toPostIt = b;
            }
        }
        QVERIFY(toPostIt);
        toPostIt->click();
        QTRY_COMPARE(card->kind(), CorkBoard::Kind::PostIt);
        QCOMPARE(card->size(), CorkBoard::defaultSize(CorkBoard::Kind::PostIt));
        QCOMPARE(page.board().items.first().text, QString("ROLÁN llega tarde"));
        if (const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !folder.isEmpty()) {
            QTest::qWait(300);
            page.grab(QRect(300, 0, 800, 90)).save(QDir(folder).filePath("barra-postit.png"));
        }
        const auto findToCard = [&] {
            for (auto b : page.findChildren<QToolButton*>()) {
                if (b->isVisible() && b->toolTip() == "Volverlo ficha con cuadrícula") {
                    return b;
                }
            }
            return static_cast<QToolButton*>(nullptr);
        };
        QTRY_VERIFY(findToCard());
        QToolButton* toCard = findToCard();
        toCard->click();
        QTRY_COMPARE(card->kind(), CorkBoard::Kind::Card);
        QCOMPARE(card->item().ruling, CorkBoard::Ruling::Grid);
        page.undo();
        QTRY_COMPARE(page.board().items.first().kind, CorkBoard::Kind::PostIt);
    }

    void paintsAtEveryZoom()
    {
        const auto p = project();
        CorkPage page;
        page.resize(1280, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        // Un tablero de muestra.
        auto a = page.addNote(CorkBoard::Kind::PostIt, CorkBoard::postItColors().at(0).first,
                              CorkBoard::Ruling::Blank, QPointF(-520, -260), false);
        a->setText("Rolán vuelve a la casa de su madre y no reconoce nada");
        auto b = page.addNote(CorkBoard::Kind::PostIt, CorkBoard::postItColors().at(1).first,
                              CorkBoard::Ruling::Blank, QPointF(-260, -200), false);
        b->setText("¿Y si el perro es el narrador?");
        auto c = page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(40, -280), false);
        c->setText("ESCENA 12\nVioleta encuentra la carta.\nNo la abre.\nLa guarda en el abrigo.");
        auto d = page.addNote(CorkBoard::Kind::Card, CorkBoard::cardColors().at(4).first,
                              CorkBoard::Ruling::Grid, QPointF(40, -40), false);
        d->setText("Plano cenital del andén");
        auto e = page.addNote(CorkBoard::Kind::PostIt, CorkBoard::postItColors().at(3).first,
                              CorkBoard::Ruling::Blank, QPointF(-480, 20), false);
        e->setText("tono: Bresson");
        // Cada sujeción, para verlas en las capturas.
        b->setPinStyle(CorkBoard::PinStyle::Tack);
        d->setPinStyle(CorkBoard::PinStyle::MapPin);
        d->setPinColor(CorkBoard::pinColors().at(3).first);
        e->setPinStyle(CorkBoard::PinStyle::Tape);
        e->setPinColor(CorkBoard::pinColors().at(1).first);
        page.addPhotos({ photo() }, QPointF(560, -100));
        page.addThread(a, c);
        page.addThread(c, d);
        page.addThread(b, e);
        page.commit();
        QCOMPARE(page.board().threads.size(), 3);
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        for (const qreal zoom : { 0.12, 0.35, 0.7, 1.0, 2.0, 4.0 }) {
            page.view()->setView(QPointF(0, -60), zoom);
            QTest::qWait(200); // que se asiente el zoom y se haga la textura exacta
            const QImage shot = page.grab().toImage();
            QVERIFY(!shot.isNull());
            if (!captures.isEmpty()) {
                shot.save(QDir(captures).filePath(QString("corcho-%1.png").arg(int(zoom * 100))));
            }
        }
    }

    /**
     * El zoom tiene que ser fluido con muchos elementos y fotos grandes: se simula un pellizco
     * de ida y vuelta, cuadro por cuadro (con los eventos de en medio, como en la app), y ningún
     * cuadro puede pasar de lo que da una pantalla de 60 Hz con holgura. Con AULA_CORCHO_MEDIR=1
     * imprime los tiempos.
     */
    void manyPhotosStaySmoothAndReopenFast()
    {
        // El autor (20-dic): «pruébalo con muchas más fotos». 60 fotos de cámara (4000 × 3000), y
        // luego volver a abrir el corcho, como al reabrir la app directo en él.
        const auto p = project();
        QStringList photos;
        for (int i = 0; i < 6; ++i) {
            QImage image(4000, 3000, QImage::Format_RGB32);
            QPainter painter(&image);
            QLinearGradient gradient(0, 0, 4000, 3000);
            gradient.setColorAt(0, QColor::fromHsv(i * 50, 120, 200));
            gradient.setColorAt(1, QColor::fromHsv(i * 50 + 120, 160, 120));
            painter.fillRect(image.rect(), gradient);
            for (int k = 0; k < 400; ++k) {
                painter.setPen(QPen(QColor::fromHsv((k * 37) % 360, 200, 220), 6));
                painter.drawLine(QPoint((k * 97) % 4000, (k * 53) % 3000), QPoint((k * 61) % 4000, (k * 89) % 3000));
            }
            painter.end();
            const QString first = m_root.filePath(QString("muchas %1-0.jpg").arg(i));
            image.save(first, "JPG", 92);
            photos << first;
            // Copias con otro nombre: cada una se lee aparte (la caché va por archivo).
            for (int k = 1; k < 10; ++k) {
                const QString copy = m_root.filePath(QString("muchas %1-%2.jpg").arg(i).arg(k));
                QFile::copy(first, copy);
                photos << copy;
            }
        }
        QCOMPARE(photos.size(), 60);
        const bool measure = qEnvironmentVariableIsSet("AULA_CORCHO_MEDIR");
        const auto photoNotes = [](CorkPage& _page) {
            QList<CorkNote*> list;
            for (auto item : notes(_page)) {
                auto note = static_cast<CorkNote*>(item);
                if (note->kind() == CorkBoard::Kind::Photo) {
                    list.append(note);
                }
            }
            return list;
        };
        const auto allLoaded = [&](CorkPage& _page) {
            for (auto note : photoNotes(_page)) {
                if (!note->photoWidth()) {
                    return false;
                }
            }
            return true;
        };
        QElapsedTimer clock;
        {
            CorkPage page;
            page.resize(1440, 900);
            page.show();
            QVERIFY(QTest::qWaitForWindowExposed(&page));
            QVERIFY(page.setProject(p));
            page.addPhotos(photos, QPointF(-1500, -1000));
            page.commit();
            page.zoomToFit();
            clock.start();
            QTRY_VERIFY_WITH_TIMEOUT(allLoaded(page), 60000);
            const qint64 firstLoad = clock.elapsed();
            QTest::qWait(300);
            QVector<qint64> frames;
            const auto frame = [&](qreal factor) {
                clock.start();
                page.view()->setZoom(page.view()->zoom() * factor, page.view()->viewport()->rect().center());
                page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames.append(clock.elapsed());
            };
            for (int i = 0; i < 50; ++i) frame(1.04);
            for (int i = 0; i < 80; ++i) frame(1 / 1.04);
            QTest::qWait(400);
            for (int i = 0; i < 40; ++i) frame(1.04);
            auto sorted = frames;
            std::sort(sorted.begin(), sorted.end());
            const qint64 median = sorted.at(sorted.size() / 2);
            const qint64 p95 = sorted.at(sorted.size() * 95 / 100);
            if (measure) {
                qInfo() << "60 fotos: primera carga" << firstLoad << "ms; pellizco mediana" << median
                        << "ms, p95" << p95 << "ms, peor" << sorted.last() << "ms";
            }
            QVERIFY2(median <= 25, qPrintable(QString("mediana %1 ms").arg(median)));
            QVERIFY2(p95 <= 60, qPrintable(QString("p95 %1 ms").arg(p95)));
            QVERIFY(page.saveNow());
        }
        // Al reabrir, las fotos salen de la caché reducida: no se vuelven a leer los originales.
        CorkPage page;
        page.resize(1440, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        clock.start();
        QVERIFY(page.setProject(p));
        page.zoomToFit();
        QTRY_VERIFY_WITH_TIMEOUT(allLoaded(page), 60000);
        const qint64 reopen = clock.elapsed();
        if (measure) {
            qInfo() << "60 fotos: al reabrir, todas a la vista en" << reopen << "ms";
        }
        QVERIFY2(reopen <= 3000, qPrintable(QString("al reabrir %1 ms").arg(reopen)));
    }

    void blinkRun(int _photos, const QSize& _photoSize, bool _wander)
    {
        // El autor, 21-dic: «las imágenes parpadean y los documentos». Se graba cuadro por cuadro un
        // acercamiento desde todo el tablero y de regreso, con fotos y hojas, y en cada cuadro se
        // mira cada una: si ya se había visto con su imagen, nunca puede volver a verse vacía (el
        // gris de espera de una foto, una hoja sin tinta) ni cambiar de golpe y regresar.
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(40)));
        QStringList photos;
        for (int i = 0; i < _photos; ++i) {
            QImage image(_photoSize, QImage::Format_RGB32);
            image.fill(QColor::fromHsv((i * 47) % 360, 200, 210));
            QPainter painter(&image);
            painter.fillRect(QRect(0, 0, _photoSize.width() / 2, _photoSize.height()),
                             QColor::fromHsv((i * 47 + 180) % 360, 200, 120));
            // Una rejilla fina: al verse borrosa se nota (la nitidez se mide con ella).
            painter.setPen(QPen(Qt::black, qMax(2, _photoSize.width() / 400)));
            for (int x = 0; x < _photoSize.width(); x += _photoSize.width() / 24) {
                painter.drawLine(x, 0, x, _photoSize.height());
            }
            painter.end();
            const QString path = m_root.filePath(QString("parpadeo %1.jpg").arg(i));
            QVERIFY(image.save(path, "JPG", 90));
            photos << path;
        }
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        for (int i = 0; i < photos.size(); ++i) {
            page.addPhotos({ photos.at(i) }, QPointF((i % 4) * 420, (i / 4) * 340 - (i / 16) * 2000));
        }
        for (int i = 0; i < 4; ++i) {
            page.addPage("texto.md", i, QPointF(1800 + i * 640, 0));
        }
        // Lejos, a la izquierda, muchas notas: el tablero se hace grande y al alejarse sale el mapa.
        for (int i = 0; i < 300; ++i) {
            page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank,
                         QPointF(-30000 + (i % 30) * 260, -20000 + (i / 30) * 260), false);
        }
        page.view()->scene()->clearSelection();
        QList<CorkNote*> watched;
        for (auto item : notes(page)) {
            auto note = static_cast<CorkNote*>(item);
            if (note->kind() == CorkBoard::Kind::Photo || note->kind() == CorkBoard::Kind::Page) {
                watched << note;
            }
        }
        QCOMPARE(watched.size(), _photos + 4);
        const QString captures = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
        // Qué se ve dentro de un papel: el color medio y cuánto varía.
        struct Look {
            QColor mean;
            qreal spread = 0;
            qreal sharp = 0; //!< el salto medio entre píxeles vecinos (cae si se ve borrosa)
            int width = 0;
            bool visible = false;
            QString image; //!< cuál imagen es: su foto y su escala
        };
        const auto look = [&](const QImage& _frame, CorkNote* _note) {
            Look out;
            const QRectF scene = _note->sceneBoundingRect();
            // La captura va a la densidad de la pantalla (2× en una Retina): a sus píxeles.
            const qreal dpr = _frame.devicePixelRatio();
            const QRectF logical = page.view()->mapFromScene(scene).boundingRect();
            const QRect onScreen = QRectF(logical.topLeft() * dpr, logical.size() * dpr).toRect();
            if (onScreen.width() < 40 * dpr || !_frame.rect().contains(onScreen)) {
                return out;
            }
            const QRect inner = onScreen.adjusted(onScreen.width() / 6, onScreen.height() / 6, -onScreen.width() / 6,
                                                  -onScreen.height() / 6);
            qreal r = 0, g = 0, b = 0, rr = 0, gg = 0, bb = 0;
            int n = 0;
            const int step = qMax(1, inner.width() / 40);
            for (int y = inner.top(); y < inner.bottom(); y += step) {
                for (int x = inner.left(); x < inner.right(); x += step) {
                    const QColor c = _frame.pixelColor(x, y);
                    r += c.red(); g += c.green(); b += c.blue();
                    rr += c.red() * c.red(); gg += c.green() * c.green(); bb += c.blue() * c.blue();
                    ++n;
                }
            }
            if (n == 0) {
                return out;
            }
            r /= n; g /= n; b /= n;
            out.mean = QColor(int(r), int(g), int(b));
            out.spread = std::sqrt(qMax<qreal>(0, (rr / n - r * r) + (gg / n - g * g) + (bb / n - b * b)));
            out.visible = true;
            qreal edges = 0;
            int pairs = 0;
            for (int y = inner.top(); y < inner.bottom(); y += step * 3) {
                for (int x = inner.left(); x + 1 < inner.right(); ++x) {
                    edges += std::abs(qGray(_frame.pixel(x, y)) - qGray(_frame.pixel(x + 1, y)));
                    ++pairs;
                }
            }
            out.sharp = pairs ? edges / pairs : 0;
            out.width = onScreen.width();
            return out;
        };
        // Vacío: la foto sin imagen (gris de espera, uniforme) o la hoja sin tinta (crema lisa).
        const auto empty = [](CorkNote* _note, const Look& _look) {
            if (_note->kind() == CorkBoard::Kind::Photo) {
                const QColor wait("#D8D2C4");
                return _look.spread < 12 && std::abs(_look.mean.red() - wait.red()) < 14
                       && std::abs(_look.mean.green() - wait.green()) < 14 && std::abs(_look.mean.blue() - wait.blue()) < 14;
            }
            return _look.spread < 4; // una hoja con tinta siempre varía
        };
        // De todo el tablero a muy cerca de las fotos y de regreso, como un pellizco lento.
        const QPointF photosCenter(800, 600);
        const QPointF sheetsCenter(2800, 400);
        QVector<QPair<QPointF, qreal>> path;
        for (int i = 0; i <= 90; ++i) {
            const qreal t = i / 90.0;
            path.append({ photosCenter, 0.03 * std::pow(2.5 / 0.03, t) });
        }
        for (int i = 0; i <= 40; ++i) {
            const qreal t = i / 40.0;
            path.append({ photosCenter * (1 - t) + sheetsCenter * t, 2.5 * std::pow(0.6 / 2.5, t) });
        }
        for (int i = 0; i <= 90; ++i) {
            const qreal t = i / 90.0;
            path.append({ sheetsCenter, 0.6 * std::pow(0.02 / 0.6, t) });
        }
        // Y otra vez adentro, ya con todo en las cachés (el regreso es el que más se nota).
        for (int i = 0; i <= 90; ++i) {
            const qreal t = i / 90.0;
            path.append({ photosCenter * (1 - t) + sheetsCenter * t, 0.02 * std::pow(1.6 / 0.02, t) });
        }
        if (_wander) {
            // A lo lejos, con las cachés llenas (se sueltan y encogen las fotos que no se ven), y
            // de regreso a las mismas fotos, de cerca.
            for (int i = 0; i <= 60; ++i) {
                path.append({ photosCenter + QPointF(0, -i * 400), 1.2 });
            }
            for (int i = 0; i <= 60; ++i) {
                path.append({ photosCenter + QPointF(0, -(60 - i) * 400), 1.2 });
            }
        }
        QHash<CorkNote*, Look> last;
        QSet<CorkNote*> seen;
        int blinks = 0, jumps = 0, frameIndex = 0;
        QStringList report;
        for (const auto& [center, zoom] : path) {
            page.view()->setView(center, zoom);
            if (frameIndex == 70 && qEnvironmentVariableIsSet("AULA_PARPADEO_FORZAR")) {
                for (auto note : watched) {
                    note->shrinkPhoto(48); // comprobar que la medición sí ve una foto borrosa
                }
            }
            page.view()->viewport()->repaint();
            QTest::qWait(16); // un cuadro: llegan las fotos y las hojas que estaban en camino
            const QImage frame = page.view()->viewport()->grab().toImage();
            bool bad = false;
            for (auto note : watched) {
                Look now = look(frame, note);
                now.image = QStringLiteral("%1 %2").arg(note->photoStep()).arg(note->state().section(QStringLiteral(", boceto"), 0, 0));
                if (!now.visible) {
                    last.remove(note);
                    continue;
                }
                const bool isEmpty = empty(note, now);
                if (isEmpty && seen.contains(note)) {
                    ++blinks;
                    bad = true;
                    report << QString("cuadro %1, zoom %2: %3 vacía otra vez").arg(frameIndex).arg(zoom, 0, 'f', 3)
                                  .arg(note->kind() == CorkBoard::Kind::Photo ? "foto" : "hoja");
                }
                if (!isEmpty) {
                    seen.insert(note);
                }
                if (last.contains(note) && note->kind() == CorkBoard::Kind::Photo) {
                    const QColor a = last.value(note).mean;
                    const int jump = std::abs(a.red() - now.mean.red()) + std::abs(a.green() - now.mean.green())
                                     + std::abs(a.blue() - now.mean.blue());
                    if (jump > 90) {
                        ++jumps;
                        bad = true;
                        report << QString("cuadro %1, zoom %2: una foto cambió de golpe (%3)").arg(frameIndex)
                                      .arg(zoom, 0, 'f', 3).arg(jump);
                    }
                }
                if (last.contains(note) && note->kind() == CorkBoard::Kind::Photo && now.width > 160) {
                    const Look before = last.value(note);
                    const qreal sizeChange = qreal(now.width) / qMax(1, before.width);
                    // A tamaño parecido, la nitidez no puede caer a la mitad (una foto en baja
                    // resolución que sustituye a la nítida): se notaría como un parpadeo borroso.
                    // Con la misma imagen no cuenta: estirada, a medio píxel, una foto rayada mide la mitad un cuadro.
                    if (now.image != before.image && sizeChange > 0.9 && sizeChange < 1.12 && before.sharp > 4 && now.sharp < before.sharp * 0.55) {
                        ++jumps;
                        bad = true;
                        report << QString("cuadro %1, zoom %2: una foto se vio borrosa (%3 a %4, %5 px)")
                                      .arg(frameIndex).arg(zoom, 0, 'f', 3).arg(before.sharp, 0, 'f', 1)
                                      .arg(now.sharp, 0, 'f', 1).arg(now.width);
                    }
                }
                last.insert(note, now);
            }
            if (bad && !captures.isEmpty()) {
                frame.save(QDir(captures).filePath(QString("parpadeo-%1.png").arg(frameIndex, 3, 10, QChar('0'))));
            }
            ++frameIndex;
        }
        for (const auto& line : report.mid(0, 30)) {
            qInfo().noquote() << line;
        }
        qInfo().noquote() << QString("%1 cuadros, %2 vistas vacías otra vez, %3 cambios de golpe; %4 de %5 vistas")
                                 .arg(frameIndex).arg(blinks).arg(jumps).arg(seen.size()).arg(watched.size());
        QCOMPARE(blinks, 0);
        QCOMPARE(jumps, 0);
    }

    void aLatePhotoReadNeverBlursTheSharpOne()
    {
        // Dos lecturas de la misma foto en hilos distintos: la chica (pedida antes, al alejarse)
        // llega después de la grande (pedida al final). La chica no puede sustituir a la nítida.
        const auto p = project();
        QImage image(3000, 2000, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        const QString path = m_root.filePath("tarde.jpg");
        QVERIFY(image.save(path, "JPG", 90));
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        page.addPhotos({ path }, QPointF(0, 0));
        auto photo = static_cast<CorkNote*>(notes(page).first());
        QTRY_VERIFY(photo->photoWidth() > 0);
        const QString id = photo->id();
        // La grande llega y es la última pedida.
        page.m_photoWanted.insert(id, 2048);
        page.photoLoaded(id, image.scaledToWidth(2048), image.size(), 2048);
        QCOMPARE(photo->photoWidth(), 2048);
        // Luego llega una vieja, chica: no entra.
        page.photoLoaded(id, image.scaledToWidth(256), image.size(), 256);
        QCOMPARE(photo->photoWidth(), 2048);
        // Pedida otra vez una mediana (se alejó): una vieja de 4096 no entra (aleja de lo pedido);
        // una de 1024 sí, y la pedida de 512 al final.
        page.m_photoWanted.insert(id, 512);
        page.photoLoaded(id, image.scaledToWidth(3000), image.size(), 4096);
        QCOMPARE(photo->photoWidth(), 2048);
        page.photoLoaded(id, image.scaledToWidth(1024), image.size(), 1024);
        QCOMPARE(photo->photoWidth(), 1024);
        page.photoLoaded(id, image.scaledToWidth(512), image.size(), 512);
        QCOMPARE(photo->photoWidth(), 512);
        // Una lectura fallida no borra la foto que se ve mientras el archivo exista.
        page.photoLoaded(id, QImage(), image.size(), 512);
        QCOMPARE(photo->photoWidth(), 512);
    }

    void theMapDoesNotFlickerAtItsEdge()
    {
        // Un pellizco que tiembla justo donde empieza el mapa: cambia una vez, no en cada cuadro.
        const auto p = project();
        CorkPage page;
        page.resize(1000, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        for (int i = 0; i < 50; ++i) {
            page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF((i % 10) * 260, (i / 10) * 260), false);
        }
        const qreal dpr = page.view()->viewport()->devicePixelRatioF();
        const qreal edge = CorkPage::kMapScale * 1.15 / dpr;
        int changes = 0;
        bool showing = page.mapShowing();
        for (int i = 0; i < 60; ++i) {
            page.view()->setView(QPointF(1200, 600), edge * (i % 2 ? 0.97 : 1.06));
            page.view()->viewport()->repaint();
            QCoreApplication::processEvents();
            if (page.mapShowing() != showing) {
                showing = page.mapShowing();
                ++changes;
            }
        }
        QVERIFY2(changes <= 1, qPrintable(QString("cambió %1 veces").arg(changes)));
    }

    /** Los hilos se pintan con el corcho, por franjas y en varios núcleos: igual que uno por uno, sin costuras ni vueltas perdidas. */
    void threadsLookTheSameInPieces()
    {
        ThreadLook look;
        look.a = { 40, 60 };
        look.b = { 520, 300 };
        look.c = { 280, 260 };
        look.color = QColor("#c0392b");
        for (int i = 1; i < 140; ++i) {
            const QPointF at = look.a + (look.b - look.a) * (i / 140.0) + QPointF(0, 60 * std::sin(i / 140.0 * M_PI));
            look.twist.append(QLineF(at - QPointF(1.8, 1.4), at + QPointF(1.4, 1.8)));
        }
        for (const qreal zoom : { 0.25, 0.7, 1.9 }) {
            const QSize size(int(600 * zoom), int(420 * zoom));
            QImage whole(size, QImage::Format_RGB32), pieces(size, QImage::Format_RGB32);
            whole.fill(QColor(170, 120, 70));
            pieces.fill(QColor(170, 120, 70));
            {
                QPainter p(&whole);
                p.scale(zoom, zoom);
                look.paint(&p, look.bounds());
            }
            for (int from = 0; from < size.height(); from += 37) {
                const int rows = std::min(37, size.height() - from);
                QImage band(pieces.bits() + from * pieces.bytesPerLine(), size.width(), rows, pieces.bytesPerLine(), QImage::Format_RGB32);
                QPainter p(&band);
                p.translate(0, -from);
                p.scale(zoom, zoom);
                look.paint(&p, QRectF(0, from / zoom, 600, rows / zoom));
            }
            int worst = 0, many = 0;
            for (int y = 0; y < size.height(); ++y) {
                for (int x = 0; x < size.width(); ++x) {
                    const QRgb a = whole.pixel(x, y), b = pieces.pixel(x, y);
                    worst = std::max({ worst, std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) });
                    many += std::abs(qGreen(a) - qGreen(b)) > 6;
                }
            }
            QVERIFY(whole.pixel(int(280 * zoom), 0) == qRgb(170, 120, 70));
            // En la orilla suavizada, el redondeo de Qt cambia algún punto suelto; una vuelta perdida serían decenas y de más de 60.
            QVERIFY2(worst <= 24 && many <= 12, qPrintable(QStringLiteral("a %1 difieren en %2; puntos: %3").arg(zoom).arg(worst).arg(many)));
        }
    }

    /** Pintar los papeles entre núcleos, junto con el corcho, no puede cambiar lo que se ve ni quién tapa a quién. */
    void papersLookTheSameInPieces()
    {
        const auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(6)));
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        using Kind = CorkBoard::Kind;
        const QString photo = m_root.filePath("pieza.png");
        QImage blue(600, 400, QImage::Format_RGB32);
        blue.fill(QColor("#3366aa"));
        QVERIFY(blue.save(photo));
        QList<CorkNote*> all;
        for (int i = 0; i < 36; ++i) {
            // Encimados a propósito: el orden importa.
            const QPointF at((i % 9) * 150 - 600, (i / 9) * 190 - 380);
            const Kind kind = i % 4 == 0 ? Kind::PostIt : i % 4 == 1 ? Kind::Card : i % 4 == 2 ? Kind::Pin : Kind::Photo;
            if (kind == Kind::Photo) {
                page.addPhotos({ photo }, at);
                all << static_cast<CorkNote*>(notes(page).last());
            } else {
                all << page.addNote(kind, {}, CorkBoard::Ruling(i % 3), at, false);
                all.last()->setText(kind == Kind::Pin ? QString() : QStringLiteral("Una idea que se lee"));
            }
        }
        QVERIFY(page.addPage("texto.md", 0, QPointF(0, 0)));
        for (int i = 0; i + 5 < all.size(); i += 4) {
            page.addThread(all.at(i), all.at(i + 5));
        }
        page.commit();
        const auto shot = [&](bool _apart) {
            page.setOneByOne(_apart);
            const qreal ratio = page.view()->viewport()->devicePixelRatioF();
            QImage look(page.view()->viewport()->size() * ratio, QImage::Format_RGB32);
            look.setDevicePixelRatio(ratio);
            page.view()->viewport()->render(&look, QPoint(), QRegion(), QWidget::DrawWindowBackground);
            return look;
        };
        for (const int chosen : { 0, 1, 30 }) { // sin elegir, uno en medio del montón, y muchos
            for (const qreal zoom : { 0.1, 0.33, 0.9, 1.4 }) {
                page.view()->scene()->clearSelection();
                page.view()->setView(QPointF(0, 0), zoom);
                QTRY_VERIFY(page.photosPending() == 0 && page.papersPending() == 0 && page.view()->settled());
                for (int i = 0; i < chosen; ++i) {
                    all.at((i + 13) % all.size())->setSelected(true);
                }
                QTest::qWait(500); // que termine de fundirse y de asentarse
                for (const bool moving : { false, true }) {
                    if (moving) {
                        page.view()->setZoom(zoom * 1.07, page.view()->viewport()->rect().center());
                    }
                    // Si algo terminó de llegar entre una y otra, no se está comparando lo mismo: otra vez.
                    QImage apart = shot(true), together = shot(false);
                    for (int i = 0; i < 40 && shot(true) != apart; ++i) {
                        QTest::qWait(50);
                        apart = shot(true);
                        together = shot(false);
                    }
                    int worst = 0, many = 0;
                    QPoint where;
                    for (int y = 0; y < apart.height(); ++y) {
                        for (int x = 0; x < apart.width(); ++x) {
                            const QRgb a = apart.pixel(x, y), b = together.pixel(x, y);
                            const int far = std::max({ std::abs(qRed(a) - qRed(b)), std::abs(qGreen(a) - qGreen(b)), std::abs(qBlue(a) - qBlue(b)) });
                            many += far > 24;
                            where = far > worst ? QPoint(x, y) : where;
                            worst = std::max(worst, far);
                        }
                    }
                    const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS");
                    if (many > 200 && !folder.isEmpty()) {
                        apart.save(folder + "/uno-por-uno.png");
                        together.save(folder + "/juntos.png");
                    }
                    QVERIFY2(many <= apart.width() * apart.height() / 2000,
                             qPrintable(QStringLiteral("elegidos %1, a %2, en movimiento %3: %4 puntos distintos, el peor %5 en %6, %7")
                                            .arg(chosen).arg(zoom).arg(moving).arg(many).arg(worst).arg(where.x()).arg(where.y())));
                    if (qEnvironmentVariableIsSet("AULA_CORCHO_MEDIR")) {
                        qInfo() << chosen << zoom << moving << "distintos" << many << "peor" << worst << where;
                    }
                }
            }
        }
    }

    void shadowsHoldStillWhileZooming()
    {
        // El autor, 22-dic: «que las sombras no tengan flicker al hacer zoom in, zoom out».
        const auto p = project();
        CorkPage page;
        page.resize(1200, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        QList<CorkNote*> papers;
        papers << page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, QPointF(-170, 0), false);
        papers << page.addNote(CorkBoard::Kind::Card, {}, CorkBoard::Ruling::Lines, QPointF(190, 0), false);
        QImage picture(1200, 900, QImage::Format_RGB32);
        picture.fill(QColor("#8899AA"));
        const QString photo = QDir(p.path()).filePath("sombra.png");
        QVERIFY(picture.save(photo));
        page.addPhotos({ photo }, QPointF(20, 260));
        for (auto item : page.view()->scene()->items()) {
            if (auto note = dynamic_cast<CorkNote*>(item); note && note->kind() == CorkBoard::Kind::Photo) {
                papers << note;
            }
        }
        QCOMPARE(papers.size(), 3);
        QTRY_VERIFY(papers.last()->photoWidth() > 0);
        page.view()->scene()->clearSelection();
        QTest::qWait(300);
        QVector<qreal> path;
        const qreal ratio = page.view()->viewport()->devicePixelRatioF();
        for (int i = 0; i <= 150; ++i) { // de lejos a cerca y de regreso
            path << 0.16 / ratio * std::pow(13.0, i / 150.0);
        }
        for (int i = 0; i <= 150; ++i) {
            path << 2.1 / ratio * std::pow(1 / 13.0, i / 150.0);
        }
        QVector<QVector<qreal>> shades(papers.size());
        for (const qreal zoom : path) {
            page.view()->setView(QPointF(20.3, 10.7), zoom);
            const QImage with = page.view()->viewport()->grab().toImage();
            const bool map = page.mapShowing();
            for (auto paper : papers) {
                paper->setOpacity(0);
            }
            page.clearMap();
            const QImage bare = page.view()->viewport()->grab().toImage();
            for (auto paper : papers) {
                paper->setOpacity(1);
            }
            if (map) {
                page.clearMap();
            }
            for (int k = 0; k < papers.size(); ++k) {
                // Toda la sombra de abajo, desde justo afuera del papel hasta donde ya no hay.
                const QRectF paper = papers[k]->paper();
                const QRectF band(paper.left() + paper.width() * 0.3, paper.bottom(), paper.width() * 0.4, 14);
                shades[k] << shadeOf(with, bare, page.view()->viewportTransform().mapRect(papers[k]->mapRectToScene(band)));
            }
            QTest::qWait(8);
        }
        for (const auto& shade : std::as_const(shades)) {
            int at = -1;
            const qreal worst = worstShade(shade, &at);
            QString line;
            for (int i = 0; i < shade.size(); i += qEnvironmentVariableIsSet("AULA_SOMBRAS") ? 1 : 1000) {
                line += QStringLiteral(" %1:%2").arg(path[i], 0, 'g', 3).arg(shade[i] * 100, 0, 'f', 1);
            }
            qInfo().noquote() << QStringLiteral("papel: la sombra brinca %1 % en el cuadro %2").arg(worst * 100, 0, 'f', 1).arg(at) << line;
            // De lejos la sombra mide un píxel: un par de centésimas son de la medida. Antes brincaba 25.
            QVERIFY2(worst < 0.06, qPrintable(QStringLiteral("la sombra brinca %1 %").arg(worst * 100, 0, 'f', 1)));
        }
    }

    void sheetShadowsHoldStillWhileZooming()
    {
        // Lo mismo con las hojas sobre la mesa.
        PageView view;
        view.reset(Manuscript::Kind::Novel, "Times New Roman", {}, nullptr, 12.0)
            ->setParagraphs(Manuscript::parse(Manuscript::Kind::Novel, QString("Un párrafo.\n\n").repeated(120)), false);
        view.resize(1300, 900);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        const qreal ratio = view.viewport()->devicePixelRatioF();
        QImage desk((QSizeF(view.viewport()->size()) * ratio).toSize(), QImage::Format_RGB32);
        desk.setDevicePixelRatio(ratio);
        {
            QPainter p(&desk);
            Desk::instance()->paint(&p, view.viewport(), view.viewport()->rect());
        }
        QVector<qreal> shade;
        for (int i = 0; i <= 200; ++i) {
            view.setZoom(0.3 * std::pow(8.0, (i <= 100 ? i : 200 - i) / 100.0));
            const QRectF sheet = view.sheetRect(0);
            const QRectF band(sheet.left() + sheet.width() * 0.45, sheet.bottom(), sheet.width() * 0.1, 12);
            const int off = view.mapFromScene(band.topLeft()).y() - view.viewport()->height() / 2;
            view.verticalScrollBar()->setValue(view.verticalScrollBar()->value() + off);
            const QImage with = view.viewport()->grab().toImage();
            shade << shadeOf(with, desk, view.viewportTransform().mapRect(band));
        }
        int at = -1;
        const qreal worst = worstShade(shade, &at);
        QString line;
        for (const qreal one : std::as_const(shade)) {
            line += QStringLiteral(" %1").arg(one * 100, 0, 'f', 1);
        }
        qInfo().noquote() << QStringLiteral("hoja: la sombra brinca %1 % en el cuadro %2").arg(worst * 100, 0, 'f', 1).arg(at)
                          << (qEnvironmentVariableIsSet("AULA_SOMBRAS") ? line : QString());
        QVERIFY(shade.count(-1) < 20);
        QVERIFY2(worst < 0.06, "la sombra de la hoja brinca");
    }

    void zoomNeverBlinks() { blinkRun(16, QSize(3000, 2000), false); }

    void zoomNeverBlinksWithManyBigPhotos()
    {
        // Las suficientes fotos grandes para pasar el tope de las cachés (160 MB): las que dejan
        // de verse se encogen y, al volver, no pueden verse borrosas ni vacías.
        blinkRun(48, QSize(4000, 3000), true);
    }

    void hundredsOfPhotos()
    {
        // Medición larga (no corre en ctest): AULA_CORCHO_MUCHAS=<número de fotos>.
        const int count = qEnvironmentVariableIntValue("AULA_CORCHO_MUCHAS");
        if (count <= 0) {
            QSKIP("AULA_CORCHO_MUCHAS=<fotos> para medir");
        }
        const auto rss = [] {
            rusage usage{};
            getrusage(RUSAGE_SELF, &usage);
            return usage.ru_maxrss / (1024 * 1024); // macOS: bytes
        };
        const auto now = [] {
            mach_task_basic_info info{};
            mach_msg_type_number_t size = MACH_TASK_BASIC_INFO_COUNT;
            task_info(mach_task_self(), MACH_TASK_BASIC_INFO, task_info_t(&info), &size);
            return qint64(info.resident_size / (1024 * 1024));
        };
        const auto p = project();
        QStringList photos;
        for (int i = 0; i < count; ++i) {
            QImage image(4000, 3000, QImage::Format_RGB32);
            QPainter painter(&image);
            QLinearGradient gradient(0, 0, 4000, 3000);
            gradient.setColorAt(0, QColor::fromHsv((i * 37) % 360, 120, 200));
            gradient.setColorAt(1, QColor::fromHsv((i * 37 + 120) % 360, 160, 120));
            painter.fillRect(image.rect(), gradient);
            painter.setPen(QPen(Qt::white, 40));
            painter.drawText(image.rect(), Qt::AlignCenter, QString::number(i));
            painter.drawEllipse(QPoint(2000, 1500), 900 + (i % 7) * 60, 900);
            painter.end();
            const QString path = m_root.filePath(QString("cientos %1.jpg").arg(i));
            image.save(path, "JPG", 85);
            photos << path;
        }
        qInfo() << "fotos hechas, memoria" << now() << "MB";
        CorkPage page;
        page.resize(1440, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        // En una cuadrícula, con notas entre las fotos.
        const int columns = int(std::ceil(std::sqrt(count * 1.5)));
        for (int i = 0; i < count; ++i) {
            page.addPhotos({ photos.at(i) }, QPointF((i % columns) * 420, (i / columns) * 340));
        }
        for (int i = 0; i < count * 2; ++i) {
            auto note = page.addNote(i % 3 ? CorkBoard::Kind::PostIt : CorkBoard::Kind::Card, {}, CorkBoard::Ruling(i % 3),
                                     QPointF((i % columns) * 420 + 200, (i / columns) * 170 + 4000), false);
            note->setText(QString("Idea %1").arg(i));
        }
        qInfo() << "papeles puestos, memoria" << now() << "MB";
        page.commit();
        qInfo() << "guardado, memoria" << now() << "MB";
        QElapsedTimer clock;
        QVector<qint64> frames;
        const auto frame = [&](const std::function<void()>& _move) {
            clock.start();
            _move();
            page.view()->viewport()->repaint();
            QCoreApplication::processEvents();
            frames.append(clock.elapsed());
        };
        const auto caches = [&] {
            qint64 render = 0, photo = 0;
            int big = 0;
            for (auto item : page.view()->scene()->items()) {
                if (item->type() == CorkNote::Type) {
                    auto note = static_cast<CorkNote*>(item);
                    const qint64 p = qint64(note->photoWidth()) * note->photoWidth() * 3;
                    photo += p;
                    render += note->cacheBytes();
                    big += note->photoWidth() > 256;
                }
            }
            return QString("cachés %1 MB (fotos ~%2 MB, %3 grandes)").arg(render >> 20).arg(photo >> 20).arg(big);
        };
        const auto report = [&](const char* _what) {
            auto sorted = frames;
            std::sort(sorted.begin(), sorted.end());
            qInfo() << _what << "mediana" << sorted.at(sorted.size() / 2) << "ms, p95" << sorted.at(sorted.size() * 95 / 100)
                    << "ms, peor" << sorted.last() << "ms; memoria" << now() << "MB (máxima" << rss() << ")" << caches();
            frames.clear();
        };
        page.zoomToFit();
        clock.start();
        QTest::qWait(3000);
        qInfo() << count << "fotos y" << count * 2 << "notas; todo a la vista tras 3 s, memoria" << now() << "MB; zoom"
                << page.view()->zoom();
        if (const QString folder = qEnvironmentVariable("AULA_CORCHO_CAPTURAS"); !folder.isEmpty()) {
            page.view()->viewport()->grab().save(QDir(folder).filePath("cientos-lejos.png"));
            page.view()->setZoom(0.2, page.view()->viewport()->rect().center());
            QTest::qWait(1500);
            page.view()->viewport()->grab().save(QDir(folder).filePath("cientos-medio.png"));
            page.zoomToFit();
            QTest::qWait(500);
        }
        // Lejos, quieto: cuadros enteros (el mapa ya hecho).
        for (int i = 0; i < 30; ++i) {
            frame([&] { page.view()->setView(page.view()->mapToScene(page.view()->viewport()->rect().center()) + QPointF(60, 0), page.view()->zoom()); });
        }
        report("recorrer de lejos");
        for (int i = 0; i < 120; ++i) {
            frame([&] { page.view()->setZoom(page.view()->zoom() * 1.03, page.view()->viewport()->rect().center()); });
        }
        report("acercar desde todo");
        for (int i = 0; i < 200; ++i) {
            frame([&] { page.view()->setView(page.view()->mapToScene(page.view()->viewport()->rect().center()) + QPointF(40, 25), page.view()->zoom()); });
        }
        report("recorrer de cerca");
        for (int i = 0; i < 140; ++i) {
            frame([&] { page.view()->setZoom(page.view()->zoom() / 1.03, page.view()->viewport()->rect().center()); });
        }
        report("alejar");
        QTest::qWait(1500);
        qInfo() << "al final, memoria" << now() << "MB";
        if (qEnvironmentVariableIsSet("AULA_CORCHO_VMMAP")) {
            QProcess vmmap;
            vmmap.start("/usr/bin/vmmap", { "--summary", QString::number(QCoreApplication::applicationPid()) });
            vmmap.waitForFinished(60000);
            qInfo().noquote() << vmmap.readAllStandardOutput().right(5000);
        }
    }

    void photosAppearFast()
    {
        // Medición (no corre en ctest): AULA_CORCHO_APARECER=<fotos>. Cuánto tardan las fotos en
        // aparecer (la primera vez, sin caché; al acercarse; al volver a abrir) y cuánto duran los
        // cuadros mientras llegan (el autor, 21-dic: «aguantar muchas más fotos a 60 fps y que no
        // tarden en aparecer»).
        const int count = qEnvironmentVariableIntValue("AULA_CORCHO_APARECER");
        if (count <= 0) {
            QSKIP("AULA_CORCHO_APARECER=<fotos> para medir");
        }
        const auto p = project();
        const QString stamp = QString::number(QDateTime::currentMSecsSinceEpoch()); // archivos nuevos: sin caché
        QStringList photos;
        QImage base(4000, 3000, QImage::Format_RGB32);
        // AULA_CORCHO_FOTOS_DE=<carpeta>: copias de fotos de verdad (repetidas hasta llegar a la
        // cuenta), con nombre nuevo para que no salgan de la caché. La carpeta no se toca.
        QStringList real;
        if (const QString from = qEnvironmentVariable("AULA_CORCHO_FOTOS_DE"); !from.isEmpty()) {
            for (const QFileInfo& info : QDir(from).entryInfoList({"*.png", "*.jpg", "*.jpeg", "*.heic"}, QDir::Files)) {
                real << info.absoluteFilePath();
            }
        }
        for (int i = 0; i < count && !real.isEmpty(); ++i) {
            const QString source = real.at(i % real.size());
            const QString path = m_root.filePath(QString("aparecer %1 %2.%3").arg(stamp).arg(i).arg(QFileInfo(source).suffix()));
            QVERIFY(QFile::copy(source, path));
            photos << path;
        }
        for (int i = 0; i < count && real.isEmpty(); ++i) {
            QPainter painter(&base);
            painter.fillRect(base.rect(), QColor::fromHsv((i * 37) % 360, 120, 200));
            painter.setPen(QPen(Qt::white, 40));
            for (int k = 0; k < 30; ++k) {
                painter.drawLine(QPoint((k * 137 + i * 11) % 4000, 0), QPoint((k * 71 + i * 29) % 4000, 3000));
            }
            painter.drawText(base.rect(), Qt::AlignCenter, QString::number(i));
            painter.end();
            const QString path = m_root.filePath(QString("aparecer %1 %2.jpg").arg(stamp).arg(i));
            base.save(path, "JPG", 85);
            photos << path;
        }
        qInfo() << count << "fotos de 4000×3000 hechas";
        const int columns = int(std::ceil(std::sqrt(count * 1.4)));
        QVector<qint64> frames;
        QElapsedTimer clock;
        const auto report = [&](const QString& _what) {
            if (frames.isEmpty()) {
                return;
            }
            auto sorted = frames;
            std::sort(sorted.begin(), sorted.end());
            const int late = std::count_if(frames.begin(), frames.end(), [](qint64 _f) { return _f > 17; });
            qInfo().noquote() << _what << QStringLiteral("cuadros: mediana %1 ms, p95 %2, peor %3; %4 de %5 pasan de 16,7 ms")
                                              .arg(sorted.at(sorted.size() / 2)).arg(sorted.at(sorted.size() * 95 / 100))
                                              .arg(sorted.last()).arg(late).arg(frames.size());
            frames.clear();
        };
        // Fotos que se ven y cuántas ya tienen la nitidez que piden.
        const auto shown = [](CorkPage& _page) {
            const QRectF visible = _page.view()->mapToScene(_page.view()->viewport()->rect()).boundingRect();
            const qreal pixels = _page.view()->zoom() * _page.view()->devicePixelRatioF();
            int all = 0, ready = 0, any = 0;
            for (auto item : _page.view()->scene()->items(visible)) {
                if (item->type() != CorkNote::Type) {
                    continue;
                }
                auto note = static_cast<CorkNote*>(item);
                if (note->item().kind != CorkBoard::Kind::Photo) {
                    continue;
                }
                ++all;
                any += note->photoWidth() > 0;
                const int wanted = int(note->paper().width() * pixels * 0.85);
                ready += note->photoWidth() >= qMin(wanted, 4000) * 0.8;
            }
            return std::make_tuple(all, any, ready);
        };
        const auto waitReady = [&](CorkPage& _page, const QString& _what, int _limitMs) {
            clock.start();
            qint64 firstAll = -1;
            while (clock.elapsed() < _limitMs) {
                const qint64 before = clock.elapsed();
                _page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames << clock.elapsed() - before;
                const auto [all, any, ready] = shown(_page);
                if (firstAll < 0 && any == all) {
                    firstAll = clock.elapsed();
                }
                if (ready == all && _page.photosPending() == 0) {
                    break;
                }
            }
            const auto [all, any, ready] = shown(_page);
            qInfo().noquote() << _what << QStringLiteral(": %1 fotos a la vista; todas con algo a los %2 ms, todas nítidas a los %3 ms (%4/%5)")
                                              .arg(all).arg(firstAll).arg(clock.elapsed()).arg(ready).arg(all);
            report("   " + _what);
        };
        {
            CorkPage page;
            page.resize(1440, 900);
            page.show();
            QVERIFY(QTest::qWaitForWindowExposed(&page));
            QVERIFY(page.setProject(p));
            for (int i = 0; i < count; ++i) {
                page.addPhotos({ photos.at(i) }, QPointF((i % columns) * 420, (i / columns) * 340));
            }
            page.view()->scene()->clearSelection();
            page.commit();
            page.zoomToFit();
            waitReady(page, "todo a la vista, primera vez", 60000);
            const QPointF target = page.view()->scene()->itemsBoundingRect().center();
            if (const int rounds = qEnvironmentVariableIntValue("AULA_PELLIZCO_REPETIR"); rounds > 0) {
                qInfo() << "perfil, pid" << QCoreApplication::applicationPid();
                const qreal far = page.view()->zoom();
                for (int r = 0; r < rounds; ++r) {
                    for (int i = 0; i < 60; ++i) {
                        clock.start();
                        page.view()->setZoom(page.view()->zoom() * 1.07, page.view()->mapFromScene(target));
                        page.view()->viewport()->repaint();
                        QCoreApplication::processEvents();
                        frames << clock.elapsed();
                    }
                    for (int i = 0; i < 60; ++i) {
                        clock.start();
                        page.view()->setZoom(page.view()->zoom() / 1.07, page.view()->mapFromScene(target));
                        page.view()->viewport()->repaint();
                        QCoreApplication::processEvents();
                        frames << clock.elapsed();
                    }
                }
                report("pellizcos repetidos");
                page.view()->setZoom(far, page.view()->mapFromScene(target));
            }
            // Acercarse a una zona, como con el pellizco: 60 pasos.
            for (int i = 0; i < 60; ++i) {
                const qint64 before = clock.elapsed();
                clock.start();
                page.view()->setZoom(page.view()->zoom() * 1.07, page.view()->mapFromScene(target));
                page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames << clock.elapsed();
                Q_UNUSED(before);
            }
            report("acercar (pellizco)");
            waitReady(page, "nítidas tras acercar", 30000);
            for (int i = 0; i < 120; ++i) {
                clock.start();
                page.view()->setView(page.view()->mapToScene(page.view()->viewport()->rect().center()) + QPointF(35, 20), page.view()->zoom());
                page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames << clock.elapsed();
            }
            report("recorrer de cerca");
            waitReady(page, "nítidas tras recorrer", 30000);
            int still = 0;
            for (int i = 0; i < 70; ++i) {
                const qreal zoomBefore = page.view()->zoom();
                clock.start();
                page.view()->setZoom(page.view()->zoom() / 1.07, page.view()->viewport()->rect().center());
                if (qFuzzyCompare(page.view()->zoom(), zoomBefore)) {
                    // Llegó al zoom mínimo: lo que sigue ya no es alejarse, es la vista quieta.
                    still = 70 - i;
                    break;
                }
                page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames << clock.elapsed();
                if (qEnvironmentVariableIsSet("AULA_ALEJAR_DETALLE")) {
                    qInfo().noquote() << QString("  px/unidad %1: %2 ms, %3 a la vista")
                                             .arg(page.view()->zoom() * page.view()->devicePixelRatioF(), 0, 'f', 3)
                                             .arg(frames.last())
                                             .arg(page.view()->items(page.view()->viewport()->rect()).size());
                }
            }
            report("alejar");
            for (int i = 0; i < still; ++i) {
                clock.start();
                page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames << clock.elapsed();
            }
            if (still > 0) {
                report("quieta tras alejar (se afina)");
            }
            if (const int rounds = qEnvironmentVariableIntValue("AULA_ALEJAR_REPETIR"); rounds > 0) {
                qInfo() << "perfil, pid" << QCoreApplication::applicationPid();
                const QPointF middle = page.view()->center();
                for (int r = 0; r < rounds; ++r) {
                    for (int i = 0; i < 40; ++i) {
                        clock.start();
                        page.view()->setZoom(page.view()->zoom() * (r % 2 ? 1 / 1.05 : 1.05), page.view()->mapFromScene(middle));
                        page.view()->viewport()->repaint();
                        QCoreApplication::processEvents();
                        frames << clock.elapsed();
                    }
                }
                report("alejar y acercar repetido");
            }
            if (const int rounds = qEnvironmentVariableIntValue("AULA_QUIETO_REPETIR"); rounds > 0) {
                qInfo() << "perfil, pid" << QCoreApplication::applicationPid();
                for (int r = 0; r < rounds; ++r) {
                    clock.start();
                    page.view()->viewport()->repaint();
                    QCoreApplication::processEvents();
                    frames << clock.elapsed();
                }
                report("quieto lejos");
            }
        }
        {
            // Volver a abrir: de la caché.
            CorkPage page;
            page.resize(1440, 900);
            page.show();
            QVERIFY(QTest::qWaitForWindowExposed(&page));
            QVERIFY(page.setProject(p));
            page.zoomToFit();
            waitReady(page, "al volver a abrir", 60000);
        }
    }

    /**
     * Un corcho de nivel 10 (el autor, 23-dic: «debería de aguantar el nivel 10 de carpeta sin sudar»): de todo lo que se
     * puede clavar, revuelto. AULA_CORCHO_DIEZ=<papeles> para medir (900 es el del proyecto de nivel 10); sin ella, 400.
     * AULA_CORCHO_PASO=<nombre> repite un solo movimiento 20 s y dice su pid, para perfilar con `sample`.
     */
    void aLevelTenCork()
    {
        const bool measuring = qEnvironmentVariableIsSet("AULA_CORCHO_DIEZ");
        const int count = measuring ? qEnvironmentVariableIntValue("AULA_CORCHO_DIEZ") : 400;
        const QString only = qEnvironmentVariable("AULA_CORCHO_PASO");
        auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(measuring ? 240 : 60)));
        const QString stamp = QString::number(QDateTime::currentMSecsSinceEpoch());
        QDir(p.path()).mkpath("corcho");
        // 40 fotos distintas de 4000×3000; cada papel, su propio archivo (enlazado, para no llenar el disco).
        const int photoCount = std::max(1, count * 17 / 100), kinds = std::min(photoCount, measuring ? 40 : 6);
        for (int i = 0; i < kinds; ++i) {
            QImage image(4000, 3000, QImage::Format_RGB32);
            QPainter painter(&image);
            painter.fillRect(image.rect(), QColor::fromHsv((i * 37) % 360, 120, 200));
            painter.setPen(QPen(Qt::white, 40));
            for (int k = 0; k < 30; ++k) {
                painter.drawLine(QPoint((k * 137 + i * 11) % 4000, 0), QPoint((k * 71 + i * 29) % 4000, 3000));
            }
            painter.end();
            QVERIFY(image.save(m_root.filePath(QString("diez %1.jpg").arg(i)), "JPG", 85));
        }
        for (int i = 0; i < photoCount; ++i) {
            QVERIFY(QFile::link(m_root.filePath(QString("diez %1.jpg").arg(i % kinds)), p.path() + QString("/corcho/%1-%2.jpg").arg(stamp).arg(i)));
        }
        const QString pdf = m_root.filePath(stamp + ".pdf");
        {
            QPdfWriter writer(pdf);
            QPainter painter(&writer);
            for (int i = 0; i < 12; ++i) {
                i ? void(writer.newPage()) : void();
                painter.drawText(QRect(400, 400, 8000, 8000), Qt::TextWordWrap, QString("Hoja %1 del dossier. ").arg(i).repeated(120));
            }
        }
        const QString pdfFile = p.addPdf(pdf).file;
        QVERIFY(!pdfFile.isEmpty());
        QStringList people;
        for (int i = 0; i < std::min(60, std::max(4, count * 4 / 100)); ++i) {
            const auto one = p.addMemoryEntry("personajes", QString("PERSONA %1").arg(i));
            QVERIFY(p.setMemoryPhoto(one.file, m_root.filePath(QString("diez %1.jpg").arg(i % kinds))));
            people << one.file;
        }
        using Kind = CorkBoard::Kind;
        QRandomGenerator random(10);
        CorkBoard board;
        const auto postIts = CorkBoard::postItColors(), cards = CorkBoard::cardColors();
        const int columns = int(std::ceil(std::sqrt(count * 1.5)));
        int photo = 0;
        for (int i = 0; i < count; ++i) {
            const int turn = i % 100;
            CorkBoard::Item item;
            item.id = CorkBoard::newId();
            item.kind = turn < 42 ? Kind::PostIt : turn < 66 ? Kind::Card : turn < 83 ? Kind::Photo : turn < 92 ? Kind::Page : turn < 96 ? Kind::Credential : Kind::Pin;
            QSizeF size = CorkBoard::defaultSize(item.kind);
            item.pinStyle = CorkBoard::PinStyle(i % 4);
            switch (item.kind) {
            case Kind::PostIt:
                item.color = postIts.at(i % postIts.size()).first;
                item.text = QString("Idea %1: que llegue tarde y nadie le crea lo que vio").arg(i);
                item.font = i % 3 ? QString() : QString("Marker Felt");
                item.spans = { { 0, 4, 1 } };
                break;
            case Kind::Card:
                item.color = cards.at(i % cards.size()).first;
                item.ruling = CorkBoard::Ruling(i % 3);
                item.text = QString("ESCENA %1\nEntra, mira la mesa vacía y se sienta sin quitarse el abrigo.\nNadie habla.").arg(i);
                break;
            case Kind::Photo:
                item.file = QString("corcho/%1-%2.jpg").arg(stamp).arg(photo++ % photoCount);
                size = QSizeF(CorkBoard::inches(5), CorkBoard::inches(3.75));
                item.caption = i % 3 == 0;
                item.text = item.caption ? QString("Locación %1").arg(i) : QString();
                item.link = i % 9 == 0 && item.caption ? QStringLiteral("https://www.youtube.com/watch?v=abcdefghijk") : QString();
                break;
            case Kind::Page:
                item.file = i % 3 ? QStringLiteral("texto.md") : pdfFile;
                item.page = i % 12;
                break;
            case Kind::Credential:
                item.file = people.at(i % people.size());
                break;
            case Kind::Pin:
                item.pinStyle = CorkBoard::PinStyle(i % 3);
                break;
            }
            item.rect = QRectF(QPointF((i % columns) * 380 + random.bounded(120), (i / columns) * 380 + random.bounded(120)), size);
            board.items.append(item);
        }
        const auto threadColors = CorkBoard::threadColors();
        for (int i = 0; i + columns + 1 < count; i += 3) {
            board.threads.append({ board.items.at(i).id, board.items.at(i + (i % 2 ? 1 : columns)).id, threadColors.at(i % threadColors.size()).first });
        }
        QDir(p.path()).mkpath(".aula");
        {
            QFile file(QDir(p.path()).filePath(CorkBoard::kFile));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(board.toJson());
        }

        // Para usarlo después en la app entera: AULA_PROYECTO=<carpeta> build/test_fluidity.
        if (const QString copy = qEnvironmentVariable("AULA_CORCHO_GUARDAR"); !copy.isEmpty()) {
            QCOMPARE(QProcess::execute("/bin/cp", { "-RL", p.path(), copy }), 0);
            return;
        }

        const auto memory = [] {
            task_vm_info_data_t info{};
            mach_msg_type_number_t size = TASK_VM_INFO_COUNT;
            task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&info), &size);
            return qint64(info.phys_footprint >> 20);
        };
        QVector<qreal> frames;
        QElapsedTimer clock;
        QHash<QString, int> late;
        const auto frame = [&](const std::function<void()>& _move, CorkPage& _page) {
            clock.start();
            _move();
            _page.view()->viewport()->repaint();
            QCoreApplication::processEvents();
            frames << clock.nsecsElapsed() / 1e6;
        };
        const auto report = [&](const QString& _what) {
            auto sorted = frames;
            std::sort(sorted.begin(), sorted.end());
            const auto over = [&](qreal _ms) { return int(std::count_if(frames.begin(), frames.end(), [_ms](qreal _f) { return _f > _ms; })); };
            late[_what] = over(16.7);
            qInfo().noquote() << QStringLiteral("%1 mediana %2  p95 %3  peor %4 ms; tarde %5 de %6 (a 120: %7); memoria %8 MB")
                                     .arg(_what, -28).arg(sorted.at(sorted.size() / 2), 5, 'f', 1).arg(sorted.at(sorted.size() * 95 / 100), 5, 'f', 1)
                                     .arg(sorted.last(), 5, 'f', 1).arg(over(16.7)).arg(frames.size()).arg(over(8.3)).arg(memory());
            frames.clear();
        };
        // Hasta que nada queda por llegar ni por afinar.
        const auto settle = [&](CorkPage& _page, const QString& _what) {
            QElapsedTimer wait;
            wait.start();
            int quiet = 0;
            qint64 sharp = 0;
            while (wait.elapsed() < 60000 && quiet < 12) {
                clock.start();
                QTest::qWait(8);
                _page.view()->viewport()->repaint();
                frames << std::max(0.0, clock.nsecsElapsed() / 1e6 - 8);
                const bool busy = _page.photosPending() > 0 || _page.papersPending() > 0;
                quiet = busy ? 0 : quiet + 1;
                sharp = busy ? wait.elapsed() : sharp;
            }
            qInfo().noquote() << QStringLiteral("%1 a la vista %3, todo nítido a los %2 ms").arg(_what, -28).arg(sharp).arg(_page.view()->items(_page.view()->viewport()->rect()).size());
            report(_what);
        };
        for (int round = 0; round < 2; ++round) {
            CorkPage page;
            page.resize(1440, 900);
            clock.start();
            QVERIFY(page.setProject(p));
            page.show();
            page.view()->viewport()->repaint();
            qInfo().noquote() << QStringLiteral("== %1 papeles, %2: abrir %3 ms").arg(count).arg(round ? "al reabrir" : "la primera vez").arg(clock.elapsed());
            QCOMPARE(notes(page).size(), count);
            settle(page, "abrir");
            page.zoomToFit();
            settle(page, "ver todo");
            const auto middle = [&] { return page.view()->viewport()->rect().center(); };
            const auto pinch = [&](qreal _to) {
                const qreal from = page.view()->zoom();
                for (int i = 1; i <= 70; ++i) {
                    frame([&] { page.view()->setZoom(from * std::pow(_to / from, i / 70.0), middle()); }, page);
                }
            };
            const auto walk = [&](const QPointF& _pixels, int _steps) {
                for (int i = 0; i < _steps; ++i) {
                    frame([&] { page.view()->setView(page.view()->center() + _pixels * (i % 60 < 30 ? 1 : -1) / page.view()->zoom(), page.view()->zoom()); }, page);
                }
            };
            if (!only.isEmpty()) {
                qInfo() << "perfil de" << only << "pid" << QCoreApplication::applicationPid();
                const qreal zoom = only.section(':', 1, 1).toDouble();
                page.view()->setView(QPointF(columns * 190, columns * 126), zoom > 0 ? zoom : 0.3);
                settle(page, "antes");
                QElapsedTimer time;
                time.start();
                while (time.elapsed() < 9000) {
                    if (only.startsWith("pasear")) {
                        walk({ 24, 14 }, 60);
                    } else if (only.startsWith("elegir")) {
                        frame([&] { page.selectAll(); }, page);
                        frame([&] { page.view()->scene()->clearSelection(); }, page);
                    } else if (only.startsWith("deshacer")) {
                        frame([&] { page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, page.view()->center(), false); }, page);
                        frame([&] { page.undo(); }, page);
                    } else if (only.startsWith("abrir")) {
                        frame([&] {
                            page.closeProject();
                            page.setProject(p);
                        }, page);
                        for (int i = 0; i < 25; ++i) {
                            frame([] { QTest::qWait(4); }, page);
                        }
                    } else {
                        const qreal home = page.view()->zoom();
                        pinch(1.0);
                        pinch(home);
                    }
                }
                report(only);
                return;
            }
            for (const qreal zoom : { 0.08, 0.15, 0.3, 0.6, 1.0 }) {
                page.view()->setView(QPointF(columns * 190, columns * 126), zoom);
                settle(page, QString("llegar al %1 %").arg(zoom * 100));
                walk({ 24, 14 }, 120);
                report(QString("pasear al %1 %").arg(zoom * 100));
            }
            page.view()->setView(QPointF(columns * 190, columns * 126), 1.0);
            settle(page, "quieto");
            pinch(0.08);
            report("alejar");
            pinch(1.0);
            report("acercar");
            settle(page, "nítido tras acercar");
            pinch(0.25);
            settle(page, "al 25 %");
            for (int i = 0; i < 6; ++i) {
                frame([&] { i % 2 ? page.view()->scene()->clearSelection() : page.selectAll(); }, page);
            }
            report("elegir todo / nada");
            QList<CorkNote*> chosen;
            for (auto item : notes(page)) {
                if (chosen.size() < 100) {
                    chosen << static_cast<CorkNote*>(item);
                    item->setSelected(true);
                }
            }
            for (int i = 0; i < 40; ++i) {
                frame([&] { for (auto one : chosen) { one->moveBy(i < 20 ? 6 : -5, 3); } }, page);
            }
            report("arrastrar 100");
            frame([&] { page.commit(); }, page);
            report("soltarlos");
            for (int i = 0; i < 4; ++i) {
                frame([&] { i % 2 ? page.redo() : page.undo(); }, page);
            }
            report("deshacer y rehacer");
            for (int i = 0; i < 10; ++i) {
                frame([&] { page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, page.view()->center() + QPointF(i * 40, 0), false); }, page);
            }
            report("clavar uno");
            page.view()->setZoom(0.8, middle());
            settle(page, "de cerca");
            page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank, page.view()->center(), true);
            for (const QChar letter : QStringLiteral("que nadie le crea lo que vio")) {
                frame([&] { QTest::keyClick(page.view()->viewport(), Qt::Key(letter.toUpper().unicode()), Qt::NoModifier); }, page);
            }
            report("escribir");
            QTest::keyClick(page.view()->viewport(), Qt::Key_Escape);
            frame([&] { QVERIFY(page.saveNow()); }, page);
            report("guardar");
            for (int i = 0; i < 11; ++i) {
                page.undo(); // lo clavado y lo escrito: la vuelta que sigue abre lo mismo
            }
            while (page.board().items.size() > count) {
                page.undo();
            }
            QVERIFY(page.saveNow());
            QCOMPARE(int(page.board().items.size()), count);
            QCOMPARE(int(page.board().threads.size()), int(board.threads.size()));
        }
    }

    void thousandsOfEverything()
    {
        // Medición larga (no corre en ctest): AULA_CORCHO_MILES=<fotos>. Con ellas, el triple de
        // notas, un hilo por foto y hojas de un guion largo. Mide recorrer, acercar, elegir,
        // arrastrar, deshacer, guardar y volver a abrir, y hace cambios al azar comprobando que
        // el tablero y lo que se ve nunca se separan.
        const int count = qEnvironmentVariableIntValue("AULA_CORCHO_MILES");
        if (count <= 0) {
            QSKIP("AULA_CORCHO_MILES=<fotos> para medir");
        }
        const auto now = [] {
            mach_task_basic_info info{};
            mach_msg_type_number_t size = MACH_TASK_BASIC_INFO_COUNT;
            task_info(mach_task_self(), MACH_TASK_BASIC_INFO, task_info_t(&info), &size);
            return qint64(info.resident_size / (1024 * 1024));
        };
        auto p = project();
        QVERIFY(p.writeDocument("texto.md", longScreenplay(400)));
        QStringList photos;
        for (int i = 0; i < count; ++i) {
            QImage image(4000, 3000, QImage::Format_RGB32);
            QPainter painter(&image);
            QLinearGradient gradient(0, 0, 4000, 3000);
            gradient.setColorAt(0, QColor::fromHsv((i * 37) % 360, 120, 200));
            gradient.setColorAt(1, QColor::fromHsv((i * 37 + 120) % 360, 160, 120));
            painter.fillRect(image.rect(), gradient);
            painter.setPen(QPen(Qt::white, 40));
            painter.drawEllipse(QPoint(2000, 1500), 900 + (i % 7) * 60, 900);
            painter.end();
            const QString path = m_root.filePath(QString("miles %1.jpg").arg(i));
            image.save(path, "JPG", 80);
            photos << path;
        }
        qInfo() << "fotos hechas, memoria" << now() << "MB";
        QElapsedTimer clock;
        int notesAdded = 0, threadsAdded = 0, sheets = 0;
        {
            CorkPage page;
            page.resize(1440, 900);
            page.show();
            QVERIFY(QTest::qWaitForWindowExposed(&page));
            QVERIFY(page.setProject(p));
            const int columns = int(std::ceil(std::sqrt(count * 2.0)));
            clock.start();
            QList<CorkNote*> anchors;
            for (int i = 0; i < count; ++i) {
                page.addPhotos({ photos.at(i) }, QPointF((i % columns) * 420, (i / columns) * 340));
            }
            for (int i = 0; i < count * 3; ++i) {
                auto note = page.addNote(i % 3 ? CorkBoard::Kind::PostIt : CorkBoard::Kind::Card, {},
                                         CorkBoard::Ruling(i % 3),
                                         QPointF((i % columns) * 420 + 210, (i / columns) * 120 + 340 * (count / columns + 2)),
                                         false);
                note->setText(QString("Idea %1 con algo más de texto para que pese").arg(i));
                anchors.append(note);
                ++notesAdded;
            }
            sheets = std::min(300, std::max(10, count / 4));
            const int pages = page.documents()->pageCount("texto.md");
            for (int i = 0; i < sheets; ++i) {
                page.addPage("texto.md", i % pages, QPointF(-1200 - (i % 10) * 640, (i / 10) * 860));
            }
            for (int i = 0; i + 1 < anchors.size() && threadsAdded < count; i += 3) {
                threadsAdded += page.addThread(anchors.at(i), anchors.at(i + 1));
            }
            page.commit();
            QVERIFY(page.saveNow());
            qInfo() << count << "fotos," << notesAdded << "notas," << sheets << "hojas," << threadsAdded
                    << "hilos puestos en" << clock.elapsed() << "ms; memoria" << now() << "MB";
            QCOMPARE(page.board().items.size(), count + notesAdded + sheets);
            QCOMPARE(page.board().threads.size(), threadsAdded);

            QVector<qint64> frames;
            const auto frame = [&](const std::function<void()>& _move) {
                clock.start();
                _move();
                page.view()->viewport()->repaint();
                QCoreApplication::processEvents();
                frames.append(clock.elapsed());
            };
            const auto report = [&](const char* _what) {
                auto sorted = frames;
                std::sort(sorted.begin(), sorted.end());
                qInfo() << _what << "mediana" << sorted.at(sorted.size() / 2) << "ms, p95"
                        << sorted.at(sorted.size() * 95 / 100) << "ms, peor" << sorted.last() << "ms; memoria" << now() << "MB";
                frames.clear();
                return sorted.at(sorted.size() * 95 / 100);
            };
            page.zoomToFit();
            QTest::qWait(2500);
            for (int i = 0; i < 40; ++i) {
                frame([&] { page.view()->setView(page.view()->center() + QPointF(80, 0), page.view()->zoom()); });
            }
            report("recorrer de lejos");
            for (int i = 0; i < 140; ++i) {
                frame([&] { page.view()->setZoom(page.view()->zoom() * 1.03, page.view()->viewport()->rect().center()); });
            }
            const qint64 zoomIn = report("acercar desde todo");
            for (int i = 0; i < 200; ++i) {
                frame([&] { page.view()->setView(page.view()->center() + QPointF(40, 25), page.view()->zoom()); });
            }
            report("recorrer de cerca");
            // Elegir todo y soltar.
            frame([&] { page.selectAll(); });
            frame([&] { page.view()->scene()->clearSelection(); });
            report("elegir todo / nada");
            // Arrastrar 200 elegidos, cuadro por cuadro.
            page.goHome();
            QTest::qWait(700);
            QList<QGraphicsItem*> chosen;
            for (int i = 0; i < 200 && i < anchors.size(); ++i) {
                anchors.at(i)->setSelected(true);
                chosen.append(anchors.at(i));
            }
            const int dragFrames = qEnvironmentVariableIsSet("AULA_CORCHO_PERFIL") ? 600 : 60;
            if (dragFrames > 60) {
                qInfo() << "arrastrando, pid" << QCoreApplication::applicationPid();
            }
            for (int i = 0; i < dragFrames; ++i) {
                frame([&] {
                    for (auto item : chosen) {
                        item->moveBy(i % 120 < 60 ? 4 : -4, 2);
                    }
                });
            }
            const qint64 drag = report("arrastrar 200 elegidos");
            clock.start();
            page.commit();
            qInfo() << "anotar el paso del arrastre" << clock.elapsed() << "ms";
            clock.start();
            page.undo();
            QCoreApplication::processEvents();
            qInfo() << "deshacer el arrastre" << clock.elapsed() << "ms";
            QCOMPARE(page.board().items.size(), count + notesAdded + sheets);
            clock.start();
            page.redo();
            QCoreApplication::processEvents();
            qInfo() << "rehacer" << clock.elapsed() << "ms";
            clock.start();
            QVERIFY(page.saveNow());
            qInfo() << "guardar" << clock.elapsed() << "ms," << QFileInfo(p.path() + "/.aula/corcho.json").size() / 1024 << "KB";

            // Cambios al azar: poner, mover, quitar, hilos, deshacer y rehacer.
            QRandomGenerator random(20261221);
            QVector<qint64> ops;
            for (int step = 0; step < 400; ++step) {
                auto items = notes(page);
                clock.start();
                switch (random.bounded(7)) {
                case 0:
                    page.addNote(CorkBoard::Kind::PostIt, {}, CorkBoard::Ruling::Blank,
                                 QPointF(random.bounded(20000), random.bounded(20000)), false);
                    break;
                case 1:
                    if (!items.isEmpty()) {
                        items.at(random.bounded(items.size()))->moveBy(random.bounded(300) - 150, random.bounded(300) - 150);
                        page.commit();
                    }
                    break;
                case 2:
                    if (!items.isEmpty()) {
                        page.view()->scene()->clearSelection();
                        items.at(random.bounded(items.size()))->setSelected(true);
                        page.cut();
                    }
                    break;
                case 3:
                    if (items.size() > 2) {
                        page.addThread(static_cast<CorkNote*>(items.at(random.bounded(items.size()))),
                                       static_cast<CorkNote*>(items.at(random.bounded(items.size()))));
                    }
                    break;
                case 4:
                    page.undo();
                    break;
                case 5:
                    page.redo();
                    break;
                default:
                    page.view()->setZoom(0.05 + random.bounded(1.5), page.view()->viewport()->rect().center());
                    page.view()->viewport()->repaint();
                    break;
                }
                QCoreApplication::processEvents();
                ops.append(clock.elapsed());
                if (step % 50 == 49) {
                    // Lo que se ve y el tablero nunca se separan.
                    const auto board = page.board();
                    QCOMPARE(int(notes(page).size()), int(board.items.size()));
                    int shownThreads = 0;
                    for (auto item : page.view()->scene()->items()) {
                        shownThreads += item->type() == QGraphicsItem::UserType + 2;
                    }
                    QCOMPARE(shownThreads, int(board.threads.size()));
                }
            }
            std::sort(ops.begin(), ops.end());
            qInfo() << "400 cambios al azar: mediana" << ops.at(ops.size() / 2) << "ms, p95" << ops.at(ops.size() * 95 / 100)
                    << "ms, peor" << ops.last() << "ms";
            QVERIFY(page.saveNow());
            notesAdded = page.board().items.size();
            threadsAdded = page.board().threads.size();
            QVERIFY2(zoomIn < 60, qPrintable(QString("acercar p95 %1 ms").arg(zoomIn)));
            QVERIFY2(drag < 60, qPrintable(QString("arrastrar p95 %1 ms").arg(drag)));
        }
        // Volver a abrir: lo mismo, y pronto.
        clock.start();
        CorkPage again;
        again.resize(1440, 900);
        again.show();
        QVERIFY(again.setProject(p));
        QCoreApplication::processEvents();
        qInfo() << "volver a abrir" << clock.elapsed() << "ms; memoria" << now() << "MB";
        QCOMPARE(int(again.board().items.size()), notesAdded);
        QCOMPARE(int(again.board().threads.size()), threadsAdded);
        QCOMPARE(int(notes(again).size()), notesAdded);
    }

    void zoomStaysSmoothWithManyItems()
    {
        const auto p = project();
        // Fotos grandes de verdad (de cámara): decodificarlas es lo que cuesta.
        QStringList photos;
        for (int i = 0; i < 6; ++i) {
            QImage image(4000, 3000, QImage::Format_RGB32);
            QPainter painter(&image);
            QLinearGradient gradient(0, 0, 4000, 3000);
            gradient.setColorAt(0, QColor::fromHsv(i * 50, 120, 200));
            gradient.setColorAt(1, QColor::fromHsv(i * 50 + 120, 160, 120));
            painter.fillRect(image.rect(), gradient);
            for (int k = 0; k < 400; ++k) {
                painter.setPen(QPen(QColor::fromHsv((k * 37) % 360, 200, 220), 6));
                painter.drawLine(QPoint((k * 97) % 4000, (k * 53) % 3000), QPoint((k * 61) % 4000, (k * 89) % 3000));
            }
            painter.end();
            const QString path = m_root.filePath(QString("grande %1.jpg").arg(i));
            image.save(path, "JPG", 92);
            photos << path;
        }
        CorkPage page;
        page.resize(1440, 900);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QVERIFY(page.setProject(p));
        for (int i = 0; i < 120; ++i) {
            const auto kind = i % 3 == 0 ? CorkBoard::Kind::Card : CorkBoard::Kind::PostIt;
            auto note = page.addNote(kind, kind == CorkBoard::Kind::Card ? QColor() : CorkBoard::postItColors().at(i % 6).first,
                                     CorkBoard::Ruling(i % 3), QPointF((i % 12) * 240 - 1400, (i / 12) * 240 - 1200), false);
            note->setText(QString("Idea %1: alguien abre una puerta que no debía").arg(i));
        }
        page.addPhotos(photos, QPointF(-300, -300));
        page.commit();
        page.view()->setView(QPointF(0, 0), 0.6);
        QTest::qWait(300);
        QElapsedTimer clock;
        QVector<qint64> frames;
        QVector<qint64> paints;
        const auto frame = [&](qreal factor) {
            clock.start();
            page.view()->setZoom(page.view()->zoom() * factor, page.view()->viewport()->rect().center());
            page.view()->viewport()->repaint();
            paints.append(clock.nsecsElapsed() / 1000);
            QCoreApplication::processEvents();
            frames.append(clock.elapsed());
        };
        for (int i = 0; i < 40; ++i) frame(1.04);
        for (int i = 0; i < 70; ++i) frame(1 / 1.04);
        for (int i = 0; i < 30; ++i) frame(1.04);
        QTest::qWait(400); // se asienta: aquí sí se cargan las fotos a su tamaño
        for (int i = 0; i < 20; ++i) frame(1.03);
        auto sorted = frames;
        std::sort(sorted.begin(), sorted.end());
        const qint64 worst = sorted.last();
        const qint64 median = sorted.at(sorted.size() / 2);
        if (qEnvironmentVariableIsSet("AULA_CORCHO_MEDIR")) {
            auto p = paints;
            std::sort(p.begin(), p.end());
            qInfo() << "solo pintar: mediana" << p.at(p.size() / 2) << "µs, peor" << p.last() << "µs";
            qInfo() << "cuadros" << frames.size() << "mediana" << median << "ms, p95"
                    << sorted.at(sorted.size() * 95 / 100) << "ms, peor" << worst << "ms";
        }
        // Medido el 20-dic en la Mac del autor: antes de las imágenes por papel y de leer las fotos
        // en otro hilo, mediana 35 ms y cuadros de 270 a 410 ms (se trababa); después, mediana
        // 14 ms (pintar, 10 ms) y el peor, ~31 ms. Estos límites cuidan que no se vuelva atrás.
        QVERIFY2(median <= 20, qPrintable(QString("mediana %1 ms").arg(median)));
        QVERIFY2(worst <= 60, qPrintable(QString("peor cuadro %1 ms").arg(worst)));
    }
};

QTEST_MAIN(TestCork)
#include "test_cork.moc"

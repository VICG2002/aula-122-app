#include "app/preferences.h"
#include "editor/cork_documents.h"
#include "editor/cork_items.h"
#include "editor/cork_page.h"
#include "editor/marker.h"
#include "editor/page_editor.h"
#include "editor/page_view.h"
#include "editor/pdf_pages.h"
#include "storage/marks.h"
#include "storage/project_folder.h"
#include "theme/theme.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QJsonObject>
#include <QPainter>
#include <QPdfWriter>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>
#include <QtTest>

using Manuscript::Kind;

/**
 * Los PDF del proyecto y el marcatextos (el autor, 22-dic): el PDF entra como copia y nunca cambia, se ve como un documento
 * más y en el corcho, y lo subrayado se quita y se pone con ⌘Z desde cualquiera de los dos lados.
 * Con AULA_CAPTURA_PDF=<carpeta> deja capturas; con AULA_PDF=<archivo> prueba uno de verdad.
 */
class TestPdf : public QObject
{
    Q_OBJECT

    QTemporaryDir m_root;
    int m_count = 0;
    static constexpr auto kLine = "La casa de Violeta estaba vacia desde el martes.";

    ProjectFolder project()
    {
        QString error;
        auto p = ProjectFolder::create(m_root.filePath(QString("p%1").arg(++m_count)), QString("Prueba %1").arg(m_count),
                                       Kind::Screenplay, &error);
        p.writeDocument("texto.md", "INT. CASA - NOCHE\n\nRolán dibuja una casa vacía.\n\nROLÁN\nHola.\n");
        return p;
    }
    /** Tres páginas de texto; la segunda, apaisada. */
    QString sample(const QString& _name = "Contrato de locacion.pdf")
    {
        const QString path = m_root.filePath(_name);
        QPdfWriter writer(path);
        writer.setPageSize(QPageSize(QPageSize::Letter));
        writer.setPageMargins(QMarginsF());
        writer.setResolution(72);
        QPainter painter(&writer);
        QFont font("Helvetica");
        font.setPixelSize(14);
        for (int page = 0; page < 3; ++page) {
            if (page > 0) {
                writer.setPageOrientation(page == 1 ? QPageLayout::Landscape : QPageLayout::Portrait);
                writer.newPage();
            }
            painter.setFont(font);
            for (int line = 0; line < 12; ++line) {
                painter.drawText(QPointF(72, 100 + line * 24), kLine);
            }
            painter.drawText(QPointF(72, 420), QString("Pagina numero %1").arg(page + 1));
        }
        painter.end();
        return path;
    }
    static QByteArray bytes(const QString& _path)
    {
        QFile file(_path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static PageView* sheetView(PageEditor& _e)
    {
        for (auto view : _e.findChildren<PageView*>()) {
            if (!view->parentWidget()->inherits("ComparePane")) {
                return view;
            }
        }
        return nullptr;
    }
    static void drag(PageView* _view, int _page, const QPointF& _from, const QPointF& _to)
    {
        const auto at = [&](const QPointF& _p) { return _view->mapFromScene(_view->sheetRect(_page).topLeft() + _p); };
        QTest::mousePress(_view->viewport(), Qt::LeftButton, {}, at(_from));
        const QPoint middle = (at(_from) + at(_to)) / 2;
        for (const QPoint& p : { middle, at(_to) }) {
            QMouseEvent move(QEvent::MouseMove, p, _view->viewport()->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(_view->viewport(), &move);
        }
        QTest::mouseRelease(_view->viewport(), Qt::LeftButton, {}, at(_to));
    }
    static void dragOnCork(CorkPage* _cork, CorkNote* _sheet, const QPointF& _from, const QPointF& _to)
    {
        auto port = _cork->view()->viewport();
        const QSizeF size = _cork->documents()->pageSize(_sheet->item().file, _sheet->documentPage());
        const auto at = [&](const QPointF& _p) {
            const QRectF r = _sheet->paper();
            return _cork->view()->mapFromScene(_sheet->mapToScene(
                r.topLeft() + QPointF(_p.x() / size.width() * r.width(), _p.y() / size.height() * r.height())));
        };
        QTest::mousePress(port, Qt::LeftButton, {}, at(_from));
        for (const QPoint& p : { (at(_from) + at(_to)) / 2, at(_to) }) {
            QMouseEvent move(QEvent::MouseMove, p, port->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(port, &move);
        }
        QTest::mouseRelease(port, Qt::LeftButton, {}, at(_to));
    }
    static int count(const QImage& _image, const std::function<bool(QColor)>& _is)
    {
        int found = 0;
        for (int y = 0; y < _image.height(); ++y) {
            for (int x = 0; x < _image.width(); ++x) {
                found += _is(_image.pixelColor(x, y));
            }
        }
        return found;
    }
    static bool yellow(const QColor& _c) { return _c.red() > 200 && _c.green() > 190 && _c.blue() < 140; }
    static void capture(QWidget* _widget, const QString& _name)
    {
        if (const QString folder = qEnvironmentVariable("AULA_CAPTURA_PDF"); !folder.isEmpty()) {
            QDir().mkpath(folder);
            QTest::qWait(700); // que la barra termine de acomodarse
            _widget->grab().save(QDir(folder).filePath(_name + ".png"));
        }
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("PruebaAula");
        QCoreApplication::setApplicationName("PruebaPdf");
        QSettings().clear();
        QSettings().setValue("proyectos/ubicacion", m_root.filePath("vacia"));
        QSettings().setValue("revision/ortografia", false);
        Preferences::setBackupsFolder(m_root.filePath("copias"));
        qputenv("AULA_ESTADO", m_root.filePath("estado.json").toUtf8());
        Theme::loadFonts();
        qApp->setStyleSheet(Theme::styleSheet());
    }
    void cleanup() { Marker::instance()->setOn(false); }

    /** Entra como copia, se cambia de nombre y se quita como los demás; nunca se escribe en él. */
    void aPdfIsAnotherDocument()
    {
        const auto p = project();
        const QString source = sample();
        const QByteArray original = bytes(source);
        QString error;
        const auto added = p.addPdf(source, &error);
        QVERIFY2(!added.file.isEmpty(), qPrintable(error));
        QCOMPARE(added.title, QString("Contrato de locacion"));
        QCOMPARE(p.findDocument(added.file).kind, Kind::Pdf);
        QCOMPARE(p.mainDocument().file, QString("texto.md")); // el principal sigue siendo el guion
        QCOMPARE(bytes(p.documentPath(added.file)), original);
        QVERIFY(!p.writeDocument(added.file, "nada"));
        QCOMPARE(bytes(p.documentPath(added.file)), original);
        // El mismo otra vez: otro archivo, no encima.
        const auto again = p.addPdf(source);
        QVERIFY(!again.file.isEmpty() && again.file != added.file);
        // Lo que no es un PDF no entra.
        QFile fake(m_root.filePath("falso.pdf"));
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.write("hola");
        fake.close();
        QVERIFY(p.addPdf(fake.fileName(), &error).file.isEmpty());
        QVERIFY(!error.isEmpty());
        // Quitarlo lo manda a la papelera del proyecto; el del autor sigue en su lugar.
        QVERIFY(p.removeDocument(again.file));
        QVERIFY(!QFile::exists(p.documentPath(again.file)));
        QVERIFY(!QDir(p.path() + "/_papelera").entryList({ "*.pdf" }).isEmpty());
        QCOMPARE(bytes(source), original);
    }

    /** El icono y el puntero, en grande, para revisarlos a ojo. */
    void theMarkerLooksLikeOne()
    {
        QImage board(720, 200, QImage::Format_RGB32);
        board.fill(QColor("#4a5570"));
        QPainter painter(&board);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        Marker::instance()->setColor(Marker::inks().first().color);
        const QPixmap off = Marker::icon(Qt::white, false, 20).pixmap(20, 20), on = Marker::icon(Qt::white, true, 20).pixmap(20, 20);
        painter.drawPixmap(20, 90, 20, 20, off);
        painter.drawPixmap(60, 90, 20, 20, on);
        painter.drawPixmap(110, 20, 160, 160, off);
        painter.drawPixmap(300, 20, 160, 160, on);
        painter.fillRect(480, 0, 240, 200, QColor("#fdfbd4"));
        const QCursor cursor = Marker::instance()->cursor();
        painter.drawPixmap(490, 90, 28, 28, cursor.pixmap());
        painter.drawPixmap(540, 20, 160, 160, cursor.pixmap());
        painter.end();
        QVERIFY(on.toImage() != off.toImage());
        // La punta del puntero es la que marca: ahí hay tinta.
        const QImage look = cursor.pixmap().toImage();
        const QPoint hot = cursor.hotSpot() * look.devicePixelRatio();
        QVERIFY(look.pixelColor(hot).alpha() > 100);
        if (const QString folder = qEnvironmentVariable("AULA_CAPTURA_PDF"); !folder.isEmpty()) {
            board.save(QDir(folder).filePath("marcatextos.png"));
        }
    }

    void marksJoinCutAndTravel()
    {
        const auto p = project();
        auto all = Marks::of(p.path());
        const auto shape = [](int _page, int _start, int _length) {
            Mark m;
            m.page = _page;
            m.start = _start;
            m.length = _length;
            m.strokes = { QRectF(_start, 0, _length, 10) };
            return m;
        };
        const auto stroke = [&](int _from, int _to, const QString& _color) {
            Mark m = shape(0, _from, _to - _from);
            m.color = _color;
            return all->paint("a.pdf", m, shape);
        };
        const auto spans = [&] {
            QStringList out;
            auto marks = all->marks("a.pdf");
            std::sort(marks.begin(), marks.end(), [](const Mark& _a, const Mark& _b) { return _a.start < _b.start; });
            for (const Mark& m : marks) {
                out << QString("%1-%2%3").arg(m.start).arg(m.end()).arg(m.color.at(1));
            }
            return out.join(' ');
        };
        stroke(10, 20, "#a");
        stroke(18, 30, "#a");
        QCOMPARE(spans(), QString("10-30a")); // juntas, una sola
        stroke(15, 20, "#b");
        QCOMPARE(spans(), QString("10-15a 15-20b 20-30a")); // otro color la corta
        stroke(22, 25, "#a");
        QCOMPARE(spans(), QString("10-15a 15-20b 20-22a 25-30a")); // el mismo encima lo quita
        QVERIFY(all->undo("a.pdf"));
        QVERIFY(all->undo("a.pdf"));
        QCOMPARE(spans(), QString("10-30a"));
        QVERIFY(all->redo("a.pdf"));
        QCOMPARE(spans(), QString("10-15a 15-20b 20-30a"));
        while (all->undo("a.pdf")) { }
        QVERIFY(all->marks("a.pdf").isEmpty());
        while (all->redo("a.pdf")) { }
        const QString last = spans();
        Marks::drop(p.path());
        all = Marks::of(p.path());
        QCOMPARE(spans(), last); // reabierto, igual
    }

    void marksNeverStepOnOthers()
    {
        const auto p = project();
        auto all = Marks::of(p.path());
        const auto shape = [](int, int, int) { return Mark(); };
        const auto put = [&](int _start) {
            Mark m;
            m.start = _start;
            m.length = 5;
            m.color = "#fff04d";
            m.strokes = { QRectF(_start, 0, 5, 5) };
            all->paint("a.pdf", m, shape);
        };
        put(0);
        // Otra Mac agrega una marca al mismo archivo y algo que Aula no conoce.
        const QString path = p.path() + "/" + Marks::kFile;
        auto root = QJsonDocument::fromJson(bytes(path)).object();
        auto files = root["archivos"].toObject();
        auto list = files["a.pdf"].toArray();
        list.append(QJsonObject{ { "id", "ajena" }, { "color", "#fff04d" }, { "pagina", 2 }, { "inicio", 1 }, { "largo", 3 }, { "texto", "x" } });
        files["a.pdf"] = list;
        root["archivos"] = files;
        root["otra"] = "cosa";
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(root).toJson());
        file.close();
        put(50);
        root = QJsonDocument::fromJson(bytes(path)).object();
        QCOMPARE(root["archivos"].toObject()["a.pdf"].toArray().size(), 3);
        QCOMPARE(root["otra"].toString(), QString("cosa"));
        // Dañado: no se pisa, y lo de aquí no se suelta.
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{ roto");
        file.close();
        QSignalSpy failed(all, &Marks::failed);
        put(80);
        QVERIFY(!failed.isEmpty());
        QCOMPARE(bytes(path), QByteArray("{ roto"));
        QCOMPARE(all->marks("a.pdf").size(), 4);
        QVERIFY(QFile::remove(path));
        QVERIFY(all->save());
        QCOMPARE(QJsonDocument::fromJson(bytes(path)).object()["archivos"].toObject()["a.pdf"].toArray().size(), 4);
    }

    /** Se ve entre los documentos, no se edita, se busca en él, se elige texto y se subraya. */
    void readingAndHighlightingAPdf()
    {
        const auto p = project();
        PageEditor e;
        e.resize(1300, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        const auto added = e.importPdf({ sample() });
        QCOMPARE(added.size(), 1);
        const QString file = added.first();
        const QByteArray before = bytes(p.documentPath(file));
        auto view = sheetView(e);
        QVERIFY(view->isPdf());
        QCOMPARE(view->layoutPageCount(), 3);
        QVERIFY(view->sheetRect(1).width() > view->sheetRect(1).height()); // la apaisada, apaisada
        QTRY_VERIFY(!view->pdf()->ready(0, 100).isNull());
        QTest::qWait(200);
        capture(&e, "hoja");
        // Teclear no hace nada.
        QTest::keyClicks(view->viewport(), "hola");
        QVERIFY(e.saveAll());
        QCOMPARE(bytes(p.documentPath(file)), before);
        // Buscar.
        QTRY_VERIFY(view->pdf()->textIsReady());
        QCOMPARE(view->findInPdf("violeta", false, false).second, 36);
        view->findInPdf({}, false, false);
        // Sin marcatextos, arrastrar elige texto.
        view->showPage(0);
        drag(view, 0, QPointF(74, 96), QPointF(300, 96));
        QVERIFY2(view->pickedText().startsWith("La casa de"), qPrintable(view->pickedText()));
        QVERIFY(Marks::of(p.path())->marks(file).isEmpty());
        // Con él, subraya; el color sale en la hoja y el PDF no cambia.
        auto button = view->findChild<QToolButton*>("marcatextos");
        QVERIFY(button && !button->isHidden());
        button->click();
        QVERIFY(Marker::instance()->isOn());
        Marker::instance()->setColor(Marker::inks().first().color);
        const int clean = count(view->grab().toImage(), yellow);
        drag(view, 0, QPointF(74, 96), QPointF(300, 96));
        auto marks = Marks::of(p.path())->marks(file);
        QCOMPARE(marks.size(), 1);
        QVERIFY(marks.first().text.startsWith("La casa de"));
        QVERIFY(count(view->grab().toImage(), yellow) > clean + 500);
        capture(&e, "hoja-subrayada");
        e.undo();
        QVERIFY(Marks::of(p.path())->marks(file).isEmpty());
        e.redo();
        QCOMPARE(Marks::of(p.path())->marks(file).size(), 1);
        QCOMPARE(bytes(p.documentPath(file)), before);
        QTest::keyClick(view->viewport(), Qt::Key_Escape);
        QVERIFY(!Marker::instance()->isOn());
        // De vuelta al guion se escribe como siempre.
        QVERIFY(e.openDocument("texto.md"));
        QVERIFY(!view->isPdf());
        QVERIFY(view->writer()->isVisible());
        QTest::keyClicks(view->viewport(), "Z");
        QVERIFY(view->writer()->document()->toPlainText().contains('Z'));
    }

    /** En los demás documentos, solo si se elige en Ajustes; no cambia el .md y va con ⌘Z y con lo que se escribe. */
    void highlightingAScreenplay()
    {
        const auto p = project();
        Preferences::setFlag(Preferences::Flag::Marker, true);
        PageEditor e;
        e.resize(1300, 900);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        const QByteArray before = bytes(p.documentPath("texto.md"));
        auto writer = sheetView(e)->writer();
        const int at = writer->document()->toPlainText().indexOf("dibuja");
        writer->highlight(at, at + 6, 1);
        QCOMPARE(writer->marks().size(), 1);
        QCOMPARE(writer->marks().first().text, QString("dibuja"));
        QVERIFY(e.saveAll());
        QCOMPARE(bytes(p.documentPath("texto.md")), before);
        QCOMPARE(Marks::of(p.path())->marks("texto.md").size(), 1);
        e.undo();
        QVERIFY(writer->marks().isEmpty());
        e.redo();
        QCOMPARE(writer->marks().size(), 1);
        // Escribir antes la recorre; reabierta, sigue sobre su palabra.
        QTextCursor c(writer->document());
        c.setPosition(at);
        c.insertText("ya ");
        QVERIFY(e.saveAll());
        QVERIFY(e.openDocument("portada.md"));
        QVERIFY(e.openDocument("texto.md"));
        writer = sheetView(e)->writer();
        QCOMPARE(writer->marks().size(), 1);
        QCOMPARE(writer->marks().first().text, QString("dibuja"));
        capture(&e, "guion-subrayado");
        Preferences::setFlag(Preferences::Flag::Marker, false);
    }

    /** Clavado en el corcho: su papel y su medida, subrayarlo ahí y ⌘Z desde los dos lados. */
    void aPdfOnTheCork()
    {
        const auto p = project();
        PageEditor e;
        e.resize(1500, 1000);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        const QString file = e.importPdf({ sample() }, false).first();
        e.showCork();
        auto cork = e.findChild<CorkPage*>();
        QVERIFY(cork && cork->isVisible());
        auto button = cork->findChild<QToolButton*>("marcatextos");
        QVERIFY(button->isHidden()); // sin hojas que subrayar no estorba
        auto sheet = cork->addPage(file, 0, QPointF(0, 0));
        QVERIFY(sheet);
        QTRY_VERIFY(!button->isHidden());
        // Es de la hoja: con un hilo, un post-it o nada elegido no sale (el autor, 22-dic).
        auto idea = cork->addNote(CorkBoard::Kind::PostIt);
        idea->setPos(900, 0);
        QVERIFY(cork->addThread(sheet, idea));
        for (auto item : cork->view()->scene()->items()) {
            if (item->type() == CorkThread::Type || item == idea) {
                cork->view()->scene()->clearSelection();
                item->setSelected(true);
                QTRY_VERIFY(button->isHidden());
                Marker::instance()->setOn(true); // y si se traía en la mano, se deja
                QTRY_VERIFY(!Marker::instance()->isOn() && button->isHidden());
            }
        }
        cork->view()->scene()->clearSelection();
        QTRY_VERIFY(button->isHidden());
        cork->undo();
        cork->undo();
        cork->view()->scene()->clearSelection();
        sheet->setSelected(true);
        QTRY_VERIFY(!button->isHidden());
        QVERIFY(qAbs(sheet->size().width() - CorkBoard::inches(8.5)) < 1);
        cork->view()->setZoomCentered(1);
        cork->view()->centerOn(sheet->mapToScene(sheet->paper().center() - QPointF(0, 120)));
        QTRY_VERIFY(sheet->documentImageWidth() > 0 && !sheet->documentStale());
        const QImage blank = sheet->documentImage();
        QCOMPARE(blank.pixelColor(3, 3), QColor(Qt::white));
        QVERIFY(count(blank, [](QColor _c) { return _c.lightness() < 100; }) > 200);
        // La apaisada cambia de forma.
        sheet->setDocumentPage(1);
        QVERIFY(sheet->size().height() < sheet->size().width());
        sheet->setDocumentPage(0);
        QVERIFY(sheet->size().height() > sheet->size().width());
        cork->commit();
        // Subrayar sobre la hoja clavada: no la mueve.
        const QPointF where = sheet->pos();
        const CorkBoard was = cork->board();
        button->click();
        QTRY_VERIFY(!cork->findChild<QToolButton*>("tintaMarcatextos")->isHidden());
        dragOnCork(cork, sheet, QPointF(200, 144), QPointF(330, 144));
        QCOMPARE(sheet->pos(), where);
        auto all = Marks::of(p.path());
        QCOMPARE(all->marks(file).size(), 1);
        QVERIFY(QString(kLine).contains(all->marks(file).first().text.trimmed()));
        QTRY_VERIFY(count(sheet->documentImage(), yellow) > 200);
        capture(&e, "corcho-subrayado");
        // Mover, y deshacer las dos cosas en su orden.
        Marker::instance()->setOn(false);
        sheet->setPos(where + QPointF(100, 0));
        cork->commit();
        e.undo();
        QCOMPARE(cork->board().items.first().rect.topLeft(), was.items.first().rect.topLeft());
        QCOMPARE(all->marks(file).size(), 1);
        e.undo();
        QVERIFY(all->marks(file).isEmpty());
        QTRY_VERIFY(count(sheet->documentImage(), yellow) == 0);
        e.redo();
        QCOMPARE(all->marks(file).size(), 1);
        // En la hoja grande se ve lo mismo; deshecho ahí, el corcho no repite el paso.
        QVERIFY(e.openDocument(file));
        e.undo();
        QVERIFY(all->marks(file).isEmpty());
        e.showCork();
        QTRY_VERIFY(count(sheet->documentImage(), yellow) == 0);
        e.undo(); // el de subrayar ya no cuenta: deshace el anterior
        QVERIFY(all->marks(file).isEmpty());
        // Doble clic: se abre encima, sin poder escribir, y se subraya ahí también.
        e.redo();
        sheet = nullptr;
        for (auto item : cork->view()->scene()->items()) {
            if (item->type() == CorkNote::Type) {
                sheet = static_cast<CorkNote*>(item);
            }
        }
        QVERIFY(sheet);
        const int marked = int(all->marks(file).size());
        cork->editDocument(sheet);
        QVERIFY(cork->documentView() && cork->documentView()->isPdf());
        QTest::qWait(700);
        capture(&e, "corcho-abierto");
        Marker::instance()->setOn(true);
        drag(cork->documentView(), 0, QPointF(74, 168), QPointF(200, 168));
        QCOMPARE(all->marks(file).size(), marked + 1);
        e.undo();
        QCOMPARE(all->marks(file).size(), marked);
        QVERIFY(cork->closeDocument());
        QTest::qWait(600);
        // El menú de hojas.
        cork->setCurrentDocument(file);
        cork->setDrawerOpen(true);
        QTest::qWait(700);
        QCOMPARE(cork->drawerDocument(), file);
        const auto thumbs = cork->drawer()->findChildren<QLabel*>("paginaCajon");
        QCOMPARE(thumbs.size(), 3);
        for (auto thumb : thumbs) {
            QTRY_VERIFY(!thumb->pixmap().isNull());
        }
        QVERIFY(thumbs.at(1)->height() < thumbs.at(1)->width());
        QVERIFY(count(thumbs.at(0)->pixmap().toImage(), [](QColor _c) { return _c.lightness() < 150; }) > 50);
        capture(&e, "corcho-hojas");
        QVERIFY(e.saveAll());
    }

    /** Una hoja del guion clavada también se subraya si se eligió en Ajustes, y le llega al guion. */
    void aScreenplaySheetOnTheCork()
    {
        const auto p = project();
        PageEditor e;
        e.resize(1500, 1000);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        const QByteArray before = bytes(p.documentPath("texto.md"));
        e.showCork();
        auto cork = e.findChild<CorkPage*>();
        auto sheet = cork->addPage("texto.md", 0, QPointF(0, 0));
        cork->view()->setZoomCentered(1);
        cork->view()->centerOn(sheet->mapToScene(sheet->paper().center() - QPointF(0, 120)));
        QTest::qWait(150);
        QVERIFY(!sheet->takesMarker());
        QVERIFY(cork->findChild<QToolButton*>("marcatextos")->isHidden());
        Preferences::setFlag(Preferences::Flag::Marker, true);
        e.applyPreferences();
        QTRY_VERIFY(!cork->findChild<QToolButton*>("marcatextos")->isHidden());
        Marker::instance()->setOn(true);
        // El primer renglón de acción.
        dragOnCork(cork, sheet, QPointF(110, 102), QPointF(300, 102));
        auto all = Marks::of(p.path());
        QCOMPARE(all->marks("texto.md").size(), 1);
        QTRY_VERIFY(count(sheet->documentImage(), [](QColor _c) { return _c.alpha() > 60 && yellow(_c); }) > 100);
        capture(&e, "corcho-guion");
        QVERIFY(e.openDocument("texto.md"));
        QCOMPARE(sheetView(e)->writer()->marks().size(), 1);
        e.showCork();
        e.undo();
        QVERIFY(all->marks("texto.md").isEmpty());
        QVERIFY(sheetView(e)->writer()->marks().isEmpty());
        e.redo();
        QCOMPARE(all->marks("texto.md").size(), 1);
        QVERIFY(e.saveAll());
        QCOMPARE(bytes(p.documentPath("texto.md")), before);
        QCOMPARE(all->marks("texto.md").size(), 1);
        Preferences::setFlag(Preferences::Flag::Marker, false);
    }

    /** Un PDF de verdad: se abre, se recorre y se subraya sin trabarse. */
    void aRealPdfStaysSmooth()
    {
        const QString path = qEnvironmentVariable("AULA_PDF");
        if (path.isEmpty()) {
            QSKIP("AULA_PDF=<archivo> para probar uno de verdad");
        }
        const auto p = project();
        PageEditor e;
        e.resize(1400, 1000);
        e.show();
        QVERIFY(QTest::qWaitForWindowExposed(&e));
        QVERIFY(e.open(p));
        QElapsedTimer clock;
        clock.start();
        const auto added = e.importPdf({ path });
        qInfo() << "abrir" << clock.restart() << "ms";
        QCOMPARE(added.size(), 1);
        auto view = sheetView(e);
        QTRY_VERIFY(!view->pdf()->ready(0, 100).isNull());
        qInfo() << "primera hoja" << clock.elapsed() << "ms," << view->layoutPageCount() << "hojas";
        QList<qint64> frames;
        for (int i = 0; i < 120; ++i) {
            view->verticalScrollBar()->setValue(view->verticalScrollBar()->value() + 90);
            clock.restart();
            view->viewport()->repaint();
            frames << clock.elapsed();
            QTest::qWait(8);
        }
        std::sort(frames.begin(), frames.end());
        qInfo() << "recorrer: mediana" << frames.at(60) << "p95" << frames.at(114) << "peor" << frames.last();
        QVERIFY(frames.at(114) <= 16);
        capture(&e, "de-verdad");
    }
};

QTEST_MAIN(TestPdf)
#include "test_pdf.moc"

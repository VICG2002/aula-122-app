#include "storage/cloud.h"
#include "document/work_time.h"
#include "board/board_view.h"
#include "board/board_texture.h"
#include "theme/sketches.h"
#include "theme/textures.h"
#include "theme/app_style.h"
#include <QFileInfo>
#include <QSemaphore>
#include <QDir>
#include <QThreadPool>
#include <QStandardPaths>
#include <QCryptographicHash>
#include <QBackingStore>
#include <qpa/qplatformbackingstore.h>
#include <QClipboard>
#include "editor/emphasis.h"
#include "editor/links.h"
#include <QDesktopServices>
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QFile>
#include <QElapsedTimer>
#include <QSettings>
// Escribe en el editor como lo haría una persona (teclas sintéticas) y revisa los bloques.
#include "document/manuscript.h"
#include "editor/page_view.h"
#include "editor/page_format.h"
#include "editor/proofing.h"
#include "editor/compare_pane.h"
#include "editor/screenplay_layout.h"
#include "editor/suggestions.h"
#include "app/preferences.h"
#include "storage/project_folder.h"
#include "projects/cutting_mat.h"
#include "projects/folder_art.h"
#include "projects/project_contents.h"
#include "projects/project_folder_item.h"
#include "storage/cork_board.h"
#include "projects/quote_note.h"

#include <QAbstractButton>
#include <functional>
#include <QWheelEvent>
#include <QScopeGuard>
#include "theme/theme.h"
#include "theme/turns.h"
#include <QMenu>
#include <QToolButton>
#include <QNativeGestureEvent>
#include <QFontDatabase>
#include <QSet>
#include <QSignalSpy>
#include "projects/projects_view.h"

#include <QTemporaryDir>

#include <QLineEdit>
#include <QPlainTextEdit>

#include <QTextBlock>
#include <QTextDocument>

#include <QTest>
#include <QPointingDevice>
#include <qpa/qwindowsysteminterface.h>
#include <QGraphicsSceneDragDropEvent>
#include <QMimeData>
#include <private/qwidgettextcontrol_p.h>

using Manuscript::Block;

/** Recibe los vínculos en lugar del navegador. */
class LinkCatcher : public QObject
{
    Q_OBJECT
public:
    QStringList opened;
public slots:
    void open(const QUrl& _url) { opened << _url.toString(); }
};

/** Como el estilo de macOS: la selección que sigue en otro renglón llega hasta la orilla. */
class FullWidthStyle : public QProxyStyle
{
public:
    FullWidthStyle()
        : QProxyStyle("fusion")
    {
    }
    int styleHint(StyleHint _hint, const QStyleOption* _option, const QWidget* _widget,
                  QStyleHintReturn* _return) const override
    {
        return _hint == SH_RichText_FullWidthSelection
            ? 1
            : QProxyStyle::styleHint(_hint, _option, _widget, _return);
    }
};


/**
 * Qué tan oscura es la sombra (0 a 1) en _band, comparada con la mesa sola: _with y _bare son el mismo cuadro con los
 * papeles y sin ellos. La textura de la mesa se cancela.
 */
static qreal shadeOf(const QImage& _with, const QImage& _bare, const QRectF& _band)
{
    const QRectF band(_band.topLeft() * _with.devicePixelRatio(), _band.size() * _with.devicePixelRatio());
    qreal with = 0, bare = 0;
    for (int y = int(band.top()); y < band.bottom(); ++y) {
        // Los renglones de la orilla, por la parte que les toca: así no cuenta en qué píxel cae.
        const qreal part = std::min(band.bottom(), y + 1.0) - std::max(band.top(), qreal(y));
        for (int x = qCeil(band.left()); x < int(band.right()); ++x) {
            if (_with.rect().contains(x, y)) {
                with += part * qGray(_with.pixel(x, y));
                bare += part * qGray(_bare.pixel(x, y));
            }
        }
    }
    return bare <= 0 ? -1 : 1 - with / bare;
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

class TestWriter : public QObject
{
    Q_OBJECT

    PageView* view = nullptr;
    WriterItem* writer = nullptr;

    void type(const QString& _text)
    {
        QTest::keyClicks(view->viewport(), _text);
    }
    void key(Qt::Key _key, Qt::KeyboardModifiers _mods = Qt::NoModifier)
    {
        QTest::keyClick(view->viewport(), _key, _mods);
    }
    /** Un pedazo con la letra de otro tipo de párrafo, o vacío si todo está bien. */
    QString wrongLetter() const
    {
        for (auto block = writer->document()->begin(); block.isValid(); block = block.next()) {
            const auto type = PageFormat::blockType(Manuscript::Kind::Screenplay, block.blockFormat());
            const auto letter = PageFormat::charFormat(Manuscript::Kind::Screenplay, type, "Courier New");
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                const auto fragment = it.fragment();
                const QFont has = fragment.charFormat().font();
                const QFont wants = Emphasis::applied(letter, Emphasis::of(fragment.charFormat())).font();
                if (has.bold() != wants.bold() || has.italic() != wants.italic()
                    || has.capitalization() != wants.capitalization()) {
                    return fragment.text();
                }
            }
        }
        return {};
    }
    QString dump() const
    {
        QStringList lines;
        for (const auto& p : writer->paragraphs()) {
            lines << QString("%1|%2").arg(int(p.type)).arg(p.text);
        }
        return lines.join("\n");
    }

    /** Selecciona [_from, _to), lo arrastra y lo suelta en _at, como lo entrega la escena. */
    void drag(int _from, int _to, int _at, Qt::DropAction _action = Qt::MoveAction,
              bool _fromOutside = false, const QString& _outsideText = {})
    {
        auto cursor = writer->textCursor();
        cursor.setPosition(_from);
        cursor.setPosition(_to, QTextCursor::KeepAnchor);
        writer->setTextCursor(cursor);
        QMimeData mime;
        mime.setText(_fromOutside ? _outsideText
                                  : cursor.selectedText().replace(QChar(0x2029), '\n'));
        const auto block = writer->document()->findBlock(_at);
        const auto line = block.layout()->lineForTextPosition(_at - block.position());
        const QPointF point = block.layout()->position()
            + QPointF(line.cursorToX(_at - block.position()), line.y() + line.height() / 2);
        for (const auto type : { QEvent::GraphicsSceneDragEnter, QEvent::GraphicsSceneDragMove,
                                 QEvent::GraphicsSceneDrop }) {
            QGraphicsSceneDragDropEvent event(type);
            event.setPos(point);
            event.setScenePos(writer->mapToScene(point));
            event.setPossibleActions(Qt::CopyAction | Qt::MoveAction);
            event.setProposedAction(_action);
            event.setDropAction(_action);
            event.setMimeData(&mime);
            event.setWidget(view->viewport());
            event.setSource(_fromOutside ? nullptr : view->viewport());
            view->scene()->sendEvent(writer, &event);
        }
    }
    /** Dónde se pinta el cursor (que no siempre es donde está). */
    int paintedCursor() const
    {
        auto control = writer->findChild<QWidgetTextControl*>();
        return control ? control->getPaintContext(view->viewport()).cursorPosition : -99;
    }

    /** Arrastra [_from, _to) de una hoja a la posición _at de otra. Devuelve la acción final:
        con Move, Qt borraría el original al terminar. */
    static Qt::DropAction dragAcross(PageView* _source, int _from, int _to, PageView* _target,
                                     int _at)
    {
        auto cursor = _source->writer()->textCursor();
        cursor.setPosition(_from);
        cursor.setPosition(_to, QTextCursor::KeepAnchor);
        _source->writer()->setTextCursor(cursor);
        QMimeData mime;
        mime.setText(cursor.selection().toPlainText());
        auto target = _target->writer();
        const auto block = target->document()->findBlock(_at);
        target->document()->documentLayout()->documentSize();
        const auto line = block.layout()->lineForTextPosition(_at - block.position());
        const QPointF point
            = target->document()->documentLayout()->blockBoundingRect(block).topLeft()
            + QPointF(line.cursorToX(_at - block.position()), line.y() + line.height() / 2);
        Qt::DropAction result = Qt::IgnoreAction;
        for (const auto type : { QEvent::GraphicsSceneDragEnter, QEvent::GraphicsSceneDragMove,
                                 QEvent::GraphicsSceneDrop }) {
            QGraphicsSceneDragDropEvent event(type);
            event.setPos(point);
            event.setScenePos(target->mapToScene(point));
            event.setPossibleActions(Qt::CopyAction | Qt::MoveAction);
            event.setProposedAction(Qt::MoveAction);
            event.setDropAction(Qt::MoveAction);
            event.setMimeData(&mime);
            event.setWidget(_target->viewport());
            event.setSource(_source->viewport());
            _target->scene()->sendEvent(target, &event);
            result = event.dropAction();
        }
        return result;
    }
    /** Cuántos pixeles del color de la selección hay a la derecha de donde acaba el texto del
        primer renglón (la selección cubre dos párrafos). */
    int selectedPixelsPastText(Manuscript::Kind _kind)
    {
        writer = view->reset(_kind, "Courier New");
        const Block type = Manuscript::defaultBlock(_kind);
        writer->setParagraphs({ { type, "Corto." }, { type, "Otro." } }, false);
        auto cursor = writer->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(9, QTextCursor::KeepAnchor);
        writer->setTextCursor(cursor);
        const QRectF box = writer->boundingRect();
        QImage image(box.size().toSize(), QImage::Format_ARGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.translate(-box.topLeft());
        auto context = writer->findChild<QWidgetTextControl*>()->getPaintContext(view->viewport());
        for (auto& selection : context.selections) {
            selection.format.setBackground(Qt::magenta);
        }
        writer->document()->documentLayout()->draw(&painter, context);
        painter.end();
        const auto block = writer->document()->firstBlock();
        const auto line = block.layout()->lineAt(0);
        const QPointF origin
            = writer->document()->documentLayout()->blockBoundingRect(block).topLeft()
            - box.topLeft();
        // Se perdona la marca del fin de párrafo: un cuarto del alto del renglón, como Word.
        const int from = int(origin.x() + line.cursorToX(6) + line.height() / 2);
        const int y = int(origin.y() + line.y() + line.height() / 2);
        int count = 0;
        for (int x = from; x < image.width(); ++x) {
            count += image.pixelColor(x, y) == QColor(Qt::magenta);
        }
        return count;
    }

private slots:
    void selectionMarksOnlyTheText()
    {
        const QString before = QApplication::style()->name();
        QApplication::setStyle(new FullWidthStyle);
        // Así se ve en macOS sin el estilo de Aula. El guion pinta su selección: no depende de él.
        QVERIFY(selectedPixelsPastText(Manuscript::Kind::Novel) > 100);
        QCOMPARE(selectedPixelsPastText(Manuscript::Kind::Screenplay), 0);
        QApplication::setStyle(new AppStyle(new FullWidthStyle));
        QCOMPARE(selectedPixelsPastText(Manuscript::Kind::Novel), 0);
        QCOMPARE(selectedPixelsPastText(Manuscript::Kind::Screenplay), 0);
        QApplication::setStyle(before);
    }

    void draggingToTheOtherPageCopies()
    {
        writer->setParagraphs({ { Block::Character, "ROLÁN" },
                                { Block::Dialogue, "Hola Pirro." },
                                { Block::Action, "Sale." } }, false);
        auto bold = writer->textCursor();
        bold.setPosition(6);
        bold.setPosition(10, QTextCursor::KeepAnchor);
        writer->setTextCursor(bold);
        writer->toggleEmphasis(Manuscript::Bold);
        const QString original = Manuscript::write(Manuscript::Kind::Screenplay,
                                                   writer->paragraphs());
        PageView other;
        auto target = other.reset(Manuscript::Kind::Screenplay, "Courier New");
        target->setParagraphs({ { Block::Action, "Antes." }, { Block::Action, "Después." } }, false);
        other.resize(900, 700);
        other.show();

        // Dos párrafos enteros al principio de "Después.".
        const int end = writer->document()->findBlockByNumber(2).position();
        QCOMPARE(dragAcross(view, 0, end, &other, 7), Qt::CopyAction);
        // El original no cambia; la copia llega con sus tipos.
        QCOMPARE(Manuscript::write(Manuscript::Kind::Screenplay, writer->paragraphs()), original);
        const auto result = target->paragraphs();
        QCOMPARE(result.size(), 4);
        QCOMPARE(int(result.at(1).type), int(Block::Character));
        QCOMPARE(result.at(1).text, QString("ROLÁN"));
        QCOMPARE(int(result.at(2).type), int(Block::Dialogue));
        QCOMPARE(result.at(2).spans.size(), 1);
        QCOMPARE(result.at(2).spans.first(), writer->paragraphs().at(1).spans.first());
        QCOMPARE(int(result.at(3).type), int(Block::Action));
        QCOMPARE(result.at(3).text, QString("Después."));
        target->document()->undo(); // un solo paso
        QCOMPARE(target->document()->toPlainText(), QString("Antes.\nDespués."));
    }

    void openingQuotesHangInTheMargin()
    {
        PageView novel;
        auto target = novel.reset(Manuscript::Kind::Novel, "Times New Roman");
        novel.resize(900, 700);
        novel.show();
        target->setParagraphs({ { Block::Paragraph, "Antes de todo." },
                                { Block::Paragraph, "«Ven», dijo." } }, false);
        const auto firstLetterX = [target](int _block) {
            const QTextBlock block = target->document()->findBlockByNumber(_block);
            const QTextLine line = block.layout()->lineAt(0);
            const QString text = block.text();
            const int letter = text.startsWith(QChar(u'«')) || text.startsWith(QChar(u'“')) ? 1 : 0;
            return line.cursorToX(letter);
        };
        target->document()->documentLayout()->blockBoundingRect(target->document()->lastBlock());
        // La «V» queda donde empieza «Antes»: la comilla sale a la sangría.
        QVERIFY2(qAbs(firstLetterX(0) - firstLetterX(1)) < 0.5,
                 qPrintable(QString("%1 %2").arg(firstLetterX(0)).arg(firstLetterX(1))));
        QVERIFY(!target->document()->isUndoAvailable()); // abrir no deja pasos de ⌘Z
        QVERIFY(!target->document()->isModified());

        // Escribir una comilla al principio la cuelga; ⌘Z la quita en un solo paso, ⇧⌘Z la regresa.
        QTextCursor cursor(target->document()->findBlockByNumber(0));
        target->setTextCursor(cursor);
        target->setFocus();
        QKeyEvent press(QEvent::KeyPress, Qt::Key_unknown, Qt::NoModifier, QStringLiteral("“"));
        QApplication::sendEvent(novel.viewport(), &press);
        QCOMPARE(target->document()->firstBlock().text(), QString("“Antes de todo."));
        QTest::qWait(10);
        target->document()->documentLayout()->blockBoundingRect(target->document()->lastBlock());
        QVERIFY(qAbs(firstLetterX(0) - firstLetterX(1)) < 0.5);
        const qreal hung = target->document()->firstBlock().blockFormat().textIndent();
        target->document()->undo();
        QCOMPARE(target->document()->firstBlock().text(), QString("Antes de todo."));
        QTest::qWait(10);
        QVERIFY(target->document()->firstBlock().blockFormat().textIndent() > hung);
        QVERIFY(target->document()->isRedoAvailable());
        target->document()->redo();
        QCOMPARE(target->document()->firstBlock().text(), QString("“Antes de todo."));
        QTest::qWait(10);
        QCOMPARE(target->document()->firstBlock().blockFormat().textIndent(), hung);
        // Lo guardado es el texto, sin nada de esto.
        QCOMPARE(target->paragraphs().at(1).text, QString("«Ven», dijo."));
    }

    void draggingToAnotherKindOfDocument()
    {
        writer->setParagraphs({ { Block::SceneHeading, "INT. CASA - DÍA" },
                                { Block::Action, "Entra." } }, false);
        PageView other;
        auto target = other.reset(Manuscript::Kind::Novel, "Times New Roman");
        target->setParagraphs({ { Block::Paragraph, "Antes." }, { Block::Paragraph, "Después." } },
                              false);
        other.resize(900, 700);
        other.show();
        QCOMPARE(dragAcross(view, 0, writer->document()->characterCount() - 1, &other, 7),
                 Qt::CopyAction);
        // En la sinopsis no hay encabezados de escena: llegan como párrafos.
        for (const auto& paragraph : target->paragraphs()) {
            QCOMPARE(int(paragraph.type), int(Block::Paragraph));
        }
        QCOMPARE(target->document()->toPlainText(),
                 QString("Antes.\nINT. CASA - DÍA\nEntra.Después."));
    }

    void draggingMovesInsteadOfDuplicating()
    {
        writer->setParagraphs({ { Block::Action, "Uno." },
                                { Block::Action, "Dos." },
                                { Block::Action, "Tres se mueve." } }, false);
        // "Tres " al principio de "Dos.", y hacia abajo de regreso.
        drag(10, 15, 5);
        QCOMPARE(writer->document()->toPlainText(), QString("Uno.\nTres Dos.\nse mueve."));
        QCOMPARE(writer->textCursor().position(), 10);
        writer->document()->undo(); // un solo paso
        QCOMPARE(writer->document()->toPlainText(), QString("Uno.\nDos.\nTres se mueve."));
        drag(0, 3, 9);
        QCOMPARE(writer->document()->toPlainText(), QString(".\nDos.Uno\nTres se mueve."));
    }

    void draggingOntoItselfChangesNothing()
    {
        writer->setParagraphs({ { Block::Action, "Uno dos tres." } }, false);
        for (const int at : { 4, 5, 7 }) {
            drag(4, 7, at);
            QCOMPARE(writer->document()->toPlainText(), QString("Uno dos tres."));
        }
        QVERIFY(!writer->document()->isModified());
    }

    void draggingCopiesWithOptionOrFromOutside()
    {
        writer->setParagraphs({ { Block::Action, "Uno dos." } }, false);
        drag(0, 4, 8, Qt::CopyAction);
        QCOMPARE(writer->document()->toPlainText(), QString("Uno dos.Uno "));
        drag(0, 4, 0, Qt::MoveAction, true, "Fuera ");
        QCOMPARE(writer->document()->toPlainText(), QString("Fuera Uno dos.Uno "));
    }

    void draggingKeepsBlockTypesAndEmphasis()
    {
        const QVector<Manuscript::Paragraph> script
            = { { Block::SceneHeading, "INT. CASA - NOCHE" },
                { Block::Action, "Llueve." },
                { Block::Character, "ROLÁN" },
                { Block::Dialogue, "No vengas.", { { 0, 2, Manuscript::Bold } } },
                { Block::Action, "Se va." } };
        writer->setParagraphs(script, false);
        auto start = [this](int _block) {
            return writer->document()->findBlockByNumber(_block).position();
        };
        // El personaje con su diálogo, antes de la acción.
        drag(start(2), start(4), start(1));
        const auto moved = writer->paragraphs();
        QCOMPARE(moved.size(), 5);
        const QVector<int> order = { 0, 2, 3, 1, 4 };
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(moved.at(i).text, script.at(order.at(i)).text);
            QCOMPARE(int(moved.at(i).type), int(script.at(order.at(i)).type));
        }
        QCOMPARE(moved.at(2).spans.size(), 1);
        QCOMPARE(moved.at(2).spans.first().length, 2);
        writer->document()->undo();
        QCOMPARE(dump(), QString("%1").arg([&] {
            QStringList lines;
            for (const auto& p : script) lines << QString("%1|%2").arg(int(p.type)).arg(p.text);
            return lines.join("\n");
        }()));
        // Y hacia abajo, al final del documento.
        drag(start(2), start(4) - 1, writer->document()->characterCount() - 1);
        QCOMPARE(writer->paragraphs().last().text, QString("No vengas."));
        QCOMPARE(int(writer->paragraphs().last().type), int(Block::Dialogue));
    }

    void cursorIsNotStuckAfterDragging()
    {
        // Lo que se veía como "se congela al borrar": el cursor del arrastre seguía vivo y la
        // hoja pintaba siempre ese, clavado donde se soltó.
        writer->setParagraphs({ { Block::Action, "Uno." },
                                { Block::Action, "Dos." },
                                { Block::Action, "Tres se mueve." } }, false);
        view->focusWriter();
        drag(10, 15, 5);
        auto cursor = writer->textCursor();
        cursor.setPosition(cursor.document()->characterCount() - 1);
        writer->setTextCursor(cursor);
        key(Qt::Key_Backspace);
        type("x");
        QCOMPARE(paintedCursor(), writer->textCursor().position());
    }

    void folderMenuActionDoesNotDeleteFolderUnderneath()
    {
        // Las señales del menú salen de la carpeta misma. Quitar un proyecto (o mandarlo a la
        // papelera) rehace la lista; si la carpeta se borrara ahí mismo, la app se caería al volver
        // del menú. El cambio tiene que esperar.
        QTemporaryDir dir;
        QSettings settings;
        settings.setValue("proyectos/ubicacion", dir.path());
        const auto project = ProjectFolder::create(dir.path(), "Prueba de carpeta");
        QVERIFY(project.isValid());
        {
            ProjectsView projects;
            QCOMPARE(projects.folders().size(), 1);
            QPointer<ProjectFolderItem> folder = projects.folders().first();
            emit folder->removeRequested(project.path());
            QVERIFY(folder);
            QCoreApplication::processEvents();
            QCOMPARE(projects.folders().size(), 0);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QVERIFY(!folder);
        }
        settings.remove("proyectos");
    }

    void folderFillsAndWearsWithTheProject()
    {
        // Once carpetas, de la vacía (0) a la 10. El 6 parte de una película con treinta argumentos; el 10, de la wiki de
        // Warhammer (el autor, 23-dic).
        const QList<QPair<int, int>> steps { { 0, 0 }, { 359, 0 }, { 360, 1 }, { 720, 2 }, { 1440, 3 }, { 2875, 4 }, { 5749, 4 },
                                             { 5750, 5 }, { 11499, 5 }, { 11500, 6 }, { 23499, 6 }, { 23500, 7 }, { 48000, 8 },
                                             { 98000, 9 }, { 199999, 9 }, { 200000, 10 }, { 900000, 10 } };
        for (const auto& [points, level] : steps) {
            ProjectContents contents;
            contents.points.prose = points;
            QCOMPARE(contents.level(), level);
        }

        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "El que crece");
        QVERIFY(project.isValid());
        auto contents = ProjectContents::read(project.path(), "Autora");
        QVERIFY(contents.exists);
        QCOMPARE(contents.title, QString("El que crece"));
        QCOMPARE(contents.author, QString("Autora"));
        QCOMPARE(contents.level(), 0); // un proyecto nuevo es la carpeta vacía
        QCOMPARE(contents.points.total(), 0);
        QVERIFY(project.writeText("Una línea del texto que ya va largo.\n"));
        QVERIFY(!project.addDocument(Manuscript::Kind::Novel, "Notas").file.isEmpty());
        QVERIFY(project.ensureMemoryEntry("personajes", "ROLÁN"));
        CorkBoard board;
        for (int k = 0; k < 8; ++k) {
            CorkBoard::Item item;
            item.id = CorkBoard::newId();
            item.kind = k % 2 ? CorkBoard::Kind::Card : CorkBoard::Kind::PostIt;
            item.rect = QRectF(k * 210, 0, 200, 200);
            item.color = QColor(0xfd, 0xf2, 0xa0);
            board.items.append(item);
        }
        QVERIFY(QDir(project.path()).mkpath(".aula"));
        QFile cork(QDir(project.path()).filePath(CorkBoard::kFile));
        QVERIFY(cork.open(QIODevice::WriteOnly));
        cork.write(board.toJson());
        cork.close();
        contents = ProjectContents::read(project.path(), "Autora");
        // Vacíos no cuentan: ni el documento en blanco, ni la ficha sin datos, ni los papeles sin nada.
        QVERIFY2(contents.points.total() < 10, qPrintable(contents.points.breakdown().join(", ")));
        QCOMPARE(contents.level(), 0);
        QCOMPARE(contents.postIts.size(), 3);
        QCOMPARE(contents.corkCards, 4);

        // El dibujo: cada nivel se ve distinto y más lleno (más papel más allá de la tapa). Con
        // AULA_CAPTURA_CARPETAS=<carpeta> deja la serie.
        const QColor manila = FolderArt::colors().first().first;
        const qreal scale = 12;
        const QString out = qEnvironmentVariable("AULA_CAPTURA_CARPETAS");
        // Lo maltratado sale de un azar por ruta: se prueban varias, siempre las mismas.
        for (const char* path : { "/prueba/uno", "/prueba/dos", "/prueba/tres", "/prueba/cuatro", "/prueba/cinco", "/prueba/seis" }) {
        contents.path = QString::fromLatin1(path);
        QList<QImage> looks;
        QList<int> paper;
        for (int level = 0; level <= ProjectContents::kLevels; ++level) {
            ProjectContents step = contents;
            step.record = level;
            step.corkCards = 0;
            step.postIts.clear();
            QElapsedTimer drawing;
            drawing.start();
            const QImage image = FolderArt::paint(step, manila, scale);
            qInfo() << "nivel" << step.level() << "dibujada en" << drawing.elapsed() << "ms";
            QCOMPARE(image, FolderArt::paint(step, manila, scale)); // siempre igual
            if (!looks.isEmpty()) {
                // Cada nivel se distingue del anterior a simple vista, no por unos píxeles.
                const QImage& last = looks.last();
                int changed = 0;
                for (int y = 0; y < image.height(); y += 3) {
                    for (int x = 0; x < image.width(); x += 3) {
                        const QColor a = image.pixelColor(x, y), b = last.pixelColor(x, y);
                        changed += std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue())
                                + std::abs(a.alpha() - b.alpha()) > 40;
                    }
                }
                const qreal share = 900.0 * changed / (image.width() * image.height());
                qInfo() << "nivel" << step.level() << "cambia" << share << "% de la imagen";
                QVERIFY2(share > 2, "un nivel no se distingue del anterior");
            }
            looks.append(image);
            int light = 0; // hojas claras a la derecha de la tapa
            for (qreal y = 4; y < 28; y += 0.1) {
                for (qreal x = 23.1; x < 28; x += 0.1) {
                    const QColor c = image.pixelColor(((QPointF(x, y) - FolderArt::lookRect().topLeft()) * scale).toPoint());
                    light += c.alpha() > 250 && c.blue() > 185;
                }
            }
            paper.append(light);
            if (!out.isEmpty() && contents.path == "/prueba/uno") {
                FolderArt::paint(step, manila, 30).save(QString("%1/nivel-%2.png").arg(out).arg(step.level()));
            }
        }
        QVERIFY2(paper.first() == 0, "la carpeta vacía enseña hojas");
        QVERIFY2(paper.at(5) > paper.at(3) && paper.at(3) > paper.at(1) && paper.at(1) > 0,
                 qPrintable(QString("no se va llenando: %1, %2, %3").arg(paper.at(1)).arg(paper.at(3)).arg(paper.at(5))));
        }
    }

    /** Los puntos pagan lo nuevo: copiar, repetir o vaciar no da nada, y la carpeta nunca retrocede. */
    void pointsPayWhatIsNew()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Los puntos", Manuscript::Kind::Screenplay);
        QVERIFY(project.isValid());
        const QString path = project.path();
        const auto points = [&](const QStringList& _all = {}) { return ProjectPoints::read(path, _all); };
        // Texto sin repetirse: _hojas de guion, con palabras propias de _seed.
        const auto script = [](int _pages, int _seed) {
            QString text;
            for (int i = 0; text.size() < _pages * 1130; ++i) {
                text += QString("Camina%1x%2 hacia%1y%2 donde%1z%2 mira%1w%2 algo%1v%2.\n\n").arg(_seed).arg(i);
            }
            return text;
        };
        const QString first = script(70, 1);
        QVERIFY(project.writeText(first));
        QCOMPARE(points().script, 3000); // un guion completo, entero nuevo
        QCOMPARE(points().documents, 50);
        // Una hoja vale lo mismo en un guion corto.
        QVERIFY(project.writeText(script(6, 1)));
        QVERIFY(std::abs(points().script - 300) <= 5);
        QVERIFY(project.writeText(first));

        const auto add = [&](const QString& _file, Manuscript::Kind _kind, const QString& _title, const QString& _version,
                             const QString& _text) {
            QVERIFY(project.writeDocument(_file, _text));
            auto documents = project.documents();
            documents.append({ _file, _kind, _title, _version });
            QVERIFY(project.setDocuments(documents));
        };
        const auto kind = Manuscript::Kind::Screenplay;
        const QString title = project.mainDocument().title;
        add("copia.md", kind, title, "V.2.0", first);
        QCOMPARE(points().script, 3000); // la copia no paga
        add("otra.md", kind, "Otro título", "V.1.0", first);
        QCOMPARE(points().script, 3000);
        QCOMPARE(points().documents, 50);
        // Media versión nueva, la mitad; menos de 5 %, nada.
        const QString half = script(35, 2) + first.left(first.size() / 2);
        add("media.md", kind, title, "V.3.0", half);
        QVERIFY2(std::abs(points().script - 4500) <= 150, qPrintable(QString::number(points().script)));
        const int before = points().script;
        add("poquito.md", kind, title, "V.4.0", first + script(2, 3));
        QCOMPARE(points().script, before);
        // Una cuartilla de prosa vale más que una hoja de guion.
        add("trat.md", Manuscript::Kind::Novel, "Tratamiento", "V.1.0", script(15, 4)); // unas 10 cuartillas
        QVERIFY2(std::abs(points().prose - 750) <= 15, qPrintable(QString::number(points().prose)));
        // Un poemario de 60 hojas llega tan lejos como una película: nivel 6.
        const auto poems = ProjectFolder::create(dir.path(), "Los poemas", Manuscript::Kind::Poem);
        QString verses;
        for (int i = 0; verses.size() < 60 * 700; ++i) {
            verses += QString("la luz%1 cae%1 donde%1\nnadie%1 la nombra%1\n\n").arg(i);
        }
        QVERIFY(poems.writeText(verses));
        const auto book = ProjectContents::read(poems.path(), {});
        QVERIFY2(std::abs(book.points.poem - 12000) <= 20, qPrintable(QString::number(book.points.poem)));
        QCOMPARE(book.level(), 6);
        // Repetir el mismo párrafo no llena un documento.
        add("relleno.md", Manuscript::Kind::Novel, "Relleno", "V.1.0",
            QString("Este mismo renglón una y otra vez hasta llenar muchas hojas.\n\n").repeated(500));
        QVERIFY(std::abs(points().prose - 750) <= 15);

        // El corcho: repetidos y vacíos no cuentan, y no pasa de la quinta parte.
        CorkBoard board;
        for (int i = 0; i < 1000; ++i) {
            CorkBoard::Item item;
            item.id = CorkBoard::newId();
            item.rect = QRectF(i, 0, 200, 200);
            item.text = i < 10 ? QString("Idea %1").arg(i) : i < 20 ? QString("La misma") : QString();
            board.items.append(item);
        }
        const auto pin = [&] {
            QDir(path).mkpath(".aula");
            QFile file(QDir(path).filePath(CorkBoard::kFile));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(board.toJson());
        };
        pin();
        QCOMPARE(points().cork, 33);
        for (int i = 0; i < board.items.size(); ++i) {
            board.items[i].text = QString("Idea %1").arg(i);
        }
        pin();
        QVERIFY(points().cork < 3000);
        QVERIFY(points().cork <= points().total() / 5 + 1);

        // El tiempo: 60 la hora escribiendo, 15 pensando, y 8 horas al día entre todos los proyectos.
        const QDate day(2026, 12, 23);
        QVERIFY(WorkTime::add(path, day, 3600, 3600));
        QCOMPARE(points().time, 75);
        // Ocho horas pensando llenan la jornada; lo que se escribe después les quita el lugar.
        const QDate next = day.addDays(1);
        QVERIFY(WorkTime::add(path, next, 0, 10 * 3600));
        QCOMPARE(points().time, 75 + 120);
        QVERIFY(WorkTime::add(path, next, 4 * 3600, 0));
        QCOMPARE(points().time, 75 + 240 + 60);
        QVERIFY(WorkTime::add(path, next, 4 * 3600, 0));
        QCOMPARE(points().time, 75 + 480);
        QVERIFY(WorkTime::add(path, next, 3600, 0));
        QCOMPARE(points().time, 75 + 480);
        // Con otro proyecto el mismo día, la jornada es una sola: 9 horas escritas aquí y 9 allá.
        const auto other = ProjectFolder::create(dir.path(), "El otro");
        QVERIFY(WorkTime::add(other.path(), next, 9 * 3600, 0));
        QCOMPARE(points({ path, other.path() }).time, 75 + 240);
        QCOMPARE(ProjectPoints::read(other.path(), { path, other.path() }).time, 240);

        // Nunca retrocede, ni al cambiar de lugar la carpeta: el nivel va dentro del proyecto.
        auto contents = ProjectContents::read(path, {});
        const int level = contents.level();
        QVERIFY(level >= 4);
        contents.keepRecord();
        QVERIFY(project.writeText("Casi nada.\n"));
        QVERIFY(project.setDocuments({ project.mainDocument() }));
        contents = ProjectContents::read(path, {});
        QVERIFY(ProjectContents::levelFor(contents.points.total()) < level);
        QCOMPARE(contents.level(), level);
        QCOMPARE(contents.progress(), 0.0);
        const QString moved = path + " movida";
        QVERIFY(QDir().rename(path, moved));
        QCOMPARE(ProjectContents::read(moved, {}).level(), level);
        // Un récord que no se entiende no se pisa.
        QFile record(QDir(moved).filePath(ProjectContents::kRecordFile));
        QVERIFY(record.open(QIODevice::WriteOnly));
        record.write("roto");
        record.close();
        contents.path = moved;
        contents.keepRecord();
        QVERIFY(record.open(QIODevice::ReadOnly));
        QCOMPARE(record.readAll(), QByteArray("roto"));
        record.close();

        // Lo que está solo en iCloud no se baja para contarlo: vale lo último que se supo.
        const int known = ProjectPoints::read(moved).script;
        Cloud::pretend([](const QString& _file) { return _file.endsWith("texto.md"); }, {});
        QFile text(QDir(moved).filePath("texto.md"));
        QVERIFY(text.open(QIODevice::Append));
        text.write("Algo más que no está aquí todavía.\n");
        text.close();
        QCOMPARE(ProjectPoints::read(moved).script, known);
        Cloud::pretend({}, {});
    }

    /** El tapete verde del icono de la app (`scripts/icono.py`): AULA_ICONO_TAPETE=<png> lo pinta, sin fotos de Adobe. */
    void matForTheAppIcon()
    {
        const QString out = qEnvironmentVariable("AULA_ICONO_TAPETE");
        if (out.isEmpty()) {
            QSKIP("Solo para rehacer el icono.");
        }
        QVERIFY2(Textures::image("tapete-piel").isNull(), "El icono va en el repositorio: sin texturas de Adobe Stock");
        const QString before = Preferences::matColor();
        Preferences::setMatColor("verde");
        CuttingMat::reloadColor();
        // De orilla a orilla, 10 cuadros justos: la cuadrícula coincide con los bordes del icono (el autor).
        // Un pelo menos, el grosor de la línea: su tinta gastada dejaba la orilla como mordida.
        constexpr qreal kCm = 9.95;
        constexpr int kSide = 1648;
        const qreal scale = kSide / kCm;
        auto& mat = CuttingMat::instance();
        mat.preload(CuttingMat::texelsPerCm(scale, 1));
        QTRY_VERIFY_WITH_TIMEOUT(mat.ready() && !mat.pending(), 60000);
        QImage image(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
        // Lejos de las orillas: ahí van la regla y sus números, y en el icono no debe asomarse ninguno
        // (el autor). Centrado en un cruce de la cuadrícula.
        const QPointF corner = CuttingMat::gridOrigin(1.0) + QPointF(20, 15) - QPointF(kCm, kCm) / 2;
        for (int round = 0; round < 2; ++round) { // la segunda, con la imagen exacta de este zoom
            QPainter painter(&image);
            painter.translate(-corner * scale);
            painter.scale(scale, scale);
            mat.paint(&painter, QRectF(corner, QSizeF(kCm, kCm)), scale, 1, true);
            painter.end();
            QTRY_VERIFY_WITH_TIMEOUT(!mat.pending(), 60000);
        }
        QVERIFY(image.save(out));
        Preferences::setMatColor(before);
        CuttingMat::reloadColor();
    }

    void theLogoPeelsFromBelowRight()
    {
        // La calcomanía del logo se despega abajo a la derecha y un poco más con el ratón encima; las letras nunca se
        // tapan (el autor, 23-dic). AULA_CAPTURA_LOGO=<archivo.png> deja los dos estados.
        QTemporaryDir dir;
        QSettings().setValue("proyectos/ubicacion", dir.path());
        ProjectsView projects;
        projects.resize(1100, 720);
        projects.show();
        auto logo = projects.findChild<QWidget*>("botonAjustes");
        QVERIFY(logo);
        const auto look = [&](bool _under) {
            logo->setAttribute(Qt::WA_UnderMouse, _under);
            QImage image(logo->size() * 4, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(logo->devicePixelRatioF() * 4 / logo->devicePixelRatioF());
            image.fill(QColor(77, 162, 212));
            logo->render(&image, {}, {}, QWidget::DrawChildren);
            return image;
        };
        const QImage rest = look(false), over = look(true);
        QCOMPARE(rest.size(), over.size());
        if (const QString out = qEnvironmentVariable("AULA_CAPTURA_LOGO"); !out.isEmpty()) {
            QImage both(rest.width() * 2, rest.height(), QImage::Format_ARGB32_Premultiplied);
            QPainter paint(&both);
            paint.drawImage(QRect(0, 0, rest.width(), rest.height()), rest);
            paint.drawImage(QRect(rest.width(), 0, rest.width(), rest.height()), over);
            paint.end();
            QVERIFY(both.save(out));
        }
        const auto changed = [&](const QRectF& _part) {
            int count = 0;
            for (int y = int(_part.top() * rest.height()); y < int(_part.bottom() * rest.height()); ++y) {
                for (int x = int(_part.left() * rest.width()); x < int(_part.right() * rest.width()); ++x) {
                    count += rest.pixel(x, y) != over.pixel(x, y);
                }
            }
            return count;
        };
        QVERIFY(changed(QRectF(0.1, 0.1, 0.56, 0.4)) < 20); // el nombre (salvo el redondeo de algún punto)
        QVERIFY(changed(QRectF(0.6, 0.6, 0.35, 0.35)) > 200); // la esquina
    }

    void projectsSitOnACuttingMat()
    {
        // Detrás de las carpetas va el tapete de corte verde (el autor, 21-dic), con su cuadrícula
        // de centímetros. Se pinta una vez por tamaño. Con AULA_CAPTURA_PROYECTOS=<archivo.png>
        // deja una captura.
        // AULA_TAPETE=verde hace la captura con el tapete verde.
        QTemporaryDir dir;
        QSettings settings;
        settings.setValue("proyectos/ubicacion", dir.path());
        Preferences::setMatColor(qEnvironmentVariable("AULA_TAPETE"));
        CuttingMat::reloadColor();
        for (int k = 1; k <= 5; ++k) {
            const auto made = ProjectFolder::create(dir.path(), QString("Prueba de tapete %1").arg(k));
            QVERIFY(made.isValid());
            if (k == 5) { // uno con logline y póster, para ver la carpeta con todo
                QVERIFY(made.setLogline("Un cineasta busca a los amigos que perdió en la "
                                        "preparatoria antes de que cierren la escuela para siempre."));
                QImage poster(300, 450, QImage::Format_RGB32);
                QPainter paint(&poster);
                QLinearGradient sky(0, 0, 0, 450);
                sky.setColorAt(0, QColor(40, 60, 120));
                sky.setColorAt(1, QColor(220, 120, 60));
                paint.fillRect(poster.rect(), sky);
                paint.end();
                QVERIFY(poster.save(QDir(made.path()).filePath("cubierta.png")));
            }
        }
        QFontDatabase::addApplicationFont(":/fonts/materialdesignicons.ttf"); // los iconos, como en la app
        {
            ProjectsView projects;
            projects.resize(1100, 720);
            projects.show();
            QTRY_VERIFY_WITH_TIMEOUT((projects.grab(), !projects.settling()), 15000);
            const QImage shot = projects.grab().toImage();
            const QByteArray out = qgetenv("AULA_CAPTURA_PROYECTOS");
            if (!out.isEmpty()) {
                shot.save(QString::fromLocal8Bit(out));
            }
            // Entre la línea 0 y la 1 no hay tarjetas (empiezan en la 1): se ve el tapete, de su color.
            const qreal dpr = shot.devicePixelRatio();
            const qreal matCm = projects.viewCm();
            const int band = int(CuttingMat::gridOrigin(matCm).y() + 0.5 * matCm);
            int green = 0, bright = 0;
            for (int x = 900; x < 1080; ++x) {
                const QColor c = shot.pixelColor(QPoint(int(x * dpr), int(band * dpr)));
                green += std::abs(c.hsvHue() - CuttingMat::baseColor().hsvHue()) < 15 ? 1 : 0;
                bright += c.lightness() > CuttingMat::baseColor().lightness() + 25 ? 1 : 0;
            }
            QVERIFY2(green > 150, "el fondo no es del color del tapete");
            QVERIFY2(bright > 0, "no se ven las líneas de la cuadrícula");

            // Cada carpeta, con la esquina en un cruce de la cuadrícula, y de su tamaño.
            const qreal cm = CuttingMat::pixelsPerCm(&projects);
            const qreal seenCm = projects.viewCm();
            const QPointF origin = CuttingMat::gridOrigin(1);
            const auto folders = projects.folders();
            QCOMPARE(folders.size(), 5);
            for (const auto folder : folders) {
                const QPointF cell = folder->pos() - origin;
                QVERIFY2(std::abs(cell.x() - std::round(cell.x())) < 0.01 && cell.x() >= 0.99, "no cae en una línea");
                QVERIFY2(std::abs(cell.y() - std::round(cell.y())) < 0.01 && cell.y() >= 0.99, "no cae en una línea");
                QVERIFY(std::abs(projects.screenRect(folder).width() - FolderArt::kWidthCm * seenCm) <= 2);
                for (const auto other : folders) {
                    QVERIFY(projects.rect().contains(projects.screenRect(folder))); // al abrir se ve todo
                    QVERIFY(other == folder || !projects.screenRect(other).intersects(projects.screenRect(folder)));
                }
            }

            // Todo a la escala del post-it de 7,6 cm (el autor, 21-dic): una carpeta para hojas carta.
            QVERIFY(FolderArt::kWidthCm > 21.6 && FolderArt::kHeightCm > 27.9);
            // La frase va en un post-it pegado en el tapete (el autor, 21-dic), primero y en la cuadrícula.
            const auto quote = projects.quoteNote();
            QVERIFY(quote && quote->isVisible());
            QVERIFY(!quote->quote().isEmpty() && !quote->author().isEmpty());
            for (const auto folder : folders) {
                QVERIFY2(folder->y() > quote->y() || folder->x() > quote->x(), "el post-it no va primero");
            }

            // El logo, con su disco negro, abajo a la derecha (el autor, 21-dic); abre Ajustes.
            auto logo = projects.findChild<QAbstractButton*>();
            QVERIFY(logo);
            QVERIFY(logo->geometry().right() > projects.width() - 2 * cm);
            QVERIFY(logo->geometry().bottom() > projects.height() - 2 * cm);
            QSignalSpy settingsSpy(&projects, &ProjectsView::settingsPressed);
            logo->click();
            QCOMPARE(settingsSpy.count(), 1);
            int black = 0, yellow = 0;
            const QRect logoArea(logo->geometry().topLeft() * dpr, logo->geometry().size() * dpr);
            for (int y = logoArea.top(); y < logoArea.bottom(); y += 2) {
                for (int x = logoArea.left(); x < logoArea.right(); x += 2) {
                    const QColor c = shot.pixelColor(x, y);
                    black += c.lightness() < 25;
                    yellow += c.red() > 200 && c.green() > 200 && c.blue() < 80;
                }
            }
            QVERIFY2(black > 200 && yellow > 20, qPrintable(QString("%1 %2").arg(black).arg(yellow)));

            // Las carpetas se acomodan en hileras según el ancho: más angosta, más hileras.
            const auto rows = [&projects] {
                QSet<int> tops;
                for (const auto folder : projects.folders()) {
                    tops.insert(int(folder->y() * 10));
                }
                return tops.size();
            };
            const int rowsAt1100 = rows();
            QVERIFY2(rowsAt1100 >= 2, qPrintable(QString::number(rowsAt1100)));
            projects.resize(2400, 720);
            QCoreApplication::processEvents();
            projects.grab();
            QVERIFY2(rows() < rowsAt1100, qPrintable(QString::number(rows())));
            projects.resize(1100, 720);
            projects.grab();

            // Pintar el tapete de una pantalla entera es rápido, quieto y con el zoom en movimiento.
            CuttingMat& mat = CuttingMat::instance();
            QImage canvas(QSize(1600, 1000) * 2, QImage::Format_ARGB32_Premultiplied);
            canvas.setDevicePixelRatio(2);
            QElapsedTimer timer;
            timer.start();
            for (int k = 0; k < 10; ++k) {
                QPainter painter(&canvas);
                painter.translate(0, -k * 300);
                painter.scale(50, 50);
                mat.paint(&painter, QRectF(0, k * 6, 32, 20), 50, 2, false);
            }
            const qint64 each = timer.elapsed() / 5;
            qInfo() << "tapete 1600x1000 @2x:" << each << "ms";
            QVERIFY(each < 40);
        }
        {
            // El tapete puede ser verde (Ajustes › General, el autor, 21-dic): se ve al momento.
            Preferences::setMatColor("azul");
            CuttingMat::reloadColor();
            const int blueHue = CuttingMat::baseColor().hsvHue();
            Preferences::setMatColor("verde");
            CuttingMat::reloadColor();
            const int greenHue = CuttingMat::baseColor().hsvHue();
            QVERIFY(greenHue > 120 && greenHue < 170);
            CuttingMat mat;
            mat.preload(50);
            QTRY_VERIFY_WITH_TIMEOUT(mat.ready(), 15000);
            QImage canvas(200, 200, QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&canvas);
            painter.scale(50, 50);
            mat.paint(&painter, QRectF(0, 0, 4, 4), 50, 1, true);
            painter.end();
            const QColor middle = canvas.pixelColor(25 + 60, 25 + 60 + 10);
            QVERIFY2(std::abs(middle.hsvHue() - greenHue) < 20, qPrintable(middle.name()));
            Preferences::setMatColor("azul");
            CuttingMat::reloadColor();
            QCOMPARE(CuttingMat::baseColor().hsvHue(), blueHue);
            QVERIFY(blueHue > 190 && blueHue < 220);
        }
        settings.remove("proyectos");
    }

    void drawnFoldersAreKeptInTheMacCache()
    {
        // Una carpeta ya dibujada sale de la caché igual que se dibujó; si algo cambia se dibuja otra,
        // y no se juntan más de tres imágenes por proyecto.
        ProjectContents one;
        one.exists = true;
        one.path = "/prueba/cache-" + QString::number(QDateTime::currentMSecsSinceEpoch());
        one.title = "Guardada";
        one.record = 4;
        const QColor manila = FolderArt::colors().first().first;
        const QImage drawn = FolderArt::paint(one, manila, 8);
        const auto wait = [] { FolderArt::waitForCache(); };
        QCOMPARE(FolderArt::cached(one, manila, 8), drawn);
        wait();
        const QImage back = FolderArt::cached(one, manila, 8);
        QCOMPARE(back.size(), drawn.size());
        // La transparencia vuelve idéntica; el color va en JPG: en promedio no cambia ni 3 de 255.
        qint64 off = 0, seen = 0;
        for (int y = 0; y < drawn.height(); y += 2) {
            for (int x = 0; x < drawn.width(); x += 2) {
                const QRgb a = drawn.pixel(x, y), b = back.pixel(x, y);
                QVERIFY(qAlpha(a) == qAlpha(b));
                if (qAlpha(a) > 32) {
                    off += qAbs(qRed(a) - qRed(b)) + qAbs(qGreen(a) - qGreen(b)) + qAbs(qBlue(a) - qBlue(b));
                    seen += 3;
                }
            }
        }
        qInfo() << "la caché cambia el color en promedio" << double(off) / seen;
        QVERIFY(double(off) / seen < 3);
        for (int k = 0; k < 10; ++k) {
            one.title = QString("Otra %1").arg(k);
            QCOMPARE(FolderArt::cached(one, manila, 8), FolderArt::paint(one, manila, 8));
            wait();
        }
        const QString mine = QString::fromLatin1(QCryptographicHash::hash(one.path.toUtf8(), QCryptographicHash::Md5).toHex());
        QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/carpetas");
        const auto files = cache.entryList({ mine + "-*.carpeta" }, QDir::Files);
        QCOMPARE(files.size(), 8); // el tope por proyecto: las medidas que se usan al acercarse
        for (const auto& file : files) {
            cache.remove(file);
        }
    }

    /** Una mesa que todavía se está leyendo se ve borrosa, nunca lisa, y la nítida se funde encima (el autor, 22-dic). */
    void aBoardShowsItsSketchAtOnce()
    {
        Sketches::clear();
        QImage picture(1600, 800, QImage::Format_RGB32);
        picture.fill(QColor(200, 40, 40));
        QPainter(&picture).fillRect(800, 0, 800, 800, QColor(40, 40, 200));
        {
            BoardTexture first([picture](int) { return picture; }, 4, Qt::green);
            first.setSketch("prueba");
            first.loadAhead(); // aquí se guarda el boceto
        }
        Sketches::waitForDone();
        QVERIFY(!Sketches::find("mesa|prueba").isNull());

        QSemaphore gate;
        BoardTexture second([picture, &gate](int) { gate.acquire(); return picture; }, 4, Qt::green);
        second.setSketch("prueba");
        bool done = false;
        second.preload([&] { done = true; });
        const auto shot = [&second] {
            QImage image(400, 200, QImage::Format_RGB32);
            image.fill(Qt::green);
            QPainter painter(&image);
            second.paint(&painter, QRectF(0, 0, 400, 200), 1, 1, false);
            return image;
        };
        const auto near = [](QRgb _a, const QColor& _b) {
            return qAbs(qRed(_a) - _b.red()) + qAbs(qGreen(_a) - _b.green()) + qAbs(qBlue(_a) - _b.blue()) < 40;
        };
        const auto right = [&](const QImage& _image) {
            return near(_image.pixel(80, 100), QColor(200, 40, 40)) && near(_image.pixel(320, 100), QColor(40, 40, 200));
        };
        QVERIFY(!second.ready());
        QVERIFY2(right(shot()), "mientras se lee se ve el boceto, en su lugar");
        gate.release();
        QTRY_VERIFY(done);
        for (int i = 0; i < 10; ++i) { // al fundirse, en ningún cuadro se ve otra cosa
            QVERIFY(right(shot()));
            QTest::qWait(30);
        }
    }

    void theMatLoadsFast()
    {
        // Cuánto tarda la mesa de proyectos en estar entera: la primera vez de todas (se hace) y las siguientes (se lee).
        const QString kept = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/tapete";
        QVERIFY2(kept.contains("/test_writer/"), qPrintable(kept)); // la caché de las pruebas, nunca la de Aula
        QDir(kept).removeRecursively();
        qint64 took[3] = {};
        for (qint64& one : took) {
            QElapsedTimer clock;
            clock.start();
            CuttingMat mat;
            int done = 0;
            mat.preload(75, [&] { ++done; });
            while (done < 2 && clock.elapsed() < 30000) {
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 5);
            }
            QCOMPARE(done, 2);
            one = clock.elapsed();
            Turns::line(Turns::Turn::Quiet).waitForDone();
        }
        qInfo() << "la mesa de proyectos: hacerla" << took[0] << "ms; leerla" << took[1] << "ms y" << took[2] << "ms";
    }

    void projectsOpenFast()
    {
        // Cuánto tarda en verse la pantalla de proyectos (el autor, 21-dic: «se puede mejorar el tiempo
        // de carga mucho más»): construirla, el primer cuadro y hasta que todo queda nítido. Con
        // AULA_PROYECTOS_DE=<carpeta> usa proyectos de verdad (solo los lee).
        QTemporaryDir dir;
        QSettings settings;
        settings.remove("proyectos");
        const QString real = qEnvironmentVariable("AULA_PROYECTOS_DE");
        settings.setValue("proyectos/ubicacion", real.isEmpty() ? dir.path() : real);
        Preferences::setMatColor(qEnvironmentVariable("AULA_TAPETE"));
        CuttingMat::reloadColor();
        if (real.isEmpty()) {
            for (int k = 1; k <= 12; ++k) {
                QVERIFY(ProjectFolder::create(dir.path(), QString("Proyecto %1").arg(k)).isValid());
            }
        }
        QElapsedTimer clock;
        clock.start();
        ProjectsView projects;
        projects.resize(1440, 900);
        const qint64 built = clock.elapsed();
        projects.show();
        QVERIFY(QTest::qWaitForWindowExposed(&projects));
        projects.surface()->repaint();
        const qint64 first = clock.elapsed();
        while (projects.settling() && clock.elapsed() < 20000) {
            QTest::qWait(4);
        }
        const qint64 sharp = clock.elapsed();
        qInfo() << "construir" << built << "ms, primer cuadro" << first << "ms, todo listo" << sharp << "ms";
        if (const QString out = qEnvironmentVariable("AULA_CAPTURA_PROYECTOS"); !out.isEmpty()) {
            projects.grab().save(out);
        }
        settings.remove("proyectos");
    }

    void projectsMoveFreelyAt60fps()
    {
        // En la pantalla de proyectos uno se mueve como en el corcho (el autor, 21-dic): dos dedos
        // pasean, el pellizco acerca; todo a 60 cuadros por segundo. Se mide cuadro por cuadro:
        // pasear, pellizcar (con gestos de verdad) y lo que tarda en asentarse al soltar.
        QTemporaryDir dir;
        QSettings settings;
        settings.remove("proyectos");
        settings.setValue("proyectos/ubicacion", dir.path());
        for (int k = 1; k <= 30; ++k) {
            QVERIFY(ProjectFolder::create(dir.path(), QString("Proyecto %1").arg(k)).isValid());
        }
        ProjectsView projects;
        projects.resize(1440, 900);
        projects.show();
        QVERIFY(QTest::qWaitForWindowExposed(&projects));
        QWidget* canvas = projects.surface();
        canvas->repaint();
        // Como una persona: entre que aparece la pantalla y el primer movimiento pasa al menos medio
        // segundo, y en él llegan las carpetas.
        QTest::qWait(500);
        QElapsedTimer clock;
        QVector<qint64> pan, pinch, settle;
        const auto frame = [&](QVector<qint64>& _into, const std::function<void()>& _do) {
            clock.start();
            _do();
            canvas->repaint();
            QCoreApplication::processEvents();
            _into.append(clock.nsecsElapsed() / 1000);
        };
        for (int i = 0; i < 120; ++i) {
            const QPointF delta(i < 60 ? -9 : 7, i < 60 ? -6 : 5);
            frame(pan, [&] {
                QWheelEvent wheel(QPointF(700, 450), canvas->mapToGlobal(QPointF(700, 450)), delta.toPoint(),
                                  delta.toPoint() * 2, Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
                QCoreApplication::sendEvent(canvas, &wheel);
            });
        }
        // Se pellizca sobre una carpeta: es lo que hace una persona y lo que más cuesta.
        QPointF at(700, 450);
        qreal nearest = 1e9;
        for (auto folder : projects.folders()) {
            const QPointF middle = projects.screenRect(folder).center();
            if (const qreal far = QLineF(middle, QPointF(700, 450)).length(); far < nearest) {
                nearest = far;
                at = middle;
            }
        }
        const auto gesture = [&](Qt::NativeGestureType _type, qreal _value) {
            QNativeGestureEvent event(_type, QPointingDevice::primaryPointingDevice(), 2, at,
                                      at, canvas->mapToGlobal(at), _value,
                                      QPointF(), 1);
            QCoreApplication::sendEvent(canvas, &event);
        };
        const qreal opened = projects.zoom();
        gesture(Qt::BeginNativeGesture, 0);
        for (int i = 0; i < 40; ++i) frame(pinch, [&] { gesture(Qt::ZoomNativeGesture, -0.03); });
        for (int i = 0; i < 70; ++i) frame(pinch, [&] { gesture(Qt::ZoomNativeGesture, 0.035); });
        gesture(Qt::EndNativeGesture, 0);
        QVERIFY(projects.zoom() > opened);
        // Un cuadro cada ~16 ms, como la pantalla, hasta que todo quede a su medida.
        QElapsedTimer waited;
        waited.start();
        while (projects.settling() && waited.elapsed() < 8000) {
            QTest::qWait(16 - std::min<qint64>(15, clock.elapsed()));
            frame(settle, [] {});
        }
        QVERIFY2(!projects.settling(), qPrintable(projects.settlingWhy()));
        // Ya asentado, las carpetas a la vista están a su medida (nada estirado).
        int seen = 0;
        for (auto folder : projects.folders()) {
            if (projects.rect().intersects(projects.screenRect(folder))) {
                ++seen;
                QVERIFY(std::abs(folder->lookScale() / (projects.viewCm() * projects.devicePixelRatioF()) - 1) < 0.01);
            }
        }
        QVERIFY2(seen > 0, qPrintable(QString("zoom %1, vista en %2, %3").arg(projects.zoom()).arg(projects.offset().x()).arg(projects.offset().y())));
        const auto report = [](const char* _name, QVector<qint64> _times) {
            std::sort(_times.begin(), _times.end());
            const qint64 late = std::count_if(_times.begin(), _times.end(), [](qint64 _t) { return _t > 16700; });
            qInfo().noquote() << _name << "cuadros" << _times.size() << "mediana" << _times.at(_times.size() / 2) / 1000.0
                              << "ms, p95" << _times.at(_times.size() * 95 / 100) / 1000.0 << "ms, peor"
                              << _times.last() / 1000.0 << "ms," << late << "pasan de 16,7 ms";
            return std::make_pair(_times.at(_times.size() / 2), late);
        };
        qInfo() << "el cuadro más lento al pasear fue el" << std::max_element(pan.cbegin(), pan.cend()) - pan.cbegin();
        const auto [panMedian, panLate] = report("pasear", pan);
        const auto [pinchMedian, pinchLate] = report("pellizcar", pinch);
        if (!settle.isEmpty()) {
            const auto [settleMedian, settleLate] = report("asentarse", settle);
            QVERIFY2(settleLate <= 1, "al asentarse se pierden cuadros");
            Q_UNUSED(settleMedian);
        }
        QVERIFY2(panMedian < 8000 && panLate == 0, "pasear no va a 60 fps");
        QVERIFY2(pinchMedian < 8000 && pinchLate <= 1, "pellizcar no va a 60 fps");
        settings.remove("proyectos");
    }

    void projectsZoomFilmed()
    {
        // Graba cuadro por cuadro lo que se ve al acercar y alejar en Proyectos (el autor, 21-dic:
        // «sigue habiendo problemas al hacer zoom»), como lo hace una persona: pellizcos con
        // pausas, de lejos a cerca, y ⌘ + rueda. Con AULA_ZOOM_CUADROS=<carpeta> deja los cuadros.
        const QString out = qEnvironmentVariable("AULA_ZOOM_CUADROS");
        if (out.isEmpty()) {
            QSKIP("solo con AULA_ZOOM_CUADROS");
        }
        QDir().mkpath(out);
        QTemporaryDir dir;
        QSettings settings;
        settings.remove("proyectos");
        settings.setValue("proyectos/ubicacion", dir.path());
        for (int k = 1; k <= 30; ++k) {
            const auto made = ProjectFolder::create(dir.path(), QString("Proyecto %1").arg(k));
            QVERIFY(made.isValid());
            if (k % 3 == 0) {
                QVERIFY(made.setLogline("Un cineasta busca a los amigos que perdió en la preparatoria."));
            }
        }
        QFontDatabase::addApplicationFont(":/fonts/materialdesignicons.ttf");
        ProjectsView projects;
        projects.resize(1440, 900);
        projects.show();
        QVERIFY(QTest::qWaitForWindowExposed(&projects));
        QTest::qWait(600);
        QWidget* canvas = projects.surface();
        int n = 0;
        QFile log(out + "/cuadros.txt");
        QVERIFY(log.open(QIODevice::WriteOnly | QIODevice::Text));
        const auto shoot = [&](const QString& _what) {
            QElapsedTimer t;
            t.start();
            canvas->repaint();
            QCoreApplication::processEvents();
            const qint64 us = t.nsecsElapsed() / 1000;
            projects.grab().save(QString("%1/%2.png").arg(out).arg(n, 4, 10, QChar('0')));
            log.write(QString("%1 %2 zoom %3 %4 ms\n").arg(n, 4, 10, QChar('0')).arg(_what)
                          .arg(projects.zoom(), 0, 'f', 3).arg(us / 1000.0).toUtf8());
            ++n;
        };
        const QPointF at(900, 500);
        const auto gesture = [&](Qt::NativeGestureType _type, qreal _value) {
            QNativeGestureEvent event(_type, QPointingDevice::primaryPointingDevice(), 2, at, at,
                                      canvas->mapToGlobal(at), _value, QPointF(), 1);
            QCoreApplication::sendEvent(canvas, &event);
        };
        const auto pinch = [&](int _frames, qreal _step, const QString& _what) {
            gesture(Qt::BeginNativeGesture, 0);
            for (int i = 0; i < _frames; ++i) {
                gesture(Qt::ZoomNativeGesture, _step);
                shoot(_what);
                QTest::qWait(8);
            }
            gesture(Qt::EndNativeGesture, 0);
        };
        const auto rest = [&](int _frames, const QString& _what) {
            for (int i = 0; i < _frames; ++i) {
                QTest::qWait(16);
                shoot(_what);
            }
        };
        shoot("inicio");
        pinch(30, -0.03, "alejar");
        rest(25, "quieto");
        pinch(25, 0.06, "acercar");
        rest(25, "quieto");
        pinch(20, 0.05, "acercar-mas");
        rest(40, "quieto");
        for (int i = 0; i < 20; ++i) {
            QWheelEvent wheel(at, canvas->mapToGlobal(at), QPoint(), QPoint(0, -60), Qt::NoButton,
                              Qt::ControlModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(canvas, &wheel);
            shoot("rueda-alejar");
            QTest::qWait(8);
        }
        rest(40, "quieto");
        settings.remove("proyectos");
    }

    void projectFoldersMoveLikeOnTheCork()
    {
        // Las carpetas y el post-it se arrastran a donde sea y se quedan donde se sueltan; se recuerda
        // dónde. Un clic elige (y el widget da su color); doble clic abre (el autor, 21-dic).
        QTemporaryDir dir;
        QSettings settings;
        settings.remove("proyectos");
        settings.setValue("proyectos/ubicacion", dir.path());
        for (int k = 1; k <= 3; ++k) {
            QVERIFY(ProjectFolder::create(dir.path(), QString("Mover %1").arg(k)).isValid());
        }
        QString movedPath;
        QPointF movedAt;
        {
            // Con la hoja de estilo de la app, como en la de verdad.
            const QString oldSheet = qApp->styleSheet();
            qApp->setStyleSheet(Theme::styleSheet());
            const auto restoreSheet = qScopeGuard([&oldSheet] { qApp->setStyleSheet(oldSheet); });
            ProjectsView projects;
            projects.resize(1200, 800);
            projects.show();
            QVERIFY(QTest::qWaitForWindowExposed(&projects));
            auto folder = projects.folders().first();
            movedPath = folder->path();
            QWidget* mat = projects.surface();
            const QPoint start = projects.screenRect(folder).center();
            QTest::mousePress(mat, Qt::LeftButton, {}, start);
            QVERIFY(folder->selected());
            // Elegida: el widget muestra el color de la carpeta.
            auto colorButton = projects.findChild<QToolButton*>("desplegableColor");
            QVERIFY(colorButton && colorButton->isVisibleTo(&projects));
            const QPointF from = folder->pos();
            for (int k = 1; k <= 10; ++k) {
                const QPointF at(start + QPoint(k * 30, k * 20));
                QMouseEvent move(QEvent::MouseMove, at, mat->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(mat, &move);
            }
            const QPointF before = folder->pos();
            QTest::mouseRelease(mat, Qt::LeftButton, {}, start + QPoint(300, 200));
            // Se quedó donde se soltó (el autor, 21-dic: libre, como en el corcho; sin saltar a la
            // cuadrícula).
            QCOMPARE(folder->pos(), before);
            QVERIFY(std::abs((before.x() - from.x()) * projects.viewCm() - 300) < 2);
            QVERIFY(std::abs((before.y() - from.y()) * projects.viewCm() - 200) < 2);
            movedAt = before;
            // Un color nuevo.
            const QColor mint = FolderArt::colors().at(2).first;
            auto dots = colorButton->menu()->findChildren<QToolButton*>("puntoColor");
            QVERIFY(dots.size() == FolderArt::colors().size());
            dots.at(2)->click();
            QCOMPARE(folder->color(), mint);
            // Clic en lo vacío: ya no hay nada elegido y vuelven crear y abrir, con el color del
            // tapete (el autor, 21-dic).
            QTest::mousePress(mat, Qt::LeftButton, {}, QPoint(5, 700));
            QTest::mouseRelease(mat, Qt::LeftButton, {}, QPoint(5, 700));
            QVERIFY(!folder->selected());
            QVERIFY(!colorButton->isVisibleTo(&projects));
            auto matButton = projects.findChild<QToolButton*>("desplegableTapete");
            QVERIFY(matButton && matButton->isVisibleTo(&projects));
            const QString matBefore = Preferences::matColor();
            for (auto dot : matButton->menu()->findChildren<QToolButton*>("puntoTapete")) {
                if (dot->property("tapete").toString() != matBefore) {
                    dot->click();
                }
            }
            QVERIFY(Preferences::matColor() != matBefore);
            Preferences::setMatColor(matBefore);
            projects.refreshMat();
            // Y se ven enteros, con su icono (antes la barra se quedaba con la medida del color y
            // los recortaba).
            QTest::qWait(30);
            QWidget* bar = colorButton->parentWidget()->parentWidget();
            const QImage shot = bar->grab().toImage();
            for (auto button : bar->findChildren<QToolButton*>()) {
                if (button->parentWidget()->parentWidget() != bar || button->parentWidget() == colorButton->parentWidget()) {
                    continue; // solo crear y abrir (no el color ni los de su menú)
                }
                QVERIFY(button->isVisibleTo(&projects));
                const QRect at(button->mapTo(bar, QPoint(0, 0)), button->size());
                QVERIFY2(bar->rect().contains(at), "un botón de crear o abrir queda fuera del widget");
                int light = 0;
                const qreal dpr = shot.devicePixelRatio();
                for (int y = int(at.top() * dpr); y < int(at.bottom() * dpr); ++y) {
                    for (int x = int(at.left() * dpr); x < int(at.right() * dpr); ++x) {
                        light += qGray(shot.pixel(x, y)) > 110;
                    }
                }
                QVERIFY2(light > 20, "un botón de crear o abrir no muestra su icono");
            }
            // Doble clic abre.
            QSignalSpy open(&projects, &ProjectsView::projectOpenRequested);
            const QPoint middle = projects.screenRect(folder).center();
            QTest::mouseClick(mat, Qt::LeftButton, {}, middle);
            QTest::mouseDClick(mat, Qt::LeftButton, {}, middle);
            QCOMPARE(open.count(), 1);
            QCOMPARE(open.first().first().toString(), movedPath);
            // Al volver a Proyectos (se recarga la lista), nada elegido: crear y abrir otra
            // vez, no el color de una carpeta.
            projects.hide();
            projects.reload();
            projects.show();
            QVERIFY(!colorButton->isVisibleTo(&projects));
            QVERIFY(open.count() == 1);
        }
        {
            // Al volver, la carpeta sigue donde se dejó y con su color.
            ProjectsView projects;
            projects.resize(1200, 800);
            projects.show();
            QVERIFY(QTest::qWaitForWindowExposed(&projects));
            for (auto folder : projects.folders()) {
                if (folder->path() == movedPath) {
                    QCOMPARE(folder->pos(), movedAt);
                    QCOMPARE(folder->color(), FolderArt::colors().at(2).first);
                }
            }
        }
        settings.remove("proyectos");
    }

    void deletingKeepsTheLayoutInStep()
    {
        // Borrar (letras, renglones enteros, tramos de varios párrafos) deja la paginación igual
        // que si se acomodara todo de nuevo, y rápido. Con AULA_STRESS_FILE se usa un guion real.
        QVector<Manuscript::Paragraph> script;
        const QByteArray file = qgetenv("AULA_STRESS_FILE");
        if (!file.isEmpty()) {
            QFile source(QString::fromLocal8Bit(file));
            QVERIFY(source.open(QIODevice::ReadOnly));
            script = Manuscript::parse(Manuscript::Kind::Screenplay, QString::fromUtf8(source.readAll()));
        } else {
            for (int scene = 0; scene < 30; ++scene) {
                script.append({ Block::SceneHeading, QString("INT. CASA %1 - NOCHE").arg(scene) });
                script.append({ Block::Action, QString("Acción larga que ocupa. ").repeated(scene % 6 + 1) });
                script.append({ Block::Character, "ROLÁN" });
                script.append({ Block::Dialogue, QString("Dice algo %1. ").arg(scene).repeated(scene % 9 + 2) });
                if (scene % 2) {
                    script.append({ Block::Transition, "CORTE A:" });
                }
            }
        }
        writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
        writer->setParagraphs(script, false);
        auto document = writer->document();
        auto layout = qobject_cast<ScreenplayLayout*>(document->documentLayout());
        QVERIFY(layout);
        PageView fresh;
        quint32 seed = 12345;
        const auto random = [&seed](int _max) {
            seed = seed * 1103515245u + 12345u;
            return int((seed >> 8) % quint32(std::max(1, _max)));
        };
        qint64 slowest = 0;
        const int rounds = qEnvironmentVariableIntValue("AULA_STRESS_ROUNDS") > 0
            ? qEnvironmentVariableIntValue("AULA_STRESS_ROUNDS") : 60;
        for (int round = 0; round < rounds && document->characterCount() > 50; ++round) {
            QTextCursor cursor(document);
            const int at = random(document->characterCount() - 2);
            cursor.setPosition(at);
            const int kind = random(3);
            const int length = kind == 0 ? 1 : kind == 1 ? random(40) + 1 : random(600) + 1;
            cursor.setPosition(std::min(at + length, document->characterCount() - 1),
                               QTextCursor::KeepAnchor);
            QElapsedTimer timer;
            timer.start();
            cursor.removeSelectedText();
            slowest = std::max(slowest, timer.elapsed());

            auto other = fresh.reset(Manuscript::Kind::Screenplay, "Courier New");
            other->setParagraphs(writer->paragraphs(), false);
            QCOMPARE(other->document()->blockCount(), document->blockCount());
            auto a = document->begin();
            auto b = other->document()->begin();
            for (; a.isValid(); a = a.next(), b = b.next()) {
                QVERIFY2(a.layout()->lineCount() == b.layout()->lineCount(),
                         qPrintable(QString("ronda %1, bloque %2: %3 renglones, debían ser %4")
                                        .arg(round).arg(a.blockNumber())
                                        .arg(a.layout()->lineCount()).arg(b.layout()->lineCount())));
                QVERIFY2(qAbs(a.layout()->position().y() - b.layout()->position().y()) < 0.5,
                         qPrintable(QString("ronda %1, bloque %2 «%3»: y=%4, debía ser %5")
                                        .arg(round).arg(a.blockNumber()).arg(a.text().left(30))
                                        .arg(a.layout()->position().y())
                                        .arg(b.layout()->position().y())));
            }
            QCOMPARE(layout->pageCount(),
                     qobject_cast<ScreenplayLayout*>(other->document()->documentLayout())->pageCount());
        }
        qInfo() << "borrado más lento:" << slowest << "ms";
        QVERIFY(slowest < 250);
    }

    void deletingWithKeysKeepsEditing()
    {
        // Lo mismo con teclas de verdad (borrar, suprimir, seleccionar y borrar, deshacer):
        // después de cada una, escribir una letra sigue escribiéndola.
        QVector<Manuscript::Paragraph> script;
        const QByteArray file = qgetenv("AULA_STRESS_FILE");
        if (!file.isEmpty()) {
            QFile source(QString::fromLocal8Bit(file));
            QVERIFY(source.open(QIODevice::ReadOnly));
            script = Manuscript::parse(Manuscript::Kind::Screenplay, QString::fromUtf8(source.readAll()));
        } else {
            for (int scene = 0; scene < 20; ++scene) {
                script.append({ Block::SceneHeading, QString("INT. CASA %1 - NOCHE").arg(scene) });
                script.append({ Block::Action, QString("Acción larga que ocupa. ").repeated(scene % 6 + 1) });
                script.append({ Block::Character, "ROLÁN" });
                script.append({ Block::Parenthetical, "(bajito)" });
                script.append({ Block::Dialogue, QString("Dice algo %1. ").arg(scene).repeated(scene % 9 + 2) });
                script.append({ Block::Transition, "CORTE A:" });
            }
        }
        writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
        writer->setParagraphs(script, false);
        view->focusWriter();
        auto document = writer->document();
        quint32 seed = 777;
        const auto random = [&seed](int _max) {
            seed = seed * 1103515245u + 12345u;
            return int((seed >> 8) % quint32(std::max(1, _max)));
        };
        const int rounds = qEnvironmentVariableIntValue("AULA_STRESS_ROUNDS") > 0
            ? qEnvironmentVariableIntValue("AULA_STRESS_ROUNDS") : 80;
        for (int round = 0; round < rounds; ++round) {
            auto cursor = writer->textCursor();
            cursor.setPosition(random(document->characterCount() - 1));
            writer->setTextCursor(cursor);
            const int action = random(5);
            QString what;
            if (action == 0) {
                what = "borrar";
                for (int i = random(8) + 1; i > 0; --i) key(Qt::Key_Backspace);
            } else if (action == 1) {
                what = "suprimir";
                for (int i = random(8) + 1; i > 0; --i) key(Qt::Key_Delete);
            } else if (action == 2) {
                what = "seleccionar abajo y borrar";
                for (int i = random(6) + 1; i > 0; --i) key(Qt::Key_Down, Qt::ShiftModifier);
                key(Qt::Key_Backspace);
            } else if (action == 3) {
                what = "renglón entero";
                key(Qt::Key_Home);
                key(Qt::Key_End, Qt::ShiftModifier);
                key(Qt::Key_Backspace);
                key(Qt::Key_Backspace);
            } else {
                what = "deshacer";
                key(Qt::Key_Z, Qt::ControlModifier);
            }
            const QString before = document->toPlainText();
            const int at = writer->textCursor().position();
            type("x");
            QVERIFY2(writer->hasFocus(), qPrintable(QString("ronda %1 (%2): perdió el foco").arg(round).arg(what)));
            QVERIFY2(document->toPlainText() != before,
                     qPrintable(QString("ronda %1 (%2): la «x» no entró (cursor en %3, bloque «%4»)")
                                    .arg(round).arg(what).arg(at)
                                    .arg(writer->textCursor().block().text().left(40))));
            key(Qt::Key_Backspace);
        }
    }

    /** Un vínculo pegado se ve azul y un clic lo abre (el autor, 22-dic); el texto no cambia. */
    void linksAreBlueAndOpen()
    {
        const auto urls = [](const QString& _text) {
            QStringList all;
            for (const auto& link : Links::find(_text)) {
                all << link.url;
            }
            return all.join(' ');
        };
        QCOMPARE(urls("Mira (https://es.wikipedia.org/wiki/Cine_(arte)), luego www.diez50.mx."),
                 QString("https://es.wikipedia.org/wiki/Cine_(arte) https://www.diez50.mx"));
        QCOMPARE(urls("Escribe a hola@diez50.mx, por favor"), QString("mailto:hola@diez50.mx"));
        QCOMPARE(urls("@ROLÁN no es nada, http:// tampoco, ni file:///etc/passwd"), QString());
        QVERIFY(!Links::open("file:///etc/passwd"));

        LinkCatcher catcher;
        QDesktopServices::setUrlHandler("https", &catcher, "open");
        const auto done = qScopeGuard([] { QDesktopServices::unsetUrlHandler("https"); });
        const QString url = "https://ejemplo.test/pagina";
        for (const auto kind : { Manuscript::Kind::Novel, Manuscript::Kind::Screenplay }) {
            catcher.opened.clear();
            writer = view->reset(kind, "Courier New");
            const auto type = kind == Manuscript::Kind::Novel ? Block::Paragraph : Block::Action;
            writer->setParagraphs({ { type, "Nada por aquí." }, { type, "Ver " + url + " y ya." } }, false);
            const auto block = writer->document()->lastBlock();
            QCOMPARE(block.layout()->formats().size(), 1);
            QCOMPARE(block.layout()->formats().first().start, 4);
            QCOMPARE(block.layout()->formats().first().format.foreground().color(), Links::onPaper());
            QCOMPARE(writer->paragraphs().last().text, "Ver " + url + " y ya."); // solo se ve distinto
            QVERIFY(!writer->document()->isUndoAvailable());
            const auto pointAt = [&](int _letter) {
                const auto line = block.layout()->lineAt(0);
                const QPointF at = writer->document()->documentLayout()->blockBoundingRect(block).topLeft()
                    + QPointF(line.cursorToX(_letter) + 1, line.y() + line.height() / 2);
                return view->mapFromScene(writer->mapToScene(at));
            };
            QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, pointAt(1));
            QVERIFY(catcher.opened.isEmpty());
            QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, pointAt(12));
            QCOMPARE(catcher.opened, QStringList{ url });
            // Arrastrar sobre él elige texto: no lo abre.
            QTest::mousePress(view->viewport(), Qt::LeftButton, {}, pointAt(8));
            QTest::mouseMove(view->viewport(), pointAt(14));
            QTest::mouseRelease(view->viewport(), Qt::LeftButton, {}, pointAt(14));
            QCOMPARE(catcher.opened.size(), 1);
        }
        // En las fichas (los campos de varios renglones).
        catcher.opened.clear();
        QPlainTextEdit field;
        Proofing::Field::attach(&field);
        field.resize(500, 120);
        field.setPlainText("Ver " + url);
        field.show();
        QVERIFY(QTest::qWaitForWindowExposed(&field));
        QTextCursor at(field.document());
        at.setPosition(12);
        QTest::mouseClick(field.viewport(), Qt::LeftButton, {}, field.cursorRect(at).center());
        QCOMPARE(catcher.opened, QStringList{ url });
        QTest::mouseClick(field.viewport(), Qt::LeftButton, {}, QPoint(470, 100));
        QCOMPARE(catcher.opened.size(), 1);
    }

    /** Diálogo dual (el autor, 22-dic), con las medidas de Final Draft. AULA_CAPTURA_DUAL=<png>. */
    void dualDialogueSitsSideBySide()
    {
        const auto fill = [&](int _before) {
            QVector<Manuscript::Paragraph> script{ { Block::SceneHeading, "INT. CASA - NOCHE" } };
            for (int i = 0; i < _before; ++i) {
                script.append({ Block::Action, QString("Acción %1.").arg(i) });
            }
            script += { { Block::Character, "ROLÁN" }, { Block::Dialogue, "Te dije que no vinieras, que aquí no hay nada que ver ni nadie que te espere." },
                        { Block::Character, "VIOLETA" }, { Block::Parenthetical, "(encima)" }, { Block::Dialogue, "Ya lo sé." },
                        { Block::Action, "Se quedan callados." } };
            writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
            writer->setParagraphs(script, false);
            return _before + 1; // el primer personaje
        };
        int at = fill(1);
        auto doc = writer->document();
        const auto block = [&](int _i) { return writer->document()->findBlockByNumber(_i); };
        const auto rect = [&](int _i) {
            // Lo que ocupa de verdad la letra del primer renglón.
            const auto layout = block(_i).layout();
            return layout->lineAt(0).naturalTextRect().translated(layout->position());
        };
        const auto choose = [&](int _from, int _to) {
            QTextCursor cursor(block(_from));
            cursor.setPosition(block(_to).position() + block(_to).length() - 1, QTextCursor::KeepAnchor);
            writer->setTextCursor(cursor);
        };
        const auto offered = [&] {
            QMenu menu;
            writer->addEditActions(&menu);
            for (auto action : menu.actions()) {
                if (action->text().contains("dual")) {
                    return action->text();
                }
            }
            return QString();
        };
        // Solo se ofrece con dos diálogos seguidos.
        choose(at, at + 1);
        QCOMPARE(offered(), QString());
        choose(at - 1, at + 4);
        QCOMPARE(offered(), QString());
        choose(at + 1, at + 4);
        QCOMPARE(offered(), QString("Diálogo dual"));
        choose(at, at + 4);
        const qreal before = block(at + 5).layout()->position().y();
        writer->toggleDual();
        QCOMPARE(offered(), QString("Quitar el diálogo dual"));

        // Columnas a 3,81 y 11,75 cm de la orilla; nombres centrados; los dos empiezan a la misma altura.
        const auto cm = [](qreal _points) { return qRound(_points / 72 * 254) / 100.0; };
        QCOMPARE(cm(rect(at + 1).left()), 3.81);
        QCOMPARE(cm(rect(at + 3).left()), 11.75);
        QCOMPARE(cm(rect(at + 4).left()), 11.75);
        QVERIFY(qAbs(rect(at).center().x() - 2.9375 * 72) < 1);
        QVERIFY(qAbs(rect(at + 2).center().x() - 6.0625 * 72) < 1);
        QCOMPARE(block(at).layout()->position().y(), block(at + 2).layout()->position().y());
        QVERIFY(block(at + 1).layout()->boundingRect().width() <= 2.875 * 72 + 1);
        QVERIFY(block(at + 5).layout()->position().y() < before); // ocupa menos
        // Un clic en cada columna cae en ella.
        const auto layout = doc->documentLayout();
        for (int i = at; i <= at + 4; ++i) {
            const int hit = layout->hitTest(rect(i).center(), Qt::FuzzyHit);
            QCOMPARE(doc->findBlock(hit).blockNumber(), i);
        }
        if (const QString path = qEnvironmentVariable("AULA_CAPTURA_DUAL"); !path.isEmpty()) {
            QImage image(1224, 700, QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            painter.scale(2, 2);
            view->paintPage(&painter, 0);
            painter.end();
            QVERIFY(image.save(path));
        }

        // Se guarda y se copia con su marca; escribir en una columna no la deshace; ⌘Z y ⇧⌘Z, un paso.
        QVERIFY(Manuscript::write(Manuscript::Kind::Screenplay, writer->paragraphs()).contains("VIOLETA ^"));
        writer->undo();
        QVERIFY(!Manuscript::write(Manuscript::Kind::Screenplay, writer->paragraphs()).contains("^"));
        QCOMPARE(block(at + 5).layout()->position().y(), before);
        writer->redo();
        QCOMPARE(cm(rect(at + 3).left()), 11.75);
        choose(at + 4, at + 4);
        QTest::keyClicks(view->viewport(), "x");
        QCOMPARE(cm(rect(at + 4).left()), 11.75);
        writer->undo();
        writer->toggleDual();
        QCOMPARE(offered(), QString("Diálogo dual").left(0));
        QCOMPARE(cm(rect(at + 1).left()), 6.35); // otra vez en su columna de siempre

        // Nunca se parte entre dos hojas, caiga donde caiga.
        for (int n = 14; n < 30; ++n) {
            at = fill(n);
            choose(at, at + 4);
            writer->toggleDual();
            const qreal pitch = writer->document()->pageSize().height();
            const auto page = [&](int _i, bool _end) {
                const auto text = block(_i).layout();
                const auto line = text->lineAt(_end ? text->lineCount() - 1 : 0);
                return int((text->position().y() + line.y() + line.height() / 2) / pitch);
            };
            QCOMPARE(page(at, false), page(at + 1, true));
            QCOMPARE(page(at, false), page(at + 2, false));
            QCOMPARE(page(at, false), page(at + 4, true));
            QVERIFY(page(at + 5, false) >= page(at, false));
        }
    }

    /** Una tecla recompone su párrafo, no el guion entero (con cada tipo de bloque). */
    void aKeyRecomposesOnlyItsParagraph()
    {
        QVector<Manuscript::Paragraph> script;
        for (int scene = 0; scene < 30; ++scene) {
            script.append({ Block::SceneHeading, QString("INT. CASA %1 - NOCHE").arg(scene) });
            script.append({ Block::Action, QString("Camina hacia la ventana y mira la calle vacía. ").repeated(3) });
            script.append({ Block::Shot, "PLANO DE LA CALLE" });
            script.append({ Block::Character, "ROLÁN" });
            script.append({ Block::Parenthetical, "(en voz baja)" });
            script.append({ Block::Dialogue, QString("¿Quién anda ahí a estas horas? ").repeated(3) });
            script.append({ Block::Transition, "CORTE A:" });
        }
        writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
        writer->setParagraphs(script, false);
        auto layout = qobject_cast<ScreenplayLayout*>(writer->document()->documentLayout());
        QVERIFY(layout);
        for (int number = 70; number < 77; ++number) { // un párrafo de cada tipo, a media película
            QTextCursor cursor(writer->document()->findBlockByNumber(number));
            cursor.movePosition(QTextCursor::EndOfBlock);
            cursor.insertText("a");
            QVERIFY2(layout->recomposed() >= 1 && layout->recomposed() <= 2,
                     qPrintable(QString("párrafo %1: se recompusieron %2").arg(number).arg(layout->recomposed())));
        }
    }

    /** El guion compuesto a pedacitos queda idéntico, y nunca se usa si el archivo o la letra ya son otros. */
    void aScriptComposedAheadIsTheSame()
    {
        QString text;
        for (int scene = 0; scene < 150; ++scene) {
            text += QString("INT. CASA %1 - NOCHE\n\nCamina *hacia* la ventana. %2\n\nROLÁN\n(en voz baja)\n%3\n\n")
                        .arg(scene).arg(QString("Mira la calle vacía. ").repeated(scene % 6), QString("¿Quién anda ahí? ").repeated(scene % 9 + 1));
            if (scene % 10 == 0) { // un diálogo dual
                text += "VIOLETA ^\nLo mismo digo yo, y más despacio.\n\n";
            }
        }
        const auto kind = Manuscript::Kind::Screenplay;
        const auto parsed = Manuscript::parse(kind, text);
        PageView usual;
        auto one = usual.reset(kind, "Courier New", "/a.md");
        one->setParagraphs(parsed, false);

        // A medias (se pide antes de terminar) y ya completo.
        for (const bool whole : { false, true }) {
            PageView ahead;
            ahead.composeAhead(kind, "Courier New", 12, "/a.md", text);
            QVERIFY(!ahead.writer());
            if (whole) {
                QTRY_VERIFY(ahead.aheadIsReady());
            }
            bool kept = true;
            auto two = ahead.reset(kind, "Courier New", "/a.md", &kept);
            QVERIFY(!kept);
            QVERIFY(ahead.cameWith(text));
            QVERIFY(!ahead.cameWith(text + "x"));
            QCOMPARE(Manuscript::write(kind, two->paragraphs()), Manuscript::write(kind, parsed));
            QVERIFY(!two->document()->isModified());
            QVERIFY(!two->document()->isUndoAvailable());
            QCOMPARE(ahead.layoutPageCount(), usual.layoutPageCount());
            QVERIFY(usual.layoutPageCount() > 10);
            auto a = one->document()->begin(), b = two->document()->begin();
            for (; a.isValid() && b.isValid(); a = a.next(), b = b.next()) {
                QCOMPARE(b.layout()->position(), a.layout()->position());
                QCOMPARE(b.layout()->lineCount(), a.layout()->lineCount());
                for (int i = 0; i < a.layout()->lineCount(); ++i) {
                    QCOMPARE(b.layout()->lineAt(i).textStart(), a.layout()->lineAt(i).textStart());
                    QCOMPARE(b.layout()->lineAt(i).rect(), a.layout()->lineAt(i).rect());
                }
            }
            QVERIFY(!a.isValid() && !b.isValid());
            for (const int page : { 0, 7 }) {
                const auto look = [page](PageView& _view) {
                    QImage image(612, 792, QImage::Format_ARGB32_Premultiplied);
                    image.fill(Qt::white);
                    QPainter painter(&image);
                    _view.paintPage(&painter, page);
                    return image;
                };
                QCOMPARE(look(ahead), look(usual));
            }
            // Y se sigue escribiendo como siempre.
            QTextCursor cursor(two->document()->findBlockByNumber(3));
            cursor.insertText("Ya. ");
            QVERIFY(qobject_cast<ScreenplayLayout*>(two->document()->documentLayout())->recomposed() < 20);
            cursor.document()->undo();
            QCOMPARE(Manuscript::write(kind, two->paragraphs()), Manuscript::write(kind, parsed));
        }
        // Otro archivo, otra letra u otro tamaño: hoja nueva y vacía, como si no se hubiera adelantado nada.
        PageView other;
        other.composeAhead(kind, "Courier New", 12, "/a.md", text);
        QCOMPARE(other.reset(kind, "Courier New", "/b.md")->toPlainText(), QString());
        QVERIFY(!other.cameWith(text));
        other.composeAhead(kind, "Courier New", 12, "/a.md", text);
        QCOMPARE(other.reset(kind, "Courier New", "/a.md", nullptr, 14)->toPlainText(), QString());
        QVERIFY(!other.cameWith(text));
        other.composeAhead(kind, "Courier New", 12, "/c.md", text);
        other.dropAhead();
        QCOMPARE(other.reset(kind, "Courier New", "/c.md")->toPlainText(), QString());
    }

    void pageBreaksKeepBlocksTogether()
    {
        // Muchas escenas de largo distinto: algún encabezado, personaje o acotación cae al pie.
        QVector<Manuscript::Paragraph> script;
        for (int scene = 0; scene < 40; ++scene) {
            script.append({ Block::SceneHeading, QString("INT. CASA %1 - NOCHE").arg(scene) });
            for (int i = 0; i < scene % 4 + 1; ++i) {
                script.append({ Block::Action, QString("Acción %1 que ocupa poco.").arg(i) });
            }
            script.append({ Block::Character, "ROLÁN" });
            if (scene % 3 == 0) {
                script.append({ Block::Parenthetical, "(en voz baja)" });
            }
            script.append({ Block::Dialogue, QString("Dice algo %1. ").arg(scene).repeated(scene % 5 + 1) });
            if (scene % 2) {
                script.append({ Block::Transition, "CORTE A:" });
            }
        }
        writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
        writer->setParagraphs(script, false);
        auto layout = qobject_cast<ScreenplayLayout*>(writer->document()->documentLayout());
        QVERIFY(layout);
        QVERIFY(layout->pageCount() > 3);
        const qreal pitch = writer->document()->pageSize().height();
        const auto pageOf = [&](const QTextBlock& _block, int _line) {
            const auto text = _block.layout();
            const auto line = text->lineAt(_line);
            return int((text->position().y() + line.y() + line.height() / 2) / pitch);
        };
        for (auto block = writer->document()->begin(); block.next().isValid();
             block = block.next()) {
            const auto type = PageFormat::blockType(Manuscript::Kind::Screenplay, block.blockFormat());
            const auto next = block.next();
            const auto nextType = PageFormat::blockType(Manuscript::Kind::Screenplay, next.blockFormat());
            const int lastLine = block.layout()->lineCount() - 1;
            if (type == Block::SceneHeading || type == Block::Character
                || (type == Block::Parenthetical && nextType == Block::Dialogue)) {
                QVERIFY2(pageOf(block, lastLine) == pageOf(next, 0), qPrintable(block.text()));
            }
            if (nextType == Block::Transition) {
                QVERIFY2(pageOf(block, lastLine) == pageOf(next, 0), qPrintable(next.text()));
            }
        }

        // Un diálogo que no cabe se parte con (MÁS) y (CONT.).
        QVector<Manuscript::Paragraph> longSpeech;
        for (int i = 0; i < 24; ++i) {
            longSpeech.append({ Block::Action, QString("Renglón %1.").arg(i) });
        }
        longSpeech.append({ Block::Character, "ROLÁN" });
        longSpeech.append({ Block::Dialogue, QString("Un diálogo larguísimo que no cabe. ").repeated(30) });
        writer->setParagraphs(longSpeech, false);
        const auto marks = layout->marks();
        QCOMPARE(marks.size(), 2);
        QCOMPARE(marks.at(0).text, ScreenplayLayout::moreText());
        QCOMPARE(marks.at(1).text, QString("ROLÁN (CONT.)"));
        QCOMPARE(marks.at(1).page, marks.at(0).page + 1);
        // Lo guardado no cambia: las marcas no son texto.
        QCOMPARE(writer->paragraphs().size(), longSpeech.size());
    }

    void emphasisInTheSheet()
    {
        writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
        writer->setParagraphs({ { Block::Action, "Hola mundo", { { 5, 5, Manuscript::Italic } } } },
                              false);
        QCOMPARE(writer->paragraphs().first().spans,
                 (QVector<Manuscript::Span>{ { 5, 5, Manuscript::Italic } }));

        // ⌘B sobre "Hola": negrita solo ahí.
        auto cursor = writer->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(4, QTextCursor::KeepAnchor);
        writer->setTextCursor(cursor);
        writer->toggleEmphasis(Manuscript::Bold);
        QCOMPARE(writer->paragraphs().first().spans,
                 (QVector<Manuscript::Span>{ { 0, 4, Manuscript::Bold },
                                             { 5, 5, Manuscript::Italic } }));
        // Otra vez ⌘B: se quita.
        writer->toggleEmphasis(Manuscript::Bold);
        QCOMPARE(writer->paragraphs().first().spans.size(), 1);
        writer->toggleEmphasis(Manuscript::Bold);

        // Cambiar el tipo de bloque no borra el énfasis propio.
        writer->setCurrentBlockType(Block::Dialogue);
        QCOMPARE(writer->paragraphs().first().type, Block::Dialogue);
        QCOMPARE(writer->paragraphs().first().spans.size(), 2);

        // Lo que se escriba después de ⌘U sin selección va subrayado.
        cursor = writer->textCursor();
        cursor.movePosition(QTextCursor::End);
        writer->setTextCursor(cursor);
        writer->toggleEmphasis(Manuscript::Underline);
        view->focusWriter();
        type("!!");
        const auto last = writer->paragraphs().first().spans.last();
        QCOMPARE(last.style, Manuscript::Italic | Manuscript::Underline); // hereda la itálica
        QCOMPARE(last.start, 10);
    }

    void init()
    {
        // El pellizco guarda el zoom: cada prueba empieza sin el de la anterior.
        QSettings().remove("editor/zoom");
        view = new PageView;
        writer = view->reset(Manuscript::Kind::Screenplay, "Courier New");
        writer->setParagraphs({}, false);
        view->resize(900, 700);
        view->show();
        QVERIFY(QTest::qWaitForWindowExposed(view));
        view->activateWindow();
        view->focusWriter();
    }
    void cleanup()
    {
        delete view;
    }

    void trackpadPinchZooms()
    {
        // Por la misma vía que usa macOS para el trackpad (la interfaz del sistema de ventanas),
        // no mandando el evento directo a la vista: así se prueba también la entrega.
        const qreal before = view->zoom();
        QWindow* window = view->window()->windowHandle();
        const QPointF local = view->viewport()->mapTo(view->window(), view->viewport()->rect().center());
        const QPointF global = view->window()->mapToGlobal(local);
        const auto device = QPointingDevice::primaryPointingDevice();
        QWindowSystemInterface::handleGestureEvent(window, 0, device, Qt::BeginNativeGesture, local,
                                                   global, 2);
        QWindowSystemInterface::handleGestureEventWithRealValue(
            window, 0, device, Qt::ZoomNativeGesture, 0.2, local, global, 2);
        QWindowSystemInterface::handleGestureEvent(window, 0, device, Qt::EndNativeGesture, local,
                                                   global, 2);
        QWindowSystemInterface::flushWindowSystemEvents();
        QCoreApplication::processEvents();
        QVERIFY2(view->zoom() > before * 1.1, qPrintable(QString("zoom %1 -> %2").arg(before).arg(view->zoom())));
    }

    void undoAndRedo()
    {
        type("Entra Pirro.");
        QCOMPARE(writer->paragraphs().last().text, QString("Entra Pirro."));
        writer->document()->undo();
        QVERIFY(writer->paragraphs().last().text.isEmpty());
        writer->document()->redo();
        QCOMPARE(writer->paragraphs().last().text, QString("Entra Pirro."));
    }

    /** Escribir, pegar, Intro o borrar sobre párrafos elegidos enteros: lo nuevo queda en su lugar. */
    void replacingWholeParagraphsKeepsTheirPlace()
    {
        const QVector<Manuscript::Paragraph> base{ { Block::SceneHeading, "INT. CASA - DÍA" },
                                                   { Block::Action, "Entra Pirro." },
                                                   { Block::Character, "ROLÁN" },
                                                   { Block::Dialogue, "Hola a todos." },
                                                   { Block::Action, "Se va." },
                                                   { Block::Character, "PIRRO" },
                                                   { Block::Parenthetical, "(bajito)" },
                                                   { Block::Dialogue, "Adiós." } };
        const auto select = [this](int _from, int _to) {
            auto cursor = writer->textCursor();
            cursor.setPosition(writer->document()->findBlockByNumber(_from).position());
            cursor.setPosition(writer->document()->findBlockByNumber(_to).position(),
                               QTextCursor::KeepAnchor);
            writer->setTextCursor(cursor);
        };
        const auto check = [&](const char* _what, std::function<void()> _do, const QString& _expected) {
            writer->setParagraphs(base, false);
            _do();
            QVERIFY2(dump() == _expected, qPrintable(QString("%1:\n%2").arg(_what, dump())));
            QVERIFY2(wrongLetter().isEmpty(), qPrintable(QString("%1: %2").arg(_what, wrongLetter())));
            while (writer->document()->isUndoAvailable()) {
                writer->undo();
            }
            QVERIFY2(writer->paragraphs() == base, _what);
        };
        const QString t = "11|Entra Pirro.\n12|ROLÁN\n14|%1\n11|Se va.";
        const auto tail = [&](const QString& _dialogue) {
            return "10|INT. CASA - DÍA\n" + t.arg(_dialogue) + "\n12|PIRRO\n13|(bajito)\n14|Adiós.";
        };
        check("escribir", [&] { select(3, 4); type("X"); }, tail("X"));
        QApplication::clipboard()->setText("pegado");
        check("pegar", [&] { select(3, 4); writer->paste(); }, tail("pegado"));
        check("Intro", [&] { select(3, 4); key(Qt::Key_Return); }, tail(""));
        check("borrar", [&] { select(3, 4); key(Qt::Key_Backspace); },
              "10|INT. CASA - DÍA\n11|Entra Pirro.\n12|ROLÁN\n11|Se va.\n12|PIRRO\n13|(bajito)\n14|Adiós.");
        check("varios", [&] { select(1, 4); type("X"); },
              "10|INT. CASA - DÍA\n11|X\n11|Se va.\n12|PIRRO\n13|(bajito)\n14|Adiós.");
        check("acotación", [&] { select(6, 7); type("X"); },
              "10|INT. CASA - DÍA\n11|Entra Pirro.\n12|ROLÁN\n14|Hola a todos.\n11|Se va.\n12|PIRRO\n13|(X)\n14|Adiós.");
        check("todo", [&] { key(Qt::Key_A, Qt::ControlModifier); type("X"); }, "10|X");
        // Al juntar dos párrafos, el que se pega toma la letra del de arriba (no se queda en negritas).
        check("juntar", [&] { select(1, 1); key(Qt::Key_Backspace); },
              "10|INT. CASA - DÍAEntra Pirro.\n12|ROLÁN\n14|Hola a todos.\n11|Se va.\n12|PIRRO\n13|(bajito)\n14|Adiós.");
        check("juntar hacia abajo", [&] { select(2, 2); key(Qt::Key_End); key(Qt::Key_Delete); },
              "10|INT. CASA - DÍA\n11|Entra Pirro.\n12|ROLÁNHola a todos.\n11|Se va.\n12|PIRRO\n13|(bajito)\n14|Adiós.");
    }

    /** Lo que se ve es lo que se pintaría de cero: nada se queda viejo al mover el cursor o seleccionar. */
    void theScreenNeverShowsStalePaint()
    {
        QVector<Manuscript::Paragraph> script;
        for (int i = 0; i < 60; ++i) {
            script.append({ Block::Action, "Rolán termina de meter las cosas a su mochila y cierra el "
                                           "casillero ques mira." });
            script.append({ Block::Character, "PIRRO" });
            script.append({ Block::Dialogue, "Hablé con Frutos, y no quiere." });
        }
        writer->setParagraphs(script, false);
        WritingAids aids;
        aids.highlightLine = true;
        aids.spelling = true;
        view->setAids(aids);
        QApplication::setCursorFlashTime(0);
        const auto shown = [this] {
            return view->backingStore()->handle()->toImage().convertToFormat(QImage::Format_RGB32);
        };
        const auto fresh = [this] { return view->grab().toImage().convertToFormat(QImage::Format_RGB32); };
        auto viewport = view->viewport();
        QRandomGenerator random(3);
        for (int n = 0; n < 60; ++n) {
            const QPoint at(150 + random.bounded(500), 30 + random.bounded(viewport->height() - 60));
            switch (n % 4) {
            case 0: QTest::mouseClick(viewport, Qt::LeftButton, {}, at); break;
            case 1: QTest::mouseDClick(viewport, Qt::LeftButton, {}, at); break;
            case 2: key(random.bounded(2) ? Qt::Key_Down : Qt::Key_Up); break;
            case 3: key(Qt::Key_Down, Qt::ShiftModifier); break;
            }
            QTest::qWait(20);
            const QImage a = shown();
            const QImage b = fresh();
            int different = 0;
            for (int y = 0; y < std::min(a.height(), b.height()); ++y) {
                for (int x = 0; x < std::min(a.width(), b.width()); ++x) {
                    const QRgb p = a.pixel(x, y);
                    const QRgb q = b.pixel(x, y);
                    different += std::abs(qRed(p) - qRed(q)) + std::abs(qGreen(p) - qGreen(q))
                            + std::abs(qBlue(p) - qBlue(q))
                        > 30;
                }
            }
            QVERIFY2(different <= 8, qPrintable(QString("paso %1: %2 puntos viejos").arg(n).arg(different)));
        }
        QApplication::setCursorFlashTime(1000);
    }

    /** Seleccionar nunca deja texto sin pintar: lo de fuera queda igual, lo de dentro en claro. */
    void selectingNeverHidesText()
    {
        writer->setParagraphs({ { Block::Action, "Rolán termina de meter las cosas a su mochila y cierra el "
                                                 "casillero. Luego mira el pasillo vacío, espera a que suene la "
                                                 "campana y se va sin decir nada a nadie." },
                                { Block::Character, "PIRRO" },
                                { Block::Dialogue, "Hablé con Frutos." } },
                              false);
        const auto layout = writer->document()->documentLayout();
        const int length = writer->document()->characterCount() - 1;
        const auto paint = [&](int _from, int _to, qreal _zoom, const QRectF& _clip) {
            QImage image(QSize(int(612 * _zoom), int(200 * _zoom)), QImage::Format_RGB32);
            image.fill(Qt::yellow);
            QPainter painter(&image);
            painter.scale(_zoom, _zoom);
            painter.translate(0, -60);
            painter.setClipRect(_clip);
            QAbstractTextDocumentLayout::PaintContext context;
            context.clip = _clip;
            context.palette.setColor(QPalette::Text, Qt::black);
            if (_from < _to) {
                QAbstractTextDocumentLayout::Selection selection;
                selection.cursor = QTextCursor(writer->document());
                selection.cursor.setPosition(_from);
                selection.cursor.setPosition(_to, QTextCursor::KeepAnchor);
                selection.format.setBackground(Qt::blue);
                selection.format.setForeground(Qt::white);
                context.selections = { selection };
            }
            layout->draw(&painter, context);
            return image;
        };
        QRandomGenerator random(11);
        for (int n = 0; n < 300; ++n) {
            const qreal zoom = QList<qreal>{ 1, 1.25, 1.6, 1.84, 2 }.at(n % 5);
            const int from = random.bounded(length - 1);
            const int to = from + 1 + random.bounded(length - from);
            // Lo que la pantalla pide repintar: una franja cualquiera, entera o a medias.
            const QRectF clip(0, 60 + random.bounded(60.0), 612, 8 + random.bounded(120.0));
            const QImage plain = paint(0, 0, zoom, clip);
            const QImage marked = paint(from, to, zoom, clip);
            int lost = 0; // tinta que se ve sin selección y, fuera de lo azul, ya no
            int dark = 0; // tinta negra encima de lo azul
            for (int y = 0; y < plain.height(); ++y) {
                for (int x = 1; x < plain.width() - 1; ++x) {
                    const QColor before = plain.pixelColor(x, y);
                    const QColor after = marked.pixelColor(x, y);
                    const bool inBlue = marked.pixelColor(x - 1, y).blue() > 200
                        || marked.pixelColor(x + 1, y).blue() > 200 || after.blue() > 60;
                    if (before.red() < 60 && after.red() > 200 && after.blue() < 60 && !inBlue) {
                        ++lost;
                    }
                    if (after.lightness() < 40 && marked.pixelColor(x - 1, y) == QColor(Qt::blue)
                        && marked.pixelColor(x + 1, y) == QColor(Qt::blue)) {
                        ++dark;
                    }
                }
            }
            QVERIFY2(lost == 0 && dark == 0,
                     qPrintable(QString("de %1 a %2, zoom %3: %4 perdidos, %5 negros")
                                    .arg(from).arg(to).arg(zoom).arg(lost).arg(dark)));
        }
        const QImage all = paint(0, length, 1, QRectF(0, 0, 612, 792));
        int blue = 0;
        for (int y = 0; y < all.height(); ++y) {
            for (int x = 0; x < all.width(); ++x) {
                blue += all.pixelColor(x, y) == QColor(Qt::blue);
            }
        }
        QVERIFY(blue > 5000); // sí se pintó la selección
    }

    /** Seleccionar con el ratón algo que está casi en la orilla no mueve la hoja. */
    void selectingWithTheMouseKeepsThePageStill()
    {
        QVector<Manuscript::Paragraph> script;
        for (int i = 0; i < 200; ++i) {
            script.append({ Block::Action, "Rolán termina de meter las cosas a su mochila y cierra el casillero." });
        }
        writer->setParagraphs(script, false);
        QCoreApplication::processEvents();
        auto bar = view->verticalScrollBar();
        bar->setValue(bar->maximum() / 2);
        const int still = bar->value();
        for (const int y : { 12, 40, view->viewport()->height() - 12 }) {
            // El renglón con texto más cercano a esa altura.
            QPoint at;
            for (int d = 0; d < 60 && at.isNull(); ++d) {
                const QPoint point(view->viewport()->width() / 2, y > 100 ? y - d : y + d);
                const int hit = writer->document()->documentLayout()->hitTest(
                    writer->mapFromScene(view->mapToScene(point)), Qt::ExactHit);
                if (hit >= 0) {
                    at = point;
                }
            }
            QVERIFY(!at.isNull());
            const int expected = writer->document()->documentLayout()->hitTest(
                writer->mapFromScene(view->mapToScene(at)), Qt::FuzzyHit);
            QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at);
            QCOMPARE(bar->value(), still);
            QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at);
            QCoreApplication::processEvents();
            QCOMPARE(bar->value(), still);
            const auto cursor = writer->textCursor();
            QVERIFY(cursor.hasSelection());
            QVERIFY(cursor.selectionStart() <= expected && cursor.selectionEnd() >= expected);
            QTest::qWait(QApplication::doubleClickInterval() + 20); // que no cuente como triple
        }
        // Escribiendo, en cambio, la hoja sí sigue al cursor.
        bar->setValue(0);
        auto cursor = writer->textCursor();
        cursor.movePosition(QTextCursor::End);
        writer->setTextCursor(cursor);
        type("a");
        QTRY_VERIFY(bar->value() > still);
    }

    /** Triple clic en un párrafo: el tipo que se ve y el que se cambia son los del elegido. */
    void selectedParagraphKeepsItsOwnType()
    {
        Manuscript::Paragraph action{ Block::Action, "Entra Pirro." };
        action.spans = { { 0, 5, Manuscript::Italic } };
        writer->setParagraphs({ action,
                                { Block::Character, "ROLÁN" },
                                { Block::Dialogue, "Hola." },
                                { Block::Action, "Se va." } },
                              false);
        const auto types = [this] {
            QVector<Block> result;
            for (const auto& p : writer->paragraphs()) {
                result.append(p.type);
            }
            return result;
        };
        auto inside = writer->textCursor();
        inside.setPosition(3);
        writer->setTextCursor(inside);
        const QRectF line = writer->cursorRect();
        const QPoint at = view->mapFromScene(writer->mapToScene(line.center()));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, at);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, at);
        // Qt deja el cursor al principio del siguiente: ahí estaba la confusión.
        QVERIFY(writer->textCursor().selectedText().startsWith("Entra Pirro."));
        QCOMPARE(writer->textCursor().position(), writer->document()->findBlockByNumber(1).position());
        QCOMPARE(writer->currentBlockType(), Block::Action);

        writer->setCurrentBlockType(Block::Dialogue);
        QCOMPARE(types(), (QVector<Block>{ Block::Dialogue, Block::Character, Block::Dialogue, Block::Action }));
        QCOMPARE(writer->paragraphs().first().spans.size(), 1); // la itálica se queda
        QVERIFY(writer->textCursor().hasSelection());
        writer->undo();
        QCOMPARE(types(), (QVector<Block>{ Block::Action, Block::Character, Block::Dialogue, Block::Action }));

        // Varios a la vez, elegidos de abajo hacia arriba: cambian todos, y solo ellos.
        auto cursor = writer->textCursor();
        cursor.setPosition(writer->document()->findBlockByNumber(2).position() + 2);
        cursor.setPosition(2, QTextCursor::KeepAnchor);
        writer->setTextCursor(cursor);
        writer->setCurrentBlockType(Block::Transition);
        QCOMPARE(types(), (QVector<Block>{ Block::Transition, Block::Transition, Block::Transition, Block::Action }));
        QCOMPARE(writer->paragraphs().first().spans.size(), 1);
        writer->undo();
        QCOMPARE(types(), (QVector<Block>{ Block::Action, Block::Character, Block::Dialogue, Block::Action }));
    }

    void autoCorrectWhileTyping()
    {
        WritingAids aids;
        aids.ellipsis = true;
        aids.emDash = true;
        aids.quotes = WritingAids::Quotes::Latin;
        view->setAids(aids);
        writer->setCurrentBlockType(Block::Action);
        type("Dijo  \"hola\"... -- y se fue. EStaba solo.");
        QCOMPARE(writer->paragraphs().last().text, QString("Dijo «hola»… — y se fue. Estaba solo."));
    }

    void proofingFindsSpellingAndPunctuation()
    {
        QVERIFY(Spelling::instance().load("es-MX"));
        writer->setParagraphs({ { Block::Action, "Violeta le pasa un audifono a Rolán ,sin mirarlo." },
                                { Block::Character, "ROLÁN" },
                                { Block::Dialogue, "Luego luego te pones así." } },
                              false);
        WritingAids aids;
        aids.knownWords = { "VIOLETA", "ROLAN" };
        view->setAids(aids);
        const auto action = writer->issuesFor(writer->document()->firstBlock());
        QStringList found;
        for (const auto& issue : action) {
            found << writer->document()->firstBlock().text().mid(issue.start, issue.length);
        }
        QCOMPARE(found, QStringList({ "audifono", " ", "," }));
        // El diálogo repite a propósito; el personaje no se revisa.
        QCOMPARE(writer->issueCount(), 3);
        aids.spelling = false;
        view->setAids(aids);
        QCOMPARE(writer->issueCount(), 2);
    }

    void punctuationIsUnderlinedLikeAWord()
    {
        // Un aviso en un espacio o una coma se subraya con la palabra de al lado: la misma
        // onda que la ortografía, no una mancha.
        const QString text = "Le pasa el vaso a Rolán ,sin mirarlo.";
        auto spanOf = [&](int _start, int _length) {
            TextIssue issue;
            issue.kind = TextIssue::Kind::Punctuation;
            issue.start = _start;
            issue.length = _length;
            const auto span = Proofing::displaySpan(text, issue);
            return text.mid(span.first, span.second);
        };
        const int comma = int(text.indexOf(','));
        QCOMPARE(spanOf(comma - 1, 1), QString("Rolán ,"));
        QCOMPARE(spanOf(comma, 1), QString("Rolán ,sin"));
        QCOMPARE(spanOf(3, 1), QString("pasa")); // una letra: su palabra entera
        QCOMPARE(spanOf(0, 2), QString("Le"));
        TextIssue spelling;
        spelling.start = 3;
        spelling.length = 4;
        QCOMPARE(Proofing::displaySpan(text, spelling), qMakePair(3, 4));
    }

    void theMenuHasEveryIssueOfTheWord()
    {
        // El autor, 22-dic: el menú a veces salía sin sugerencias. Un aviso azul que empezaba antes tapaba al rojo.
        QVERIFY(Spelling::instance().load("es-MX"));
        const QString text = "Hola .audifono nuevo";
        const auto word = int(text.indexOf("audifono"));
        TextIssue blue, red;
        blue.kind = TextIssue::Kind::Punctuation;
        blue.start = word - 1;
        blue.length = 1;
        blue.message = "Falta un espacio";
        blue.hasReplacement = true;
        blue.replacement = ". ";
        red.kind = TextIssue::Kind::Spelling;
        red.start = word;
        red.length = 8;
        const auto found = Proofing::issuesAt(text, { blue, red }, word + 3);
        QCOMPARE(found.size(), 2);
        QCOMPARE(found.first().kind, TextIssue::Kind::Spelling);
        QMenu menu;
        QStringList put;
        Proofing::fillMenu(&menu, text, found, [&](const TextIssue& _issue, const QString& _new) {
            put << QString::number(_issue.start) + _new; }, [](const TextIssue&) {}, [] {});
        QStringList labels;
        for (auto action : menu.actions()) {
            labels << action->text();
        }
        const int at = int(labels.indexOf("audífono"));
        QVERIFY2(at >= 0, qPrintable(labels.join(" | ")));
        menu.actions().at(at)->trigger();
        QCOMPARE(put, QStringList({ QString::number(word) + "audífono" }));
        // Las ondas no se enciman: la roja en su palabra, la azul a su lado.
        for (const auto& a : Proofing::marks(text, { blue, red })) {
            QVERIFY(a.kind == TextIssue::Kind::Spelling || a.start + a.length <= word || a.start >= word + 8);
        }
    }

    void shadowsHoldStillWhileZooming()
    {
        // El autor, 22-dic: «que las sombras no tengan flicker al hacer zoom in, zoom out». Cuadro por cuadro, la sombra
        // de cada carpeta contra el tapete solo: cambia parejo con el zoom, nunca se oscurece y se aclara.
        QTemporaryDir dir;
        QSettings settings;
        settings.remove("proyectos");
        settings.setValue("proyectos/ubicacion", dir.path());
        for (int k = 1; k <= 4; ++k) {
            QVERIFY(ProjectFolder::create(dir.path(), QString("Proyecto %1").arg(k)).isValid());
        }
        ProjectsView projects;
        projects.resize(1300, 850);
        projects.show();
        QVERIFY(QTest::qWaitForWindowExposed(&projects));
        QTRY_VERIFY_WITH_TIMEOUT((projects.grab(), !projects.settling()), 15000);
        for (int i = 0; i < 40; ++i) { // que termine de aparecer lo que se acaba de dibujar
            projects.grab();
            QTest::qWait(10);
        }
        auto canvas = projects.surface();
        auto view = dynamic_cast<BoardView*>(canvas->parentWidget());
        QVERIFY(view);
        const auto folders = projects.folders();
        const QPointF center = view->mapToScene(canvas->rect().center());
        const qreal start = view->zoom();
        QVector<qreal> path;
        for (int i = 0; i <= 70; ++i) { // acercar, alejar y volver
            path << start * std::pow(3.0, i / 70.0);
        }
        for (int i = 0; i <= 110; ++i) {
            path << start * 3.0 * std::pow(0.15, i / 110.0);
        }
        for (int i = 0; i <= 50; ++i) {
            path << start * 0.45 * std::pow(2.2, i / 50.0);
        }
        path << QVector<qreal>(30, path.last()); // quieta: llega la exacta
        QVector<QVector<qreal>> shades(folders.size());
        for (const qreal zoom : path) {
            view->setView(center, zoom);
            const QImage with = canvas->grab().toImage();
            for (auto folder : folders) {
                folder->setOpacity(0);
            }
            const QImage bare = canvas->grab().toImage();
            for (auto folder : folders) {
                folder->setOpacity(1);
            }
            for (int k = 0; k < folders.size(); ++k) {
                const QSizeF size = folders[k]->sizeCm();
                const QRectF band(size.width() * 0.3, size.height() + 0.06, size.width() * 0.4, 1.0);
                const QRectF there = view->viewportTransform().mapRect(folders[k]->mapRectToScene(band));
                shades[k] << (QRectF(canvas->rect()).contains(there) ? shadeOf(with, bare, there) : -1);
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
            qInfo().noquote() << QStringLiteral("carpeta: la sombra brinca %1 % en el cuadro %2").arg(worst * 100, 0, 'f', 1).arg(at) << line;
            QVERIFY2(worst < 0.03, qPrintable(QStringLiteral("la sombra brinca %1 % en el cuadro %2").arg(worst * 100, 0, 'f', 1).arg(at)));
        }
    }

    void draggingOnTheMatChoosesAnArea()
    {
        // Como en el escritorio (el autor, 22-dic): se arrastra desde lo vacío y se eligen varias carpetas, que se mueven y se
        // pintan juntas, con un solo ⌘Z. Y a 60 cuadros.
        QTemporaryDir dir;
        QSettings settings;
        settings.remove("proyectos");
        settings.setValue("proyectos/ubicacion", dir.path());
        for (int k = 1; k <= 12; ++k) {
            QVERIFY(ProjectFolder::create(dir.path(), QString("Proyecto %1").arg(k)).isValid());
        }
        ProjectsView projects;
        projects.resize(1440, 900);
        projects.show();
        QVERIFY(QTest::qWaitForWindowExposed(&projects));
        QWidget* canvas = projects.surface();
        QElapsedTimer waited;
        waited.start();
        do {
            QTest::qWait(30);
        } while (projects.settling() && waited.elapsed() < 8000);
        const auto send = [&](QEvent::Type _type, const QPoint& _at, Qt::MouseButton _button, Qt::KeyboardModifiers _keys = {}) {
            QMouseEvent event(_type, QPointF(_at), canvas->mapToGlobal(QPointF(_at)), _button,
                              _type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, _keys);
            QCoreApplication::sendEvent(canvas, &event);
        };
        QVector<qint64> frames;
        const auto drag = [&](const QPoint& _from, const QPoint& _to, int _steps) {
            send(QEvent::MouseButtonPress, _from, Qt::LeftButton);
            for (int i = 1; i <= _steps; ++i) {
                QElapsedTimer clock;
                clock.start();
                send(QEvent::MouseMove, _from + (_to - _from) * i / _steps, Qt::NoButton);
                canvas->repaint(); // la vista entera: más de lo que cuesta de verdad
                frames.append(clock.nsecsElapsed() / 1000);
                QCoreApplication::processEvents();
            }
            QElapsedTimer clock;
            clock.start();
            send(QEvent::MouseButtonRelease, _to, Qt::LeftButton);
            QCoreApplication::processEvents();
            frames.append(clock.nsecsElapsed() / 1000);
        };
        const auto chosen = [&] {
            QList<ProjectFolderItem*> list;
            for (auto folder : projects.folders()) {
                if (folder->selected()) list << folder;
            }
            return list;
        };
        drag(QPoint(1435, 895), QPoint(4, 34), 60);
        QCOMPARE(chosen().size(), 12);
        if (const QString out = qEnvironmentVariable("AULA_CAPTURA_AREA"); !out.isEmpty()) {
            send(QEvent::MouseButtonPress, QPoint(1435, 895), Qt::LeftButton);
            send(QEvent::MouseMove, QPoint(500, 300), Qt::NoButton);
            projects.grab().save(out);
            send(QEvent::MouseButtonRelease, QPoint(500, 300), Qt::LeftButton);
            drag(QPoint(1435, 895), QPoint(4, 34), 6);
        }
        // Se toma una y van todas.
        QHash<ProjectFolderItem*, QPointF> before;
        for (auto folder : projects.folders()) before.insert(folder, folder->pos());
        const QPoint middle = projects.screenRect(projects.folders().first()).center();
        drag(middle, middle + QPoint(70, 45), 40);
        QPointF by = projects.folders().first()->pos() - before.value(projects.folders().first());
        QVERIFY(by.x() > 0 && by.y() > 0);
        for (auto folder : projects.folders()) {
            QVERIFY(QLineF(folder->pos(), before.value(folder) + by).length() < 0.01);
        }
        QCOMPARE(chosen().size(), 12);
        projects.travel(true);
        QTest::qWait(700);
        for (auto folder : projects.folders()) {
            QVERIFY(QLineF(folder->pos(), before.value(folder)).length() < 0.01);
        }
        // Un clic sin arrastrar en una deja solo esa; ⇧ y clic suma.
        send(QEvent::MouseButtonPress, middle, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, middle, Qt::LeftButton);
        QCOMPARE(chosen().size(), 1);
        const QPoint other = projects.screenRect(projects.folders().at(1)).center();
        send(QEvent::MouseButtonPress, other, Qt::LeftButton, Qt::ShiftModifier);
        send(QEvent::MouseButtonRelease, other, Qt::LeftButton, Qt::ShiftModifier);
        QCOMPARE(chosen().size(), 2);
        // Un clic en lo vacío suelta todo.
        send(QEvent::MouseButtonPress, QPoint(1435, 895), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, QPoint(1435, 895), Qt::LeftButton);
        QCOMPARE(chosen().size(), 0);
        std::sort(frames.begin(), frames.end());
        qInfo() << "área y arrastre: mediana" << frames.at(frames.size() / 2) << "µs, p95" << frames.at(frames.size() * 95 / 100)
                << "µs, peor" << frames.last() << "µs";
        QVERIFY(frames.at(frames.size() * 95 / 100) < 16700);
        settings.remove("proyectos");
    }

    void fieldsAreProofedToo()
    {
        QVERIFY(Spelling::instance().load("es-MX"));
        Proofing::Settings settings;
        settings.knownWords = { "PIRRO" };
        Proofing::setSettings(settings);

        QPlainTextEdit plain;
        plain.setPlainText("Pirro vive en Tijuana.\nCompra un audifono nuevo.");
        Proofing::Field::attach(&plain);
        auto field = Proofing::Field::of(&plain);
        QVERIFY(field);
        auto issues = field->issues();
        QCOMPARE(issues.size(), 1);
        QCOMPARE(plain.toPlainText().mid(issues.first().start, issues.first().length),
                 QString("audifono"));

        QLineEdit line("Una pelicula sobre el olvido");
        Proofing::Field::attach(&line);
        issues = Proofing::Field::of(&line)->issues();
        QCOMPARE(issues.size(), 1);
        QCOMPARE(line.text().mid(issues.first().start, issues.first().length), QString("pelicula"));

        settings.spelling = false;
        Proofing::setSettings(settings);
        QVERIFY(Proofing::Field::of(&line)->issues().isEmpty());
    }

    void comparedVersionSavesToItsOwnFile()
    {
        QTemporaryDir dir;
        auto project = ProjectFolder::create(dir.path(), "Guion", Manuscript::Kind::Screenplay);
        const QString first = project.currentScreenplayFile();
        project.writeDocument(first, "INT. CASA - DÍA\n\nRolán entra.\n");
        const auto second = project.addVersion(first, "V.2.0");
        QVERIFY(!second.file.isEmpty());

        ComparePane pane;
        pane.resize(700, 600);
        pane.show();
        QVERIFY(QTest::qWaitForWindowExposed(&pane));
        QVERIFY(pane.open(project, second.file, "Courier New"));
        QCOMPARE(pane.file(), second.file);
        pane.view()->focusWriter();
        auto compared = pane.view()->writer();
        auto cursor = compared->textCursor();
        cursor.movePosition(QTextCursor::End);
        compared->setTextCursor(cursor);
        QTest::keyClicks(pane.view()->viewport(), " Se sienta.");
        QVERIFY(pane.saveNow());

        // Lo escrito a la derecha va a su versión; la otra no se toca.
        QVERIFY(project.readDocument(second.file).contains("Rolán entra. Se sienta."));
        QVERIFY(!project.readDocument(first).contains("Se sienta."));
        pane.close();
        QVERIFY(pane.file().isEmpty());
    }

    void emptyParentheticalToDialogue()
    {
        type("rolan");
        writer->setCurrentBlockType(Block::Character);
        key(Qt::Key_Tab);
        key(Qt::Key_Tab);
        const auto ps = writer->paragraphs();
        QCOMPARE(ps.last().type, Block::Dialogue);
        QCOMPARE(ps.last().text, QString());
    }

    void suggestionsRankAndFilter()
    {
        const QStringList used = { "ROLÁN", "PIRRO", "ROLÁN", "ROSA" };
        QCOMPARE(Suggestions::names(used, { "Rocío", "Violeta" }, "ro"),
                 QStringList({ "ROLÁN", "ROSA", "ROCÍO" })); // los que hablan, primero
        QCOMPARE(Suggestions::names(used, {}, "ROLAN"), QStringList()); // ya está completo
        QCOMPARE(Suggestions::extensions({ "O.C.", "O.C.", "V.O." }, "").mid(0, 3),
                 QStringList({ "O.C.", "V.O.", "O.S." }));
        QCOMPARE(Suggestions::extensions({}, "v"), QStringList({ "V.O." }));
    }

    void characterLineSuggests()
    {
        type("int. casa - noche");
        key(Qt::Key_Return);
        type("Entra.");
        key(Qt::Key_Tab);
        type("ROLÁN (O.C.)");
        key(Qt::Key_Return);
        type("Hola.");
        key(Qt::Key_Return);
        writer->setCurrentBlockType(Block::Character);
        type("ro");
        key(Qt::Key_Tab); // elige ROLÁN de la lista
        QCOMPARE(writer->textCursor().block().text(), QString("ROLÁN"));
        type(" (");
        key(Qt::Key_Return); // elige (O.C.), la que ya se usa
        QCOMPARE(writer->textCursor().block().text(), QString("ROLÁN (O.C.)"));
        QCOMPARE(writer->currentBlockType(), Block::Character);
        key(Qt::Key_Return); // sin lista: pasa al diálogo
        QCOMPARE(writer->currentBlockType(), Block::Dialogue);
    }

    /** Con el nombre seleccionado, escribir encima también sugiere, y elegir no deja restos. */
    void suggestionsOverASelection()
    {
        type("int. casa - noche");
        key(Qt::Key_Return);
        key(Qt::Key_Tab);
        type("PIRRO");
        key(Qt::Key_Return);
        type("Hola.");
        key(Qt::Key_Return);
        writer->setCurrentBlockType(Block::Character);
        type("ROLÁN");
        key(Qt::Key_Home, Qt::ShiftModifier);
        QCOMPARE(writer->textCursor().selectedText(), QString("ROLÁN"));
        type("pi");
        key(Qt::Key_Tab);
        QCOMPARE(writer->textCursor().block().text(), QString("PIRRO"));
        QCOMPARE(writer->currentBlockType(), Block::Character);
        key(Qt::Key_Escape);
        key(Qt::Key_Return);
        QCOMPARE(writer->currentBlockType(), Block::Dialogue);
    }

    void tabCyclesEmptyLine()
    {
        // Línea vacía: Tab pasa de acción a personaje, de personaje a transición y vuelve.
        type("Entra.");
        key(Qt::Key_Return);
        QCOMPARE(writer->currentBlockType(), Block::Action);
        key(Qt::Key_Tab);
        QCOMPARE(writer->currentBlockType(), Block::Character);
        key(Qt::Key_Tab);
        QCOMPARE(writer->currentBlockType(), Block::Transition);
        key(Qt::Key_Tab);
        QCOMPARE(writer->currentBlockType(), Block::Action);
    }

    void screenplayFlow()
    {
        type("int. casa - noche");
        key(Qt::Key_Return);
        type("Entra.");
        key(Qt::Key_Tab);
        type("rolan");
        key(Qt::Key_Tab);
        type("en voz baja");
        key(Qt::Key_Return);
        type("Hola.");
        key(Qt::Key_Return);
        key(Qt::Key_Return);
        type("ext. jardin - dia");
        key(Qt::Key_Return);
        type("Amanece.");
        key(Qt::Key_Return);
        key(Qt::Key_9, Qt::ControlModifier);
        type("corte a:");
        const auto ps = writer->paragraphs();
        const QString d = dump();
        qInfo().noquote() << d;
        QCOMPARE(ps.size(), 8);
        QCOMPARE(ps.at(0).type, Block::SceneHeading);
        QCOMPARE(ps.at(0).text, QString("int. casa - noche"));
        QCOMPARE(ps.at(1).type, Block::Action);
        QCOMPARE(ps.at(2).type, Block::Character);
        QCOMPARE(ps.at(3).type, Block::Parenthetical);
        QCOMPARE(ps.at(3).text, QString("(en voz baja)"));
        QCOMPARE(ps.at(4).type, Block::Dialogue);
        QCOMPARE(ps.at(4).text, QString("Hola."));
        QCOMPARE(ps.at(5).type, Block::SceneHeading);
        QCOMPARE(ps.at(6).type, Block::Action);
        Q_UNUSED(d)
    }
};

QTEST_MAIN(TestWriter)
#include "test_writer.moc"

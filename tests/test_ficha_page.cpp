#include "document/statistics.h"
#include "editor/film_view.h"
#include "editor/statistics_page.h"
#include <QSignalSpy>
#include "editor/ficha_page.h"
#include "editor/credential.h"
#include "storage/project_folder.h"
#include "theme/app_style.h"
#include "theme/theme.h"

#include <QApplication>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QStandardPaths>
#include <QToolButton>
#include <QTemporaryDir>
#include <QtTest>
#include <QHeaderView>
#include <QHelpEvent>
#include <QToolTip>
#include <QPushButton>
#include <QTableWidget>

/** La ficha en pantalla: al cambiar de una a otra no se ve a medio acomodar. */
class TestFichaPage : public QObject
{
    Q_OBJECT

    /** Dónde está cada cosa visible de la ficha, en coordenadas de la página. */
    static QStringList places(const FichaPage& _page)
    {
        QStringList result;
        const auto widgets = _page.findChildren<QWidget*>();
        for (auto widget : widgets) {
            if (!widget->isVisible()) {
                continue;
            }
            const QPoint at = widget->mapTo(&_page, QPoint());
            result << QString("%1 %2,%3 %4x%5")
                          .arg(widget->metaObject()->className())
                          .arg(at.x()).arg(at.y()).arg(widget->width()).arg(widget->height());
        }
        return result;
    }

    static void load(FichaPage& _page, const QString& _name, int _scenes)
    {
        const QString text = QString("---\nrol: principal\nedad: 18\ngenero: masculino\n---\n\n"
                                     "# %1\n\n## Descripción larga\n\n%2\n")
                                 .arg(_name, QString("Viaja con su escuela a la ciudad. ").repeated(12));
        QVector<QPair<int, QString>> scenes;
        for (int i = 1; i <= _scenes; ++i) {
            scenes.append({ i, "INT. CASA - NOCHE" });
        }
        _page.setFicha(Ficha::Type::Character, _name, text, "En 12 escenas");
        _page.setScenes(scenes);
    }

private slots:
    /**
     * La línea del tiempo del guion: cada escena se puede señalar y abrir, sin salirse de la tira.
     * AULA_PELICULA_DE=<guion.md> usa un guion de verdad y AULA_CAPTURA_PELICULA=<carpeta> deja la imagen.
     */
    void theTimelineShowsEveryScene()
    {
        using Manuscript::Block;
        QVector<Manuscript::Paragraph> script;
        for (int i = 0; i < 60; ++i) {
            if (i % 3 == 0) {
                script.append({ Block::Transition, i % 2 ? "CORTE A:" : "MATCH CUT:" });
            }
            script.append({ Block::SceneHeading, QStringList{ "INT. CASA - DÍA", "EXT. CALLE - CONTINUO", "INT./EXT. COCHE - NOCHE",
                                                              "INT. BAR - MADRUGADA" }.at(i % 4) });
            for (int k = 0; k < i % 5 + 1; ++k) {
                script.append({ Block::Action, "Pasa algo que ocupa más o menos un renglón y medio de la hoja del guion." });
            }
        }
        if (const QString path = qEnvironmentVariable("AULA_PELICULA_DE"); !path.isEmpty()) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            script = Manuscript::parse(Manuscript::Kind::Screenplay, QString::fromUtf8(file.readAll()));
        }
        const auto report = Statistics::compute(script);
        QVERIFY(report.scenes.size() > 10);
        for (const int width : { 560, 1100 }) {
            QWidget back;
            back.setStyleSheet("background: #22262f");
            FilmView film(&back);
            film.setReport(report);
            film.resize(width, film.heightForWidth(width));
            back.resize(film.size());
            QImage image(film.size() * 2, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(2);
            back.render(&image);
            if (const QString folder = qEnvironmentVariable("AULA_CAPTURA_PELICULA"); !folder.isEmpty()) {
                QVERIFY(image.save(QDir(folder).filePath(QString("pelicula-%1.png").arg(width))));
            }
            // Un clic a lo largo de la tira abre las escenas en orden, de la primera a la última.
            QSignalSpy clicks(&film, &FilmView::sceneClicked);
            for (int x = 0; x < width; ++x) {
                QTest::mouseClick(&film, Qt::LeftButton, {}, QPoint(x, 84 + 40 + 38 + 30));
            }
            QVERIFY(clicks.size() > width * 0.5);
            int last = 0;
            for (const auto& click : std::as_const(clicks)) {
                QVERIFY(click.first().toInt() >= last);
                last = click.first().toInt();
            }
            QCOMPARE(clicks.first().first().toInt(), 1);
            QCOMPARE(last, int(report.scenes.size()));
        }
    }

    /** Interior y exterior van cada uno en su renglón; si la escena es en los dos, se marca en los dos. */
    void insideAndOutsideHaveTheirOwnRow()
    {
        using Manuscript::Block;
        QVector<Manuscript::Paragraph> script;
        const QStringList headings { "INT. CASA - DÍA", "EXT. CALLE - NOCHE", "INT./EXT. COCHE - TARDE", "EL SUEÑO" };
        for (int i = 0; i < 12; ++i) {
            script.append({ Block::SceneHeading, headings.at(i % 4) });
            script.append({ Block::Action, QString("Pasa algo. ").repeated(40) });
        }
        const auto report = Statistics::compute(script);
        QCOMPARE(int(report.scenes.size()), 12);
        FilmView film;
        film.setReport(report);
        film.resize(1100, film.heightForWidth(1100));
        film.show();
        const QImage image = film.grab().toImage().convertToFormat(QImage::Format_RGB32);
        const qreal ratio = image.devicePixelRatio();
        const int strip = 84 + 40 + 38, left = 118;
        qreal total = 0;
        for (const auto& scene : report.scenes) {
            total += scene.length;
        }
        const auto at = [&](qreal _pages, int _y) {
            return image.pixel(int((left + (1100 - left) * _pages / total) * ratio), int(_y * ratio));
        };
        qreal start = 0;
        QRgb marked = 0;
        for (int i = 0; i < 12; ++i) {
            const qreal middle = start + report.scenes.at(i).length / 2;
            start += report.scenes.at(i).length;
            const QRgb inside = at(middle, strip + 72 + 8 + 6), outside = at(middle, strip + 72 + 8 + 17 + 6);
            if (i == 0) {
                marked = inside;
            }
            QCOMPARE(inside == marked, i % 4 == 0 || i % 4 == 2);
            QCOMPARE(outside == marked, i % 4 == 1 || i % 4 == 2);
        }
        // Al posarse en el nombre salen las cuentas exactas.
        const QPoint name(60, strip + 72 + 8 + 6);
        QHelpEvent help(QEvent::ToolTip, name, film.mapToGlobal(name));
        QCoreApplication::sendEvent(&film, &help);
        QVERIFY2(QToolTip::text().contains("3 de 12"), qPrintable(QToolTip::text()));
    }

    /** Ninguna tabla se corta ni pide desplazarse a los lados, por angosta que sea la ventana. */
    void tablesNeverLoseData()
    {
        using Manuscript::Block;
        QVector<Manuscript::Paragraph> script;
        for (int i = 0; i < 40; ++i) {
            script.append({ Block::SceneHeading, i % 2 ? "EXT. CALLE - CONTINUO"
                                                       : "INT. INSTITUTO DE NOMBRE MUY LARGO - PASILLO DEL SEGUNDO PISO - NOCHE (SUEÑO)" });
            for (const char* name : { "ROLÁN", "VIOLETA", "ESTUDIANTE DE INTERCAMBIO #4", "PIRRO" }) {
                script.append({ Block::Character, name });
                script.append({ Block::Dialogue, "Algo que decir sobre el asunto." });
            }
        }
        const auto report = Statistics::compute(script);
        StatisticsPage page;
        page.setVersions({ { "texto.md", "V.1.0" } }, "texto.md", [&](const QString&) { return report; });
        page.setVisible(true);
        for (const int width : { 520, 560, 720, 850, 1000, 1560 }) {
            page.resize(width, 700);
            const auto tabs = page.findChildren<QPushButton*>();
            for (auto tab : tabs) {
                tab->click();
                QTest::qWait(20);
                for (auto table : page.findChildren<QTableWidget*>()) {
                    if (!table->isVisible()) {
                        continue;
                    }
                    const QByteArray where = QString("%1 a %2").arg(tab->text()).arg(width).toUtf8();
                    QVERIFY2(table->horizontalHeader()->length() <= table->viewport()->width(), where);
                    for (int column = 0; column < table->columnCount(); ++column) {
                        const auto title = table->horizontalHeaderItem(column);
                        QVERIFY2(QFontMetrics(title->font()).horizontalAdvance(title->text()) + 20 <= table->columnWidth(column), where);
                        for (int row = 0; row < table->rowCount(); ++row) {
                            const QRect need = QFontMetrics(table->font()).boundingRect(
                                QRect(0, 0, table->columnWidth(column) - 26, 4000), Qt::TextWordWrap, table->item(row, column)->text());
                            QVERIFY2(need.height() <= table->rowHeight(row) && need.width() <= table->columnWidth(column) - 20, where);
                        }
                    }
                }
            }
        }
    }

    /** La lupa abre lo de alrededor, pero lo que está bajo el cursor no se mueve: el clic abre lo que se ve. */
    void theLensKeepsWhatIsUnderTheCursor()
    {
        using Manuscript::Block;
        QVector<Manuscript::Paragraph> script;
        for (int i = 0; i < 80; ++i) {
            script.append({ Block::SceneHeading, i % 2 ? "INT. CASA - DÍA" : "EXT. CALLE - NOCHE" });
            script.append({ Block::Action, QString("Pasa algo. ").repeated(i % 7 * 9 + 1) });
        }
        FilmView film;
        const auto report = Statistics::compute(script);
        film.setReport(report);
        film.resize(1000, film.heightForWidth(1000));
        film.show();
        const int y = 84 + 40 + 38 + 30;
        QSignalSpy clicks(&film, &FilmView::sceneClicked);
        const auto look = [&] { return film.grab().toImage(); };
        const QImage before = look();
        for (const int x : { 130, 400, 777, 990 }) {
            clicks.clear();
            QTest::mouseClick(&film, Qt::LeftButton, {}, QPoint(x, y));
            QTest::mouseMove(&film, QPoint(x, y));
            QTest::qWait(350);
            QTest::mouseClick(&film, Qt::LeftButton, {}, QPoint(x, y));
            QCOMPARE(clicks.size(), 2);
            QCOMPARE(clicks.at(0), clicks.at(1));
            QVERIFY(look() != before);
        }
        // Al irse el cursor, todo vuelve exactamente a su lugar.
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(&film, &leave);
        QTest::qWait(400);
        QCOMPARE(look(), before);
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("PruebaAula");
        QCoreApplication::setApplicationName("PruebaFicha");
        QApplication::setStyle(new AppStyle);
        qApp->setStyleSheet(Theme::styleSheet());
    }

    /** Al volver de cargar otra ficha, todo está ya en su lugar: nada se mueve después. */
    void changingFichaIsSettledAtOnce()
    {
        FichaPage page;
        page.resize(900, 800);
        load(page, "VERO", 7);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        QTest::qWait(100);

        load(page, "ROLÁN", 69);
        const auto atOnce = places(page);
        QTest::qWait(150);
        QCOMPARE(atOnce, places(page));
    }

    /** Lo mismo al llegar desde el guion: la ficha se carga escondida y luego se muestra. */
    void showingFichaIsSettledAtOnce()
    {
        FichaPage page;
        page.resize(900, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        page.hide();
        load(page, "ROLÁN", 69);
        page.show();
        const auto atOnce = places(page);
        QTest::qWait(150);
        QCOMPARE(atOnce, places(page));
    }

    /**
     * El autor, 22-dic: rol, edad y género, uno encima de otro a la derecha de la credencial, pegados al nombre
     * y a sus escenas, sin hueco. Desde la ventana más angosta que se usa hasta la más ancha.
     */
    void shortFieldsSitNextToTheCredential()
    {
        QTemporaryDir root;
        QString error;
        auto project = ProjectFolder::create(root.path(), "Prueba", Manuscript::Kind::Screenplay, &error);
        QVERIFY2(project.isValid(), qPrintable(error));
        project.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "ROLÁN", &error);
        for (int width : { 520, 600, 760, 1000 }) {
            FichaPage page;
            page.resize(width, 800);
            page.setProject(project, "personajes/ROLÁN.md");
            page.show();
            load(page, "ROLÁN", 69);
            QTest::qWait(60);
            if (const QString folder = qEnvironmentVariable("AULA_FILMAR"); !folder.isEmpty()) {
                page.grab().save(QString("%1/ficha-%2.png").arg(folder).arg(width));
            }
            const auto at = [&page](QWidget* _w) { return QRect(_w->mapTo(&page, QPoint()), _w->size()); };
            const QRect card = at(page.findChild<QWidget*>("credencial"));
            QList<QRect> fields;
            for (auto w : page.findChildren<QWidget*>()) {
                if (w->isVisible() && (qobject_cast<QComboBox*>(w) || qobject_cast<QLineEdit*>(w)) && fields.size() < 3) {
                    fields.append(at(w->parentWidget()));
                }
            }
            QCOMPARE(fields.size(), 3);
            auto toggle = at(page.findChild<QToolButton*>("escenasDeFicha"));
            QVERIFY(fields[0].top() - toggle.bottom() < 16);
            for (int i = 0; i < 3; ++i) {
                QVERIFY2(fields[i].left() > card.right() && fields[i].left() < card.right() + 40, qPrintable(QString::number(width)));
                QVERIFY(fields[i].right() <= width - 30);
                QCOMPARE(fields[i].left(), fields[0].left());
                QVERIFY(i == 0 || (fields[i].top() > fields[i - 1].bottom() && fields[i].top() < fields[i - 1].bottom() + 14));
            }
        }
    }

    /** Todo lo que dice la credencial se puede escribir en la ficha, junto, y un clic en el dato lleva ahí (el autor, 22-dic). */
    void everythingOnTheCredentialCanBeWritten()
    {
        QTemporaryDir root;
        QString error;
        auto project = ProjectFolder::create(root.path(), "Prueba", Manuscript::Kind::Screenplay, &error);
        project.ensureMemoryEntry(ProjectFolder::kCharactersFolder, "ROLÁN", &error);
        FichaPage page;
        page.resize(1000, 800);
        page.setProject(project, "personajes/ROLÁN.md");
        page.show();
        page.setFicha(Ficha::Type::Character, "ROLÁN", "# ROLÁN\n", "x");
        QTest::qWait(60);
        auto card = page.findChild<QWidget*>("credencial");
        const auto fields = Credential::fields();
        QCOMPARE(fields.size(), 10);
        QStringList written;
        for (const auto& field : fields) {
            const QPoint at(int(field.area.center().x() * card->width()), int(field.area.center().y() * card->height()));
            QTest::mouseClick(card, Qt::LeftButton, {}, at);
            auto edit = qobject_cast<QPlainTextEdit*>(page.focusWidget());
            if (field.key == "genero" || field.key == "rol") {
                QVERIFY(qobject_cast<QComboBox*>(page.focusWidget()));
                QTest::keyClick(QApplication::activePopupWidget() ? QApplication::activePopupWidget() : page.focusWidget(), Qt::Key_Escape);
                continue;
            }
            QVERIFY2(edit || qobject_cast<QLineEdit*>(page.focusWidget()), qPrintable(field.key));
            QVERIFY2(page.focusWidget()->isVisible(), qPrintable(field.key));
            written << "dato de " + field.key;
            QTest::keyClicks(page.focusWidget(), written.last());
        }
        const auto data = Credential::of(project, "personajes/ROLÁN.md", page.markdown());
        QCOMPARE((QStringList { data.name, data.age, data.address, data.job, data.birth, data.birthPlace, data.signature, data.country }), written);
        if (const QString folder = qEnvironmentVariable("AULA_FILMAR"); !folder.isEmpty()) {
            QTest::qWait(400);
            page.grab().save(folder + "/ficha-credencial.png");
        }
    }

    /** De un personaje a otro se usan los mismos cuadros: cada uno con lo suyo y nada del otro. */
    void reusedFieldsShowOnlyTheirFicha()
    {
        const QString first = "---\nrol: protagonista raro\nedad: 18\n---\n# UNO\n\nNota de uno.\n\n"
                              "## Familia\nUna *hermana*.\n\n## Casting\nCabello largo.\n";
        const QString second = "---\nrol: secundario\ngenero: femenino\n---\n# DOS\n\n## Miedo propio\nEl mar.\n";
        FichaPage page;
        page.resize(900, 800);
        page.show();
        const auto texts = [](const FichaPage& _page) {
            QStringList all;
            for (auto w : _page.findChildren<QWidget*>()) {
                if (auto e = qobject_cast<QPlainTextEdit*>(w)) {
                    all << e->toPlainText();
                } else if (auto l = qobject_cast<QLineEdit*>(w)) {
                    all << l->text();
                } else if (auto c = qobject_cast<QComboBox*>(w)) {
                    all << c->currentText() + "/" + QString::number(c->count());
                } else if (auto t = qobject_cast<QLabel*>(w)) {
                    all << t->text();
                }
            }
            return all;
        };
        for (const auto& [name, text] : { std::pair{ "UNO", first }, { "DOS", second }, { "UNO", first } }) {
            page.setFicha(Ficha::Type::Character, name, text, "x");
            QVERIFY(!page.isModified());
            QCOMPARE(page.markdown(), text);
            FichaPage fresh;
            fresh.resize(900, 800);
            fresh.show();
            fresh.setFicha(Ficha::Type::Character, name, text, "x");
            QCOMPARE(texts(page), texts(fresh));
            // ⌘Z no trae lo del personaje anterior.
            QVERIFY(!page.canUndo());
            page.undo();
            QCOMPARE(page.markdown(), text);
        }
        // Escribir en un cuadro reutilizado cambia esta ficha.
        page.setFicha(Ficha::Type::Character, "DOS", second, "x");
        for (auto edit : page.findChildren<QPlainTextEdit*>()) {
            if (edit->toPlainText() == "El mar.") {
                edit->setPlainText("La noche.");
            }
        }
        QVERIFY(page.isModified());
        QVERIFY(page.markdown().contains("## Miedo propio\nLa noche."));
        QVERIFY(!page.markdown().contains("hermana"));
    }
};

QTEST_MAIN(TestFichaPage)
#include "test_ficha_page.moc"

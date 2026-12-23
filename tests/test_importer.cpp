// Importar desde otros programas: clasificación de guion, Final Draft y archivos de muestra.
#include "import/importer.h"

#include <QTemporaryDir>
#include <QtTest>

using Manuscript::Block;
using Manuscript::Kind;

class TestImporter : public QObject
{
    Q_OBJECT

    static Importer::Line line(const QString& _text, int _indentChars, int _emptyBefore = 0)
    {
        Importer::Line l;
        l.text = _text;
        l.leftMargin = _indentChars * 7.2;
        l.emptyLinesBefore = _emptyBefore;
        l.spaceBefore = _emptyBefore > 0;
        return l;
    }

private slots:
    void classifiesLaidOutScreenplay()
    {
        // Como sale de "pdftotext -layout": sangrías en caracteres, renglones partidos.
        const QVector<Importer::Line> lines = {
            line("12    INT. CASA DE ROLÁN - NOCHE    12", 0),
            line("Rolán entra despacio, mira hacia el", 6, 1),
            line("pasillo.", 6),
            line("ROLÁN (CONT'D)", 26, 1),
            line("(en voz baja)", 20),
            line("¿Hay alguien? Violeta, sé que", 16),
            line("estás aquí.", 16),
            line("CORTE A:", 60, 1),
        };
        const auto script = Importer::classifyScreenplay(lines, true);
        QCOMPARE(script.size(), 6);
        QCOMPARE(script.at(0).type, Block::SceneHeading);
        QCOMPARE(script.at(0).text, QString("INT. CASA DE ROLÁN - NOCHE"));
        QCOMPARE(script.at(1).type, Block::Action);
        QCOMPARE(script.at(1).text, QString("Rolán entra despacio, mira hacia el pasillo."));
        QCOMPARE(script.at(2).type, Block::Character);
        QCOMPARE(script.at(2).text, QString("ROLÁN"));
        QCOMPARE(script.at(3).type, Block::Parenthetical);
        QCOMPARE(script.at(4).type, Block::Dialogue);
        QCOMPARE(script.at(4).text, QString("¿Hay alguien? Violeta, sé que estás aquí."));
        QCOMPARE(script.at(5).type, Block::Transition);
    }

    void readsFinalDraft()
    {
        const QByteArray fdx = R"(<?xml version="1.0"?>
<FinalDraft DocumentType="Script">
<Content>
<Paragraph Type="Scene Heading"><Text>EXT. JARDÍN - AMANECER</Text></Paragraph>
<Paragraph Type="Action"><Text>Amanece.</Text></Paragraph>
<Paragraph Type="Character"><Text>VIOLETA</Text></Paragraph>
<Paragraph Type="Dialogue"><Text>Ya </Text><Text Style="Bold">llegué</Text></Paragraph>
</Content>
<TitlePage><Content>
<Paragraph Alignment="Center"><Text>EL JARDÍN</Text></Paragraph>
<Paragraph Alignment="Left"><Text>contacto@ejemplo.com</Text></Paragraph>
</Content></TitlePage>
</FinalDraft>)";
        const auto imported = Importer::readFinalDraft(fdx, "x");
        QCOMPARE(imported.title, QString("EL JARDÍN"));
        QCOMPARE(imported.documents.size(), 2);
        QCOMPARE(imported.documents.at(0).kind, Kind::TitlePage);
        QCOMPARE(imported.documents.at(0).paragraphs.at(0).type, Block::TitleCenter);
        const auto& script = imported.documents.at(1).paragraphs;
        QCOMPARE(script.size(), 4);
        QCOMPARE(script.at(3).text, QString("Ya llegué"));
    }

    void importsFountainIntoAProject()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("prueba.fountain");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("Title: La prueba\nAuthor: el autor\n\nINT. CASA - NOCHE\n\nEntra.\n\n"
                   "ROLÁN\nHola.\n");
        file.close();
        const auto result = Importer::importAsProject(path, dir.filePath("proyectos"));
        QVERIFY2(result.project.isValid(), qPrintable(result.error));
        QCOMPARE(result.project.title(), QString("La prueba"));
        QCOMPARE(result.project.kind(), Kind::Screenplay);
        const auto docs = result.project.documents();
        QCOMPARE(docs.size(), 2);
        QVERIFY(result.project.readDocument("portada.md").contains("# La prueba"));
        QVERIFY(result.project.readDocument("texto.md").startsWith("INT. CASA - NOCHE"));
        // El original queda igual.
        QVERIFY(QFileInfo::exists(path));
    }

    void importsWordDocumentThroughTextutil()
    {
        if (!QFileInfo::exists("/usr/bin/textutil")) {
            QSKIP("Solo en macOS");
        }
        QTemporaryDir dir;
        // Un guion "de Word": párrafos con sangría, sin renglones vacíos.
        const QString html = dir.filePath("guion.html");
        QFile file(html);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"(<html><body style="font-family: Courier">
<p style="margin-top:12pt">INT. COCINA - DÍA</p>
<p style="margin-top:12pt">Aurora pela una naranja.</p>
<p style="margin-top:12pt; margin-left:2.0in">AURORA</p>
<p style="margin-left:1.5in">(sin voltear)</p>
<p style="margin-left:1.0in; margin-right:1.5in">No me mires así.</p>
</body></html>)");
        file.close();
        const QString docx = dir.filePath("guion.docx");
        QCOMPARE(QProcess::execute("/usr/bin/textutil", { "-convert", "docx", html, "-output", docx }),
                 0);
        const auto imported = Importer::read(docx);
        QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
        QCOMPARE(imported.kind, Kind::Screenplay);
        const auto& script = imported.documents.last().paragraphs;
        QStringList dump;
        for (const auto& p : script) {
            dump << QString("%1|%2").arg(int(p.type)).arg(p.text);
        }
        QVERIFY2(script.size() == 5, qPrintable(dump.join(" / ")));
        QCOMPARE(script.at(0).type, Block::SceneHeading);
        QCOMPARE(script.at(1).type, Block::Action);
        QCOMPARE(script.at(2).type, Block::Character);
        QCOMPARE(script.at(3).type, Block::Parenthetical);
        QCOMPARE(script.at(4).type, Block::Dialogue);
    }

    /** Un trozo de texto con su énfasis, para compararlo: «*casa*». */
    static QStringList marked(const Manuscript::Paragraph& _p)
    {
        QStringList all;
        for (const auto& span : _p.spans) {
            all << QString("%1:%2").arg(span.style).arg(_p.text.mid(span.start, span.length));
        }
        return all;
    }

    /** Word, RTF y ODT traen cursivas, negritas y subrayados (el autor, 23-dic), y llegan al .md. */
    void wordKeepsItsEmphasis()
    {
        if (!QFileInfo::exists("/usr/bin/textutil")) {
            QSKIP("Solo en macOS");
        }
        QTemporaryDir dir;
        const auto convert = [&](const QByteArray& _body, const QString& _format) {
            const QString html = write(dir, "origen.html", "<html><meta charset=\"utf-8\"><body>" + _body + "</body></html>");
            const QString out = dir.filePath("salida." + _format);
            QFile::remove(out);
            QProcess::execute("/usr/bin/textutil", { "-convert", _format, html, "-output", out });
            return out;
        };
        const QByteArray prose = "<p>Leía <i>Pedro Páramo</i> en <b>voz alta</b> y <u>sin prisa</u>, <b><i>otra vez</i></b>.</p>"
                                 "<p><i>Todo este párrafo es un sueño.</i></p><p>Este no lleva * nada_raro.</p>";
        for (const QString format : { "docx", "rtf", "odt", "doc" }) {
            const auto imported = Importer::read(convert(prose, format));
            QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
            QCOMPARE(imported.kind, Kind::Novel);
            const auto& p = imported.documents.last().paragraphs;
            QCOMPARE(p.size(), 3);
            QCOMPARE(marked(p.at(0)), (QStringList { "2:Pedro Páramo", "1:voz alta", "4:sin prisa", "3:otra vez" }));
            QCOMPARE(marked(p.at(1)), QStringList { "2:Todo este párrafo es un sueño." });
            QVERIFY(p.at(2).spans.isEmpty());
            // Y vuelve igual después de pasar por el .md.
            const auto again = Manuscript::parse(Kind::Novel, Manuscript::write(Kind::Novel, p));
            QCOMPARE(again.size(), 3);
            QCOMPARE(marked(again.at(0)), marked(p.at(0)));
            QCOMPARE(again.at(2).text, p.at(2).text);
        }
        const QByteArray script = "<p style=\"margin-top:12pt\"><b>INT. COCINA - DÍA</b></p>"
                                  "<p style=\"margin-top:12pt\">Aurora canta <i>La llorona</i> mientras pela.</p>"
                                  "<p style=\"margin-top:12pt; margin-left:2.0in\"><b>AURORA</b></p>"
                                  "<p style=\"margin-left:1.0in\">No me <u>mires</u> así.</p>";
        const auto imported = Importer::read(convert(script, "docx"));
        QCOMPARE(imported.kind, Kind::Screenplay);
        const auto& p = imported.documents.last().paragraphs;
        QCOMPARE(p.size(), 4);
        QVERIFY(p.at(0).spans.isEmpty()); // el encabezado entero en negritas es su formato
        QCOMPARE(marked(p.at(1)), QStringList { "2:La llorona" });
        QVERIFY(p.at(2).spans.isEmpty());
        QCOMPARE(marked(p.at(3)), QStringList { "4:mires" });
    }

    // --- Nada se pierde callado (auditoría del 20-dic) --------------------------------------------

    static QString write(const QTemporaryDir& _dir, const QString& _name, const QByteArray& _bytes)
    {
        QFile file(_dir.filePath(_name));
        if (file.open(QIODevice::WriteOnly)) {
            file.write(_bytes);
        }
        return file.fileName();
    }

    void finalDraftKeepsDualDialogueAndOddParagraphs()
    {
        const QByteArray fdx = R"(<?xml version="1.0" encoding="UTF-8"?>
<FinalDraft DocumentType="Script"><Content>
<Paragraph Type="Scene Heading"><SceneProperties Length="1/8"><Summary><Paragraph><Text>Un resumen.</Text></Paragraph></Summary></SceneProperties><Text>INT. CASA - DÍA</Text></Paragraph>
<Paragraph Type="Action"><ScriptNote ID="1"><Paragraph><Text>Nota privada.</Text></Paragraph></ScriptNote><Text> Rolán </Text><Text Style="Bold+Italic">corre</Text><Text>.</Text></Paragraph>
<Paragraph><DualDialogue>
<Paragraph Type="Character"><Text>ROLÁN</Text></Paragraph><Paragraph Type="Dialogue"><Text>¡Ven!</Text></Paragraph>
<Paragraph Type="Character"><Text>VERO</Text></Paragraph><Paragraph Type="Dialogue"><Text>¡No!</Text></Paragraph>
</DualDialogue></Paragraph>
<Paragraph Type="New Act"><Text>ACTO DOS</Text></Paragraph>
</Content>
<HeaderAndFooter><Header><Paragraph><Text>Encabezado</Text></Paragraph></Header></HeaderAndFooter>
</FinalDraft>)";
        const auto imported = Importer::readFinalDraft(fdx, "x");
        const auto& script = imported.documents.last().paragraphs;
        QStringList texts;
        for (const auto& p : script) {
            texts << p.text;
        }
        QCOMPARE(texts, (QStringList{ "INT. CASA - DÍA", "Rolán corre.", "ROLÁN", "¡Ven!", "VERO",
                                      "¡No!", "ACTO DOS" }));
        QVERIFY(!script.at(2).dual && script.at(4).dual); // el segundo va a la derecha
        QCOMPARE(script.at(6).type, Block::Action);
        QCOMPARE(script.at(1).spans.size(), 1);
        QCOMPARE(script.at(1).text.mid(script.at(1).spans.first().start, script.at(1).spans.first().length),
                 QString("corre"));
        QCOMPARE(imported.notes.size(), 2); // el tipo raro y la nota
        // Cortado a la mitad: se trae lo que hay y se avisa.
        const auto cut = Importer::readFinalDraft(fdx.left(fdx.indexOf("¡No!")), "x");
        QCOMPARE(cut.documents.last().paragraphs.size(), 5);
        QVERIFY(cut.notes.join(' ').contains("dañado"));
    }

    void fountainWithoutTitlePageKeepsItsStart()
    {
        QTemporaryDir dir;
        auto imported = Importer::read(write(dir, "a.fountain", "FADE IN:\nEXT. MAR - DÍA\n\nOlas.\n"));
        QCOMPARE(imported.documents.size(), 1);
        QVERIFY(Manuscript::write(Kind::Screenplay, imported.documents.first().paragraphs).contains("FADE IN:"));
        imported = Importer::read(write(dir, "b.fountain", "Title: X\nCopyright: (c) Diez50\n\nEXT. MAR - DÍA\n\nOlas. [[ojo]]\n"));
        QVERIFY(Manuscript::write(Kind::TitlePage, imported.documents.first().paragraphs).contains("Diez50"));
        QCOMPARE(imported.notes.size(), 1);
    }

    void oldEncodingsKeepAccents()
    {
        QTemporaryDir dir;
        const auto imported = Importer::read(write(dir, "viejo.txt", "Rol\xE1n \x97 dijo \x93s\xED\x94.\n"));
        QCOMPARE(imported.documents.first().paragraphs.first().text, QString("Rolán — dijo “sí”."));
    }

    void damagedFilesNeverCrash()
    {
        QTemporaryDir dir;
        int n = 0;
        for (const QString& suffix : { "starc", "kitsp", "fdx", "fountain", "md", "txt", "docx", "rtf", "html" }) {
            for (const QByteArray& bytes : { QByteArray(), QByteArray(4096, '\0'), QByteArray("<a><b>"),
                                             QByteArray("SQLite format 3\0basura", 22),
                                             QByteArray("\xFF\xFE\x00", 3) }) {
                const auto result = Importer::importAsProject(
                    write(dir, QString("f%1.%2").arg(++n).arg(suffix), bytes), dir.filePath("salida"));
                QVERIFY(result.project.isValid() || !result.error.isEmpty());
            }
        }
    }
};

QTEST_MAIN(TestImporter)
#include "test_importer.moc"

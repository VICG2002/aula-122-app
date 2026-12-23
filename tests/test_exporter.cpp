// Exportar: que el archivo abra, que lleve todo el texto y que una falla no toque el anterior.
#include "editor/exporter.h"
#include "import/importer.h"

#include <QDir>
#include <QPdfDocument>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QtTest>

using Manuscript::Block;
using Manuscript::Kind;

class TestExporter : public QObject
{
    Q_OBJECT

    static QVector<Exporter::Part> parts()
    {
        Manuscript::Paragraph action{ Block::Action, "Rolán y Vero <corren> & gritan." };
        action.spans = { { 0, 5, Manuscript::Italic | Manuscript::Underline } };
        return {
            { Kind::TitlePage, { { Block::TitleMain, "EL MAR" }, { Block::TitleCenter, "Escrito por" } },
              "Courier New" },
            { Kind::Screenplay,
              { { Block::SceneHeading, "EXT. MAR - DÍA" },
                action,
                // Lo que se cuela al pegar desde otro programa y XML no admite.
                { Block::Action, QString("Antes") + QChar(0x0B) + QChar(0x01) + QChar(0xFFFF)
                                     + QChar(0xD800) + "Después\tcon tabulador" },
                { Block::Character, "ROLÁN" },
                { Block::Dialogue, "¡Ven!" } },
              "Courier New" },
            { Kind::Novel, { { Block::Heading, "Sinopsis" }, { Block::Paragraph, "Un párrafo." } },
              "Times New Roman" },
        };
    }
    static QByteArray bytes(const QString& _path)
    {
        QFile file(_path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static QByteArray output(const QString& _program, const QStringList& _arguments)
    {
        QProcess process;
        process.start(_program, _arguments);
        process.waitForFinished();
        return process.readAllStandardOutput();
    }

private slots:
    void wordOpensWithEverything()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("guion.docx");
        QString error;
        QVERIFY2(Exporter::write(Exporter::Format::Word, path, parts(), PageView::SceneNumbers::Left, &error),
                 qPrintable(error));
        const QByteArray xml = output("/usr/bin/unzip", { "-p", path, "word/document.xml" });
        QXmlStreamReader reader(xml);
        while (!reader.atEnd()) {
            reader.readNext();
        }
        QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
        const QString text = QString::fromUtf8(
            output("/usr/bin/textutil", { "-convert", "txt", "-stdout", "-encoding", "UTF-8", path }));
        for (const QString& expected : { "EL MAR", "<corren> & gritan", "AntesDespués", "ROLÁN", "¡Ven!",
                                         "Un párrafo." }) {
            QVERIFY2(text.contains(expected, Qt::CaseInsensitive), qPrintable(expected + "\n" + text));
        }
        // El orden que pide el estándar dentro de la sección y del tramo.
        QVERIFY(xml.indexOf("<w:pgSz") < xml.indexOf("<w:titlePg/>"));
        const auto section = xml.mid(xml.indexOf("<w:headerReference"));
        QVERIFY(section.indexOf("<w:pgMar") < section.indexOf("<w:pgNumType"));
        QVERIFY(section.indexOf("<w:pgNumType") < section.indexOf("<w:titlePg/>"));
        QVERIFY(!xml.contains("<w:u w:val=\"single\"/><w:sz"));
    }

    void wordPutsDualDialogueInTwoColumns()
    {
        auto script = parts().at(1);
        script.paragraphs += { { Block::Character, "VERO" }, { Block::Dialogue, "¡No!" }, { Block::Action, "Fin." } };
        script.paragraphs[script.paragraphs.size() - 3].dual = true;
        QTemporaryDir dir;
        const QString path = dir.filePath("dual.docx");
        QVERIFY(Exporter::write(Exporter::Format::Word, path, { script }, PageView::SceneNumbers::Left));
        const QByteArray xml = output("/usr/bin/unzip", { "-p", path, "word/document.xml" });
        QXmlStreamReader reader(xml);
        while (!reader.atEnd()) {
            reader.readNext();
        }
        QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
        QCOMPARE(xml.count("<w:tbl>"), 1);
        const auto table = xml.mid(xml.indexOf("<w:tbl>"), xml.indexOf("</w:tbl>") - xml.indexOf("<w:tbl>"));
        QVERIFY(table.contains("¡Ven!") && table.contains("¡No!") && !table.contains("Fin."));
        QVERIFY(table.contains("w:w=\"4140\"")); // 7,3 cm
    }

    void pdfHasEveryPart()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("guion.pdf");
        QVERIFY(Exporter::write(Exporter::Format::Pdf, path, parts(), PageView::SceneNumbers::Left));
        QPdfDocument pdf;
        QCOMPARE(pdf.load(path), QPdfDocument::Error::None);
        QCOMPARE(pdf.pageCount(), 3);
    }

    /**
     * Las hojas contra un guion de Final Draft (el autor, 22-dic). A mano: AULA_COMPARAR_PDF=<guion.pdf>
     * AULA_COMPARAR_EN=<carpeta> build/test_exporter againstFinalDraft; deja ahí el PDF de Aula y su .md.
     */
    void againstFinalDraft()
    {
        const QString source = qEnvironmentVariable("AULA_COMPARAR_PDF");
        if (source.isEmpty()) {
            QSKIP("Solo a mano: AULA_COMPARAR_PDF y AULA_COMPARAR_EN.");
        }
        if (source.endsWith(".md")) { // un guion de Aula: solo cuántas hojas da
            QFile file(source);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto script = Manuscript::parse(Kind::Screenplay, QString::fromUtf8(file.readAll()));
            QTemporaryDir dir;
            QVERIFY(Exporter::write(Exporter::Format::Pdf, dir.filePath("guion.pdf"), { { Kind::Screenplay, script, "Courier New" } },
                                    PageView::SceneNumbers::Left));
            QPdfDocument pdf;
            QCOMPARE(pdf.load(dir.filePath("guion.pdf")), QPdfDocument::Error::None);
            qInfo().noquote() << QFileInfo(source).fileName() << "| Aula:" << pdf.pageCount() << "hojas";
            return;
        }
        const auto imported = Importer::read(source);
        QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
        QVector<Exporter::Part> all;
        QString markdown;
        for (const auto& document : imported.documents) {
            if (document.kind == Kind::Screenplay) {
                all.append({ document.kind, document.paragraphs, "Courier New" });
                markdown = Manuscript::write(document.kind, document.paragraphs);
            }
        }
        QVERIFY(!all.isEmpty());
        const QDir folder(qEnvironmentVariable("AULA_COMPARAR_EN"));
        const QString name = QFileInfo(source).completeBaseName();
        QFile text(folder.filePath(name + ".aula.md"));
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write(markdown.toUtf8());
        QString error;
        QVERIFY2(Exporter::write(Exporter::Format::Pdf, folder.filePath(name + ".aula.pdf"), all,
                                 PageView::SceneNumbers::None, &error), qPrintable(error));
        QPdfDocument theirs, ours;
        QCOMPARE(theirs.load(source), QPdfDocument::Error::None);
        QCOMPARE(ours.load(folder.filePath(name + ".aula.pdf")), QPdfDocument::Error::None);
        qInfo().noquote() << name << "| Final Draft:" << theirs.pageCount() << "hojas | Aula:" << ours.pageCount()
                          << "(sin la portada)";
    }

    /** Un guion que sale en PDF y vuelve a entrar conserva tipos, texto y diálogos duales: se leen de las posiciones. */
    void aScreenplayComesBackFromItsPdf()
    {
        if (QStandardPaths::findExecutable("pdftotext").isEmpty() && !QFile::exists("/opt/homebrew/bin/pdftotext")) {
            QSKIP("Sin pdftotext (poppler).");
        }
        QVector<Manuscript::Paragraph> script = {
            { Block::SceneHeading, "INT. CASA DE VIOLETA - NOCHE" },
            { Block::Action, "Violeta deja las bolsas sobre la mesa y busca la llave en todos los cajones, uno por uno, sin prender la luz." },
            { Block::Character, "ANA" },
            { Block::Parenthetical, "(en voz baja)" },
            { Block::Dialogue, "¡Ven!" },
            { Block::Character, "VERO" },
            { Block::Dialogue, "¡No!" },
            { Block::Action, "Silencio." },
            { Block::Transition, "CORTE A:" },
            { Block::SceneHeading, "EXT. CALLE - DÍA" },
            { Block::Action, "Vero corre." },
        };
        script[5].dual = true;
        QTemporaryDir dir;
        const QString path = dir.filePath("guion.pdf");
        QString error;
        QVERIFY2(Exporter::write(Exporter::Format::Pdf, path, { { Kind::Screenplay, script, "Courier New" } },
                                 PageView::SceneNumbers::None, &error), qPrintable(error));
        const auto imported = Importer::read(path);
        QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
        QVector<Manuscript::Paragraph> back;
        for (const auto& document : imported.documents) {
            if (document.kind == Kind::Screenplay) {
                back = document.paragraphs;
            }
        }
        QStringList want, got;
        const auto line = [](const Manuscript::Paragraph& _p) {
            return QStringLiteral("%1|%2|%3").arg(int(_p.type)).arg(_p.dual).arg(_p.text);
        };
        for (const auto& p : script) {
            want.append(line(p));
        }
        for (const auto& p : back) {
            got.append(line(p));
        }
        QCOMPARE(got.join('\n'), want.join('\n'));
    }

    void failedExportKeepsThePreviousFile()
    {
        QTemporaryDir dir;
        for (const auto format : { Exporter::Format::Pdf, Exporter::Format::Word,
                                   Exporter::Format::Fountain, Exporter::Format::Markdown }) {
            const QString path = dir.filePath("anterior." + Exporter::extension(format));
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("el de antes");
            file.close();
            QFile::setPermissions(path, QFile::ReadOwner);
            QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner);
            QString error;
            const bool ok = Exporter::write(format, path, parts(), PageView::SceneNumbers::Left, &error);
            QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            QVERIFY(!ok);
            QVERIFY(!error.isEmpty());
            QCOMPARE(bytes(path), QByteArray("el de antes"));
            QCOMPARE(QDir(dir.path()).entryList(QDir::Files).filter("aula").size(), 0);
        }
    }
};

QTEST_MAIN(TestExporter)
#include "test_exporter.moc"

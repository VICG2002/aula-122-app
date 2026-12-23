#include "editor/page_format.h"

#include <QtTest>

using Manuscript::Block;
using Manuscript::Kind;

/**
 * El formato de los documentos es el estándar de la industria y no depende de la interfaz.
 * Esta prueba fija los valores: si algún cambio los mueve, falla. Cambiarlos es una decisión
 * del autor, nunca efecto de reacomodar la app.
 *
 * Guion: carta, Courier 12, 6 renglones por pulgada, márgenes 1.5" / 1" / 1" / 1" y las
 * sangrías de la plantilla "us" de STARC (las de Final Draft): personaje a 3.5" del borde,
 * paréntesis de 3" a 6", diálogo de 2.5" a 6". La acción admite 61 letras por renglón.
 */
class TestFormat : public QObject
{
    Q_OBJECT

private slots:
    void pageIsUsLetter()
    {
        QCOMPARE(PageFormat::pageSize(), QSizeF(612, 792));
        QCOMPARE(PageFormat::kFontSize, 12.0);
        const auto screenplay = PageFormat::pageMargins(Kind::Screenplay);
        QCOMPARE(qRound(screenplay.left()), 108);
        QCOMPARE(qRound(screenplay.top()), 72);
        QCOMPARE(qRound(screenplay.right()), 72);
        QCOMPARE(qRound(screenplay.bottom()), 72);
        QCOMPARE(PageFormat::pageMargins(Kind::Novel), QMarginsF(72, 72, 72, 72));
    }

    void screenplayIndentsAreStandard()
    {
        // Distancia desde el borde izquierdo de la hoja, en pulgadas.
        const auto fromEdge = [](Block _block) {
            return (108 + PageFormat::blockFormat(Kind::Screenplay, _block).leftMargin()) / 72.0;
        };
        const auto rightEdge = [](Block _block) {
            return (612 - 72 - PageFormat::blockFormat(Kind::Screenplay, _block).rightMargin()) / 72.0;
        };
        QCOMPARE(qRound(fromEdge(Block::SceneHeading) * 10), 15);
        QCOMPARE(qRound(fromEdge(Block::Action) * 10), 15);
        // 61 letras de Courier 12, como Final Draft (decisión del autor, 22-dic; antes, 60).
        for (auto block : { Block::SceneHeading, Block::Action, Block::Shot }) {
            QCOMPARE(qRound(rightEdge(block) * 10), 76);
        }
        QCOMPARE(qRound(fromEdge(Block::Character) * 10), 35);
        QCOMPARE(qRound(fromEdge(Block::Parenthetical) * 10), 30);
        QCOMPARE(qRound(rightEdge(Block::Parenthetical) * 10), 60);
        QCOMPARE(qRound(fromEdge(Block::Dialogue) * 10), 25);
        QCOMPARE(qRound(rightEdge(Block::Dialogue) * 10), 60);
        QVERIFY(PageFormat::blockFormat(Kind::Screenplay, Block::Transition).alignment()
                & Qt::AlignRight);
        for (auto block : { Block::SceneHeading, Block::Action, Block::Character, Block::Dialogue,
                            Block::Parenthetical, Block::Transition, Block::Shot }) {
            const auto format = PageFormat::blockFormat(Kind::Screenplay, block);
            QCOMPARE(format.lineHeightType(), int(QTextBlockFormat::FixedHeight));
            QCOMPARE(format.lineHeight(), 12.0); // 6 renglones por pulgada
        }
        QCOMPARE(PageFormat::blockFormat(Kind::Screenplay, Block::Dialogue).topMargin(), 0.0);
        QCOMPARE(PageFormat::blockFormat(Kind::Screenplay, Block::Character).topMargin(), 12.0);
        QCOMPARE(PageFormat::charFormat(Kind::Screenplay, Block::Character, "Courier New")
                     .fontCapitalization(),
                 QFont::AllUppercase);
    }

    void proseIsDoubleSpaced()
    {
        const auto paragraph = PageFormat::blockFormat(Kind::Novel, Block::Paragraph);
        QCOMPARE(paragraph.lineHeightType(), int(QTextBlockFormat::ProportionalHeight));
        QCOMPARE(paragraph.lineHeight(), 200.0);
        QCOMPARE(qRound(paragraph.textIndent() / PageFormat::kPointsPerMm * 10), 125); // 1.25 cm
        QCOMPARE(paragraph.topMargin(), 0.0);
        QCOMPARE(Manuscript::defaultFontFamily(Kind::Screenplay), QString("Courier New"));
        QCOMPARE(Manuscript::defaultFontFamily(Kind::Novel), QString("Times New Roman"));
    }
};

QTEST_MAIN(TestFormat)
#include "test_format.moc"

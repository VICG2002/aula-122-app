#include "page_format.h"

#include <QFont>

namespace PageFormat {

namespace {

using Manuscript::Block;
using Manuscript::Kind;

constexpr int kBlockTypeProperty = QTextFormat::UserProperty + 1;
constexpr qreal kInch = 72.0;
constexpr qreal kScreenplayLine = 12.0; // 6 renglones por pulgada

struct ScreenplayStyle {
    qreal leftMm = 0, rightMm = 0;
    int linesBefore = 0;
    bool bold = false;
    bool uppercase = false;
    Qt::Alignment alignment = Qt::AlignLeft;
};

ScreenplayStyle screenplayStyle(Block _block)
{
    // Valores de la plantilla "us" de STARC: margins="izq,arriba,der,abajo" en mm, lines_before.
    // Lo que va a todo lo ancho admite una letra más que en STARC, 61, como en Final Draft (el autor, 22-dic;
    // medido en I Play Rocky, Obsession y Big Fish): sin ella, los renglones se cortan en otra palabra.
    constexpr qreal kOneLetter = -2.54;
    switch (_block) {
    case Block::SceneHeading:
        return { 0, kOneLetter, 2, true, true };
    case Block::Character:
        return { 50.8, 0, 1, false, true };
    case Block::Parenthetical:
        return { 38.1, 38.1, 0 };
    case Block::Dialogue:
        return { 25.4, 38.1, 0 };
    case Block::Transition:
        return { 0, 12.7, 1, false, true, Qt::AlignRight };
    case Block::Shot:
        return { 0, kOneLetter, 1, false, true };
    case Block::Action:
    default:
        return { 0, kOneLetter, 1 };
    }
}

/** 0: prosa y poesía, 1: guion, 2: portada. */
int familyOfBlock(Block _block)
{
    const int value = int(_block);
    if (value >= int(Block::TitleLeft)) {
        return 2;
    }
    return value >= int(Block::SceneHeading) ? 1 : 0;
}

int familyOfKind(Kind _kind)
{
    switch (_kind) {
    case Kind::Screenplay:
        return 1;
    case Kind::TitlePage:
        return 2;
    default:
        return 0;
    }
}

} // namespace

QSizeF pageSize()
{
    return { 8.5 * kInch, 11 * kInch };
}

QMarginsF pageMargins(Kind _kind)
{
    if (_kind == Kind::Screenplay || _kind == Kind::TitlePage) {
        return { 38.1 * kPointsPerMm, 25.4 * kPointsPerMm, 25.4 * kPointsPerMm,
                 25.4 * kPointsPerMm };
    }
    return { kInch, kInch, kInch, kInch };
}

QTextBlockFormat blockFormat(Kind _kind, Block _block)
{
    QTextBlockFormat format;
    format.setProperty(kBlockTypeProperty, int(_block));
    format.setBottomMargin(0);

    if (_kind == Kind::Screenplay) {
        const auto style = screenplayStyle(_block);
        format.setLeftMargin(style.leftMm * kPointsPerMm);
        format.setRightMargin(style.rightMm * kPointsPerMm);
        format.setTopMargin(style.linesBefore * kScreenplayLine);
        format.setAlignment(style.alignment);
        format.setLineHeight(kScreenplayLine, QTextBlockFormat::FixedHeight);
        format.setTextIndent(0);
        return format;
    }

    if (_kind == Kind::TitlePage) {
        // Como la página de título de STARC: renglones de 12 pt, cada uno con su alineación.
        format.setLineHeight(kScreenplayLine, QTextBlockFormat::FixedHeight);
        format.setTopMargin(0);
        format.setTextIndent(0);
        format.setAlignment(_block == Block::TitleCenter || _block == Block::TitleMain
                                ? Qt::AlignHCenter
                                : _block == Block::TitleRight ? Qt::AlignRight
                                                              : Qt::AlignLeft);
        return format;
    }

    // Novela y poema: doble espacio, sin espacio extra entre párrafos.
    format.setLineHeight(200, QTextBlockFormat::ProportionalHeight);
    format.setTopMargin(0);
    if (_block == Block::Heading) {
        format.setAlignment(Qt::AlignHCenter);
        format.setTextIndent(0);
    } else {
        format.setAlignment(Qt::AlignLeft);
        format.setTextIndent(12.5 * kPointsPerMm);
    }
    return format;
}

QTextCharFormat charFormat(Kind _kind, Block _block, const QString& _fontFamily)
{
    QTextCharFormat format;
    format.setFontFamilies({ _fontFamily, Manuscript::defaultFontFamily(_kind) });
    format.setFontPointSize(kFontSize);
    format.setFontWeight(QFont::Normal);
    format.setFontCapitalization(QFont::MixedCase);
    if (_kind == Kind::Screenplay) {
        const auto style = screenplayStyle(_block);
        format.setFontWeight(style.bold ? QFont::Bold : QFont::Normal);
        format.setFontCapitalization(style.uppercase ? QFont::AllUppercase : QFont::MixedCase);
    } else if (_block == Block::Heading) {
        format.setFontWeight(QFont::Bold);
    } else if (_block == Block::TitleMain) {
        // Como lo escribe el autor (y la plantilla de STARC): mayúsculas, negritas y subrayado.
        format.setFontWeight(QFont::Bold);
        format.setFontCapitalization(QFont::AllUppercase);
        format.setFontUnderline(true);
    }
    return format;
}

void applyAlign(Kind _kind, Block _block, Manuscript::Align _align, QTextBlockFormat& _format)
{
    if (_kind != Kind::Novel && _kind != Kind::Poem) {
        return;
    }
    const QTextBlockFormat base = blockFormat(_kind, _block);
    if (_align == Manuscript::naturalAlign(_kind, _block)) {
        _align = Manuscript::Align::Natural;
    }
    if (_align == Manuscript::Align::Natural) {
        _format.clearProperty(kAlignProperty);
        _format.setAlignment(base.alignment());
        _format.setTextIndent(base.textIndent());
        return;
    }
    _format.setProperty(kAlignProperty, int(_align));
    _format.setAlignment(_align == Manuscript::Align::Center ? Qt::AlignHCenter
                         : _align == Manuscript::Align::Right ? Qt::AlignRight
                                                              : Qt::AlignLeft);
    // Centrado o a la derecha, la sangría lo descuadraría; a la izquierda conserva la de su tipo.
    _format.setTextIndent(_align == Manuscript::Align::Left && _block != Block::Heading ? base.textIndent() : 0);
}

Manuscript::Align alignOf(const QTextBlockFormat& _format)
{
    return _format.hasProperty(kAlignProperty) ? Manuscript::Align(_format.intProperty(kAlignProperty))
                                               : Manuscript::Align::Natural;
}

Manuscript::Align shownAlign(Kind _kind, const QTextBlockFormat& _format)
{
    const auto own = alignOf(_format);
    return own == Manuscript::Align::Natural ? Manuscript::naturalAlign(_kind, blockType(_kind, _format)) : own;
}

Block blockType(Kind _kind, const QTextBlockFormat& _format)
{
    if (!_format.hasProperty(kBlockTypeProperty)) {
        return Manuscript::defaultBlock(_kind);
    }
    const auto block = Block(_format.intProperty(kBlockTypeProperty));
    // Un bloque de otro tipo de documento (por ejemplo, pegado) se lee como el tipo base.
    if (familyOfKind(_kind) != familyOfBlock(block)) {
        return _kind == Kind::Screenplay ? Block::Action : Manuscript::defaultBlock(_kind);
    }
    return block;
}

Block nextOnEnter(Block _current)
{
    switch (_current) {
    case Block::SceneHeading:
    case Block::Action:
    case Block::Dialogue:
    case Block::Shot:
        return Block::Action;
    case Block::Character:
    case Block::Parenthetical:
        return Block::Dialogue;
    case Block::Transition:
        return Block::SceneHeading;
    default:
        return _current;
    }
}

Block nextOnTab(Block _current)
{
    switch (_current) {
    case Block::Action:
        return Block::Character;
    case Block::Character:
    case Block::Dialogue:
        return Block::Parenthetical;
    case Block::Parenthetical:
        return Block::Dialogue;
    case Block::Transition:
        return Block::SceneHeading;
    case Block::SceneHeading: // en STARC va a "personajes de la escena", que aquí no existe
    case Block::Shot:
    default:
        return Block::Action;
    }
}

Block changeOnEnter(Block _current)
{
    switch (_current) {
    case Block::Action:
        return Block::SceneHeading;
    case Block::Character:
    case Block::Dialogue:
        return Block::Action;
    default:
        return _current;
    }
}

Block changeOnTab(Block _current)
{
    switch (_current) {
    case Block::Action:
        return Block::Character;
    case Block::Character:
        // Personaje vacío y otra vez Tab: transición (decisión del autor, 8-dic).
        // Así Tab en una línea vacía recorre acción → personaje → transición → acción.
        return Block::Transition;
    case Block::Parenthetical:
        return Block::Dialogue;
    case Block::Dialogue:
        return Block::Parenthetical;
    default:
        return Block::Action;
    }
}

} // namespace PageFormat

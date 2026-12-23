#include "cork_documents.h"
#include "marker.h"
#include "page_format.h"
#include "page_view.h"
#include "pdf_pages.h"

#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextDocument>

CorkDocuments::CorkDocuments() = default;
CorkDocuments::~CorkDocuments() = default;

void CorkDocuments::setProject(const ProjectFolder& _project)
{
    if (_project.path() != m_project.path()) {
        clear();
    }
    m_project = _project;
}

void CorkDocuments::clear()
{
    m_entries.clear();
    m_aheadFile.clear();
    m_ahead.reset();
    m_pdfs.clear();
    m_listener.reset();
}

QString CorkDocuments::fontFor(Manuscript::Kind _kind) const
{
    // Como PageEditor::fontFor: la tipografía elegida rige los documentos del tipo del proyecto.
    const auto projectKind = m_project.kind();
    const QString chosen = m_project.fontFamily();
    if (_kind == Manuscript::Kind::TitlePage || _kind == projectKind) {
        return chosen.isEmpty() ? Manuscript::defaultFontFamily(projectKind) : chosen;
    }
    return Manuscript::defaultFontFamily(_kind);
}

Manuscript::Kind CorkDocuments::kind(const QString& _file) const
{
    return m_project.findDocument(_file).kind;
}

QString CorkDocuments::title(const QString& _file) const
{
    const auto document = m_project.findDocument(_file);
    if (document.file.isEmpty()) {
        return _file;
    }
    const QString name = document.kind == Manuscript::Kind::TitlePage ? QObject::tr("Página de título") : document.title;
    return document.version.isEmpty() ? name : name + QStringLiteral(" · ") + document.version;
}

void CorkDocuments::forget(const QString& _file)
{
    m_entries.erase(_file);
}

QString CorkDocuments::familyOf(const QString& _file, Manuscript::Kind _kind) const
{
    const QString own = m_project.documentTypography(_file).family;
    return own.isEmpty() ? fontFor(_kind) : own;
}

qreal CorkDocuments::sizeOf(const QString& _file) const
{
    const qreal own = m_project.documentTypography(_file).size;
    return own > 0 ? own : 12.0;
}

bool CorkDocuments::isFresh(const QString& _file) const
{
    const QFileInfo info(m_project.documentPath(_file));
    const auto found = m_entries.find(_file);
    return found != m_entries.end() && found->second.stamp == info.lastModified() && found->second.size == info.size()
        && found->second.letters == QFileInfo(QDir(m_project.path()).filePath(".aula/letra.json")).lastModified();
}

bool CorkDocuments::prepare(const QString& _file)
{
    if (m_ahead && m_aheadFile == _file) {
        return m_ahead->aheadIsReady();
    }
    if (_file.isEmpty() || !m_project.isValid() || isFresh(_file)
        || m_project.findDocument(_file).kind != Manuscript::Kind::Screenplay) {
        return true; // lo demás no se puede hacer por partes
    }
    QString error;
    const QString text = m_project.readDocument(_file, &error);
    if (!error.isEmpty()) {
        return true;
    }
    m_aheadFile = _file;
    m_ahead = std::make_unique<PageView>();
    m_ahead->composeAhead(Manuscript::Kind::Screenplay, familyOf(_file, Manuscript::Kind::Screenplay), sizeOf(_file),
                          m_project.documentPath(_file), text);
    return m_ahead->aheadIsReady();
}

CorkDocuments::Entry* CorkDocuments::entry(const QString& _file)
{
    if (_file.isEmpty() || !m_project.isValid()) {
        return nullptr;
    }
    const QFileInfo info(m_project.documentPath(_file));
    const QDateTime letters = QFileInfo(QDir(m_project.path()).filePath(".aula/letra.json")).lastModified();
    auto found = m_entries.find(_file);
    if (isFresh(_file)) {
        if (auto all = Marks::of(m_project.path()); found->second.marks != all->version(_file)) {
            found->second.view->writer()->setMarks(all->marks(_file), false); // subrayar no vuelve a componer
            found->second.marks = all->version(_file);
        }
        return &found->second;
    }
    const auto document = m_project.findDocument(_file);
    if (document.kind == Manuscript::Kind::Pdf) {
        return nullptr; // no se compone: lo lleva pdf()
    }
    if (document.file.isEmpty() || !info.exists()) {
        m_entries.erase(_file);
        return nullptr;
    }
    QString error;
    const QString text = m_project.readDocument(_file, &error);
    if (!error.isEmpty()) {
        return nullptr; // ilegible: no se muestra una hoja en blanco como si lo fuera
    }
    Entry fresh;
    fresh.stamp = info.lastModified();
    fresh.size = info.size();
    fresh.letters = letters;
    if (m_ahead && m_aheadFile == _file) {
        fresh.view = std::move(m_ahead);
        m_aheadFile.clear();
    } else {
        fresh.view = std::make_unique<PageView>();
    }
    auto writer = fresh.view->reset(document.kind, familyOf(_file, document.kind), m_project.documentPath(_file), nullptr,
                                    sizeOf(_file));
    if (!fresh.view->cameWith(text)) {
        writer->setParagraphs(Manuscript::parse(document.kind, text), false);
    }
    fresh.marks = Marks::of(m_project.path())->version(_file);
    writer->setMarks(Marks::of(m_project.path())->marks(_file), false);
    fresh.pages = fresh.view->layoutPageCount();
    m_entries[_file] = std::move(fresh);
    return &m_entries[_file];
}

PdfPages* CorkDocuments::pdf(const QString& _file)
{
    if (!ProjectFolder::isPdf(_file) || !m_project.isValid()) {
        return nullptr;
    }
    auto pages = PdfPages::of(m_project.documentPath(_file));
    auto& known = m_pdfs[_file];
    if (known != pages) {
        if (!m_listener) {
            m_listener = std::make_unique<QObject>();
        }
        if (known) {
            known->disconnect(m_listener.get());
        }
        known = pages;
        QObject::connect(pages.get(), &PdfPages::pageReady, m_listener.get(), [this, _file](int _page) {
            if (pageArrived) {
                pageArrived(_file, _page);
            }
        });
    }
    return pages->isValid() ? pages.get() : nullptr;
}

QSizeF CorkDocuments::pageSize(const QString& _file, int _page)
{
    const auto pages = pdf(_file);
    return pages && pages->count() > 0 ? pages->size(qBound(0, _page, pages->count() - 1)) : QSizeF(kPageWidth, kPageHeight);
}

QColor CorkDocuments::paper(const QString& _file)
{
    return ProjectFolder::isPdf(_file) ? QColor(Qt::white) : QColor("#FDFBD4");
}

QPair<int, int> CorkDocuments::letters(Entry* _entry, int _page, const QPointF& _from, const QPointF& _to) const
{
    const auto layout = _entry->view->writer()->document()->documentLayout();
    const QPointF top(0, _entry->view->sheetRect(_page).top());
    const int a = layout->hitTest(_from + top, Qt::FuzzyHit), b = layout->hitTest(_to + top, Qt::FuzzyHit);
    return { std::max(0, std::min(a, b)), std::max(0, std::max(a, b)) };
}

QVector<QRectF> CorkDocuments::bands(const QString& _file, int _page, const QPointF& _from, const QPointF& _to)
{
    if (const auto pages = pdf(_file)) {
        return pages->strokes(pages->between(_page, _from, _to));
    }
    auto found = entry(_file);
    if (!found) {
        return {};
    }
    const auto [a, b] = letters(found, _page, _from, _to);
    auto all = found->view->writer()->bands(a, b);
    for (QRectF& r : all) {
        r.translate(0, -found->view->sheetRect(_page).top());
    }
    return all;
}

Marks::Change CorkDocuments::highlight(const QString& _file, int _page, const QPointF& _from, const QPointF& _to,
                                       const QString& _color)
{
    auto all = Marks::of(m_project.path());
    if (const auto pages = pdf(_file)) {
        Mark stroke = pages->between(_page, _from, _to);
        stroke.color = _color;
        if (stroke.strokes.isEmpty()) {
            return {};
        }
        return all->paint(_file, stroke, [pages](int _p, int _start, int _length) { return pages->stretch(_p, _start, _length); });
    }
    auto found = entry(_file);
    if (!found) {
        return {};
    }
    const auto [a, b] = letters(found, _page, _from, _to);
    found->view->writer()->highlight(a, b, Marker::inkNumber(_color));
    const auto change = all->setMarks(_file, found->view->writer()->marks());
    found->marks = all->version(_file);
    return change;
}

QString CorkDocuments::markAt(const QString& _file, int _page, const QPointF& _at)
{
    const auto all = Marks::of(m_project.path())->marks(_file);
    if (const auto pages = pdf(_file)) {
        const auto found = PdfPages::markAt(all, _page, _at / pages->scale(_page));
        return found ? found->id : QString();
    }
    auto found = entry(_file);
    if (!found || all.isEmpty()) {
        return {};
    }
    auto document = found->view->writer()->document();
    const int at = document->documentLayout()->hitTest(_at + QPointF(0, found->view->sheetRect(_page).top()), Qt::ExactHit);
    const auto block = at < 0 ? QTextBlock() : document->findBlock(at);
    for (const Mark& mark : all) {
        if (block.isValid() && mark.page == block.blockNumber() && at - block.position() >= mark.start
            && at - block.position() <= mark.end()) {
            return mark.id;
        }
    }
    return {};
}

int CorkDocuments::pageCount(const QString& _file)
{
    if (ProjectFolder::isPdf(_file)) {
        const auto pages = pdf(_file);
        return pages ? pages->count() : 0;
    }
    const Entry* found = entry(_file);
    return found ? found->pages : 0;
}

QString CorkDocuments::version(const QString& _file)
{
    if (ProjectFolder::isPdf(_file)) {
        const QFileInfo info(m_project.documentPath(_file));
        return pdf(_file) ? QStringLiteral("%1|%2|%3").arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size())
                                .arg(Marks::of(m_project.path())->version(_file))
                          : QString();
    }
    const Entry* found = entry(_file);
    return found ? found->version() : QString();
}

QImage CorkDocuments::render(const QString& _file, int _page, int _width, bool* _exact)
{
    if (_exact) {
        *_exact = true;
    }
    if (const auto pages = _width > 0 ? pdf(_file) : nullptr) {
        const int page = qBound(0, _page, pages->count() - 1);
        bool exact = false;
        const bool any = !pages->image(page, _width, &exact).isNull();
        if (_exact) {
            *_exact = exact;
        }
        if (!any) {
            return {};
        }
        const QSizeF size = pages->size(page);
        QImage image(_width, qMax(1, qRound(_width * size.height() / size.width())), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        QPainter painter(&image);
        pages->paint(&painter, QRectF(QPointF(), QSizeF(image.size())), page, Marks::of(m_project.path())->marks(_file), _width, false);
        return image;
    }
    Entry* found = entry(_file);
    if (!found || _width <= 0) {
        return {};
    }
    return paint(found->view.get(), _page, _width);
}

QImage CorkDocuments::paint(PageView* _view, int _page, int _width, bool _marks)
{
    const int page = qBound(0, _page, qMax(0, _view->layoutPageCount() - 1));
    QImage image(_width, qRound(_width * kPageHeight / kPageWidth), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.scale(_width / kPageWidth, _width / kPageWidth);
    _view->paintPage(&painter, page, _marks);
    return image;
}

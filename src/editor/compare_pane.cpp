#include "compare_pane.h"
#include "editor/page_format.h"
#include "page_view.h"
#include "pane_bar.h"
#include "pdf_pages.h"
#include "storage/marks.h"

#include <QFileInfo>
#include "storage/file_watch.h"
#include <QScrollBar>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

namespace {
constexpr int kAutosaveDelayMs = 2000;
constexpr int kMaximumUnsavedMs = 10000;
constexpr int kRetryDelayMs = 10000;
constexpr int kDiskChecks = 4;
constexpr int kDiskCheckMs = 500;
} // namespace

ComparePane::ComparePane(QWidget* _parent)
    : QWidget(_parent)
    , m_view(new PageView(this))
    , m_saveTimer(new QTimer(this))
    , m_watcher(new FileWatch(this))
{
    m_bar = new PaneBar(m_view);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins({});
    layout->addWidget(m_view);

    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(kAutosaveDelayMs);
    connect(m_saveTimer, &QTimer::timeout, this, &ComparePane::saveNow);
    connect(m_bar, &PaneBar::closeRequested, this, &ComparePane::closeRequested);
    connect(m_bar, &PaneBar::blockChosen, this, [this](Manuscript::Block _block) {
        if (auto writer = m_view->writer()) {
            writer->setCurrentBlockType(_block);
            m_view->focusWriter();
        }
    });
    connect(m_watcher, &FileWatch::fileChanged, this,
            [this] { QTimer::singleShot(150, this, &ComparePane::onFileChanged); });
}

bool ComparePane::open(const ProjectFolder& _project, const QString& _file,
                       const QString& _fontFamily, QString* _error)
{
    const auto document = _project.findDocument(_file);
    if (document.file.isEmpty()) {
        if (_error) {
            *_error = tr("No se encontró %1").arg(_file);
        }
        return false;
    }
    if (!close()) {
        if (_error) {
            *_error = tr("No se pudo guardar lo que estaba abierto en esta hoja.");
        }
        return false;
    }
    QString text;
    std::shared_ptr<PdfPages> pdf;
    if (document.kind == Manuscript::Kind::Pdf) {
        pdf = PdfPages::of(_project.documentPath(_file));
        if (!pdf->isValid()) {
            if (_error) {
                *_error = pdf->error();
            }
            return false;
        }
    }
    if (!m_document.open(_project, _file, &text, _error)) {
        return false;
    }

    m_project = _project;
    m_kind = document.kind;
    bool kept = false;
    const auto typography = _project.documentTypography(_file);
    auto writer = m_view->reset(m_kind, typography.family.isEmpty() ? _fontFamily : typography.family,
                                pdf ? QString() : _project.documentPath(_file), &kept,
                                typography.size > 0 ? typography.size : PageFormat::kFontSize);
    m_bar->fillBlocks(m_kind);
    m_bar->setDocument(_project, _file, m_kind);
    const auto paragraphs = Manuscript::parse(m_kind, text);
    m_loading = true;
    if (!kept
        || Manuscript::write(m_kind, writer->paragraphs()) != Manuscript::write(m_kind, paragraphs)) {
        writer->setParagraphs(paragraphs, kept); // si ya se conocía, el cambio se puede deshacer
    }
    if (m_marks) {
        m_marks->disconnect(this);
    }
    m_marks = Marks::of(_project.path());
    if (pdf) {
        m_view->showPdf(pdf, m_marks, _file);
    } else {
        writer->setMarks(m_marks->marks(_file), kept);
        connect(m_marks, &Marks::changed, this, [this](const QString& _changed) {
            if (_changed == file() && m_view->writer() && !m_view->isPdf()) {
                m_view->writer()->setMarks(m_marks->marks(_changed), true);
            }
        });
    }
    m_bar->place();
    writer->document()->setModified(false);
    m_loading = false;
    m_document.setClean(Manuscript::write(m_kind, writer->paragraphs()));
    if (!kept) { // la que ya se conocía sigue conectada y con el cursor donde se dejó
        connect(writer->document(), &QTextDocument::contentsChanged, this,
                &ComparePane::onTextChanged);
        connect(writer, &WriterItem::cursorMoved, this,
                [this, writer] { m_bar->showBlock(writer->currentBlockType()); });
        auto cursor = writer->textCursor();
        cursor.movePosition(QTextCursor::Start);
        writer->setTextCursor(cursor);
    }
    m_bar->showBlock(writer->currentBlockType());

    const QString version = document.version.isEmpty() ? QString() : " · " + document.version;
    m_bar->setName(document.title + version, true);
    setStatus(tr("Guardado"), false);
    watchFile();
    return true;
}

bool ComparePane::close()
{
    if (!saveNow()) {
        return false;
    }
    release();
    return true;
}

void ComparePane::release()
{
    m_saveTimer->stop();
    if (!m_watcher->files().isEmpty()) {
        m_watcher->removePaths(m_watcher->files());
    }
    m_document.close();
    m_checks = 0;
    m_unsavedSince.invalidate();
}

QString ComparePane::rescuePath() const
{
    return m_document.rescuePath();
}

bool ComparePane::saveNow()
{
    m_saveTimer->stop();
    if (file().isEmpty() || !m_view->writer()) {
        return true;
    }
    QString error;
    switch (m_document.save(Manuscript::write(m_kind, m_view->writer()->paragraphs()), &error)) {
    case OpenDocument::Saved::Failed:
        setStatus(m_document.rescuePath().isEmpty()
                      ? tr("No se pudo guardar: %1").arg(error)
                      : tr("No se pudo guardar: %1\nEl texto está en %2")
                            .arg(error, m_document.rescuePath()),
                  true);
        m_saveTimer->start(kRetryDelayMs);
        return false;
    case OpenDocument::Saved::Aside:
        m_unsavedSince.invalidate();
        setStatus(tr("Cambió fuera de Aula 122; tu versión quedó en %1")
                      .arg(QFileInfo(m_document.asidePath()).fileName()),
                  true);
        return true;
    case OpenDocument::Saved::Written:
        emit saved(file());
        break;
    case OpenDocument::Saved::Nothing:
        break;
    }
    m_unsavedSince.invalidate();
    if (m_marks && !m_view->isPdf()) {
        m_marks->setMarks(file(), m_view->writer()->marks());
    }
    m_view->writer()->document()->setModified(false);
    setStatus(tr("Guardado"), false);
    watchFile();
    return true;
}

QString ComparePane::file() const
{
    return m_document.file();
}

Manuscript::Kind ComparePane::kind() const
{
    return m_kind;
}

PageView* ComparePane::view() const
{
    return m_view;
}

PaneBar* ComparePane::bar() const
{
    return m_bar;
}

void ComparePane::onTextChanged()
{
    if (m_loading || file().isEmpty()) {
        return;
    }
    setStatus(m_document.inConflict() ? tr("Sin guardar: el archivo cambió fuera de Aula 122")
                                      : tr("Sin guardar"),
              true);
    // A los 2 s de dejar de escribir; sin pausas, cada 10 s.
    if (!m_unsavedSince.isValid()) {
        m_unsavedSince.start();
    }
    m_saveTimer->start(qBound(0, int(kMaximumUnsavedMs - m_unsavedSince.elapsed()),
                              kAutosaveDelayMs));
}

void ComparePane::onFileChanged()
{
    auto writer = m_view->writer();
    if (file().isEmpty() || !writer || m_document.inConflict()) {
        return;
    }
    watchFile();
    if (m_view->isPdf()) {
        m_view->refreshPdf();
        return;
    }
    QString onDisk;
    const auto disk = m_document.check(&onDisk);
    if (disk == OpenDocument::Disk::Same) {
        m_checks = 0;
        return; // lo escribimos nosotros
    }
    if (disk != OpenDocument::Disk::Changed && ++m_checks < kDiskChecks) {
        // A medio escribir o todavía bajando de iCloud: se mira otra vez.
        QTimer::singleShot(kDiskCheckMs, this, &ComparePane::onFileChanged);
        return;
    }
    m_checks = 0;
    if (disk == OpenDocument::Disk::Missing) {
        setStatus(tr("El archivo ya no está en disco; se vuelve a crear al guardar"), true);
        return;
    }
    if (disk == OpenDocument::Disk::Unreadable) {
        setStatus(tr("No se puede leer el archivo en disco"), true);
        return;
    }
    if (disk == OpenDocument::Disk::Emptied || writer->document()->isModified()) {
        // Hay cambios aquí y fuera (o allá quedó vacío): lo de aquí irá a una copia aparte.
        m_document.startConflict();
        saveNow();
        return;
    }
    const int position = writer->textCursor().position();
    const int scroll = m_view->verticalScrollBar()->value();
    m_loading = true;
    writer->setParagraphs(Manuscript::parse(m_kind, onDisk), true);
    m_loading = false;
    m_document.accept(onDisk, Manuscript::write(m_kind, writer->paragraphs()));
    writer->document()->setModified(false);
    auto cursor = writer->textCursor();
    cursor.setPosition(std::min(position, writer->document()->characterCount() - 1));
    writer->setTextCursor(cursor);
    m_view->verticalScrollBar()->setValue(scroll);
    setStatus(tr("Actualizado desde el disco"), false);
}

void ComparePane::setStatus(const QString& _text, bool _isError)
{
    m_bar->setSaved(!_isError, _text);
}

void ComparePane::watchFile()
{
    const QString path = m_project.documentPath(file());
    if (QFileInfo::exists(path) && !m_watcher->files().contains(path)) {
        m_watcher->addPath(path);
    }
}

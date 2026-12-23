#include "export_dialog.h"

#include "app/preferences.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {

QLabel* sectionLabel(const QString& _text)
{
    auto label = new QLabel(_text.toUpper());
    label->setObjectName("rotulo");
    Theme::setLabelFont(label, Theme::FontRole::Overline);
    return label;
}

} // namespace

ExportDialog::ExportDialog(const ProjectFolder& _project, const QString& _currentFile,
                           Exporter::Format _format, QWidget* _parent)
    : QDialog(_parent)
{
    setObjectName("exportar");
    setWindowTitle(tr("Exportar"));
    setMinimumSize(0, 0); // vive en la hoja de vidrio: cabe en la ventana más chica
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(PageSheet::kNarrowMargin, 4, PageSheet::kNarrowMargin, 28); // la hoja es angosta
    layout->setSpacing(12);

    // Formato.
    layout->addWidget(sectionLabel(tr("Formato")));
    m_format = new QComboBox;
    for (const auto format : { Exporter::Format::Pdf, Exporter::Format::Word,
                               Exporter::Format::Fountain, Exporter::Format::Markdown }) {
        m_format->addItem(Exporter::displayName(format), int(format));
    }
    m_format->setCurrentIndex(m_format->findData(int(_format)));
    layout->addWidget(m_format);

    // Documentos.
    layout->addSpacing(14);
    layout->addWidget(sectionLabel(tr("Qué exportar")));
    auto listWidget = new QWidget;
    auto grid = new QGridLayout(listWidget);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(8);
    grid->setColumnStretch(0, 1);
    int row = 0;

    const auto groups = _project.documentGroups();
    const bool currentIsMemory = ProjectFolder::isMemoryFile(_currentFile);
    bool hasTitlePage = false;
    for (const auto& group : groups) {
        if (group.kind == Manuscript::Kind::TitlePage) {
            hasTitlePage = true;
            continue;
        }
        if (group.kind == Manuscript::Kind::Pdf) {
            continue; // ya es un PDF: está tal cual en la carpeta del proyecto
        }
        Row entry;
        entry.group = group;
        entry.check = new QCheckBox(group.title);
        grid->addWidget(entry.check, row, 0);
        bool containsCurrent = false;
        if (group.versions.size() > 1) {
            entry.version = new QComboBox;
            // La más reciente arriba, como en el panel.
            for (int i = group.versions.size() - 1; i >= 0; --i) {
                const auto& version = group.versions.at(i);
                entry.version->addItem(version.version.isEmpty() ? tr("(sin versión)")
                                                                 : version.version,
                                       version.file);
                if (version.file == _currentFile) {
                    entry.version->setCurrentIndex(entry.version->count() - 1);
                    containsCurrent = true;
                }
            }
            grid->addWidget(entry.version, row, 1);
        } else if (!group.versions.isEmpty()) {
            containsCurrent = group.versions.first().file == _currentFile;
            if (!group.versions.first().version.isEmpty()) {
                auto label = new QLabel(group.versions.first().version);
                label->setObjectName("version");
                grid->addWidget(label, row, 1);
            }
        }
        entry.check->setChecked(containsCurrent);
        m_rows.append(entry);
        ++row;
    }
    if (hasTitlePage) {
        m_titlePage = new QCheckBox(tr("Página de título"));
        m_titlePage->setChecked(Preferences::exportWithTitlePage() || _project.findDocument(
                                    _currentFile).kind == Manuscript::Kind::TitlePage);
        grid->addWidget(m_titlePage, row++, 0);
    }
    const int characters = _project.memoryEntries(ProjectFolder::kCharactersFolder).size();
    const int locations = _project.memoryEntries(ProjectFolder::kLocationsFolder).size();
    if (characters > 0) {
        m_characters = new QCheckBox(tr("Fichas de personajes (%1)").arg(characters));
        m_characters->setChecked(currentIsMemory
                                 && _currentFile.startsWith(ProjectFolder::kCharactersFolder));
        grid->addWidget(m_characters, row++, 0);
    }
    if (locations > 0) {
        m_locations = new QCheckBox(tr("Fichas de locaciones (%1)").arg(locations));
        m_locations->setChecked(currentIsMemory
                                && _currentFile.startsWith(ProjectFolder::kLocationsFolder));
        grid->addWidget(m_locations, row++, 0);
    }
    // Si no se reconoció lo abierto, se marca el documento principal.
    const bool anyChecked = std::any_of(m_rows.begin(), m_rows.end(),
                                        [](const Row& _row) { return _row.check->isChecked(); })
        || (m_characters && m_characters->isChecked()) || (m_locations && m_locations->isChecked())
        || (m_titlePage && m_titlePage->isChecked() && !Preferences::exportWithTitlePage());
    if (!anyChecked) {
        const auto main = _project.groupOf(_project.mainDocument().file);
        for (auto& entry : m_rows) {
            if (entry.group.title == main.title && entry.group.kind == main.kind) {
                entry.check->setChecked(true);
            }
        }
    }

    for (int i = 0; i < row; ++i) {
        grid->setRowMinimumHeight(i, 38); // con versiones o sin ellas, todos los renglones miden lo mismo
    }
    grid->setRowStretch(row, 1);
    auto scroll = new QScrollArea;
    scroll->setWidget(listWidget);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    listWidget->setAutoFillBackground(false);
    scroll->setMinimumHeight(90);
    layout->addWidget(scroll, 1); // si no cabe todo, lo que se desplaza es la lista

    auto shortcuts = new QHBoxLayout;
    auto all = new QPushButton(tr("Todo"));
    auto none = new QPushButton(tr("Nada"));
    shortcuts->setSpacing(8);
    for (auto button : { all, none }) {
        button->setObjectName("chip");
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        shortcuts->addWidget(button);
    }
    shortcuts->addStretch();
    layout->addLayout(shortcuts);
    const auto setAll = [this](bool _on) {
        for (auto& entry : m_rows) {
            if (entry.check->isEnabled()) {
                entry.check->setChecked(_on);
            }
        }
        for (auto check : { m_titlePage, m_characters, m_locations }) {
            if (check && check->isEnabled()) {
                check->setChecked(_on);
            }
        }
    };
    connect(all, &QPushButton::clicked, this, [setAll] { setAll(true); });
    connect(none, &QPushButton::clicked, this, [setAll] { setAll(false); });

    // Un archivo o varios.
    layout->addSpacing(14);
    layout->addWidget(sectionLabel(tr("Archivos")));
    m_oneFile = new QRadioButton(tr("Todo en un solo archivo, en este orden"));
    m_manyFiles = new QRadioButton(tr("Un archivo por documento (en una carpeta)"));
    (Preferences::exportOneFile() ? m_oneFile : m_manyFiles)->setChecked(true);
    layout->addWidget(m_oneFile);
    layout->addWidget(m_manyFiles);

    auto buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    auto cancel = new QPushButton(tr("Cancelar"));
    cancel->setObjectName("contorno");
    cancel->setAutoDefault(false);
    m_accept = new QPushButton(tr("Exportar…"));
    m_accept->setObjectName("lleno");
    m_accept->setDefault(true);
    connect(m_accept, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(m_accept);
    layout->addSpacing(14);
    layout->addLayout(buttons);

    connect(m_format, &QComboBox::currentIndexChanged, this, &ExportDialog::updateState);
    for (const auto& entry : m_rows) {
        connect(entry.check, &QCheckBox::toggled, this, &ExportDialog::updateState);
    }
    for (auto check : { m_titlePage, m_characters, m_locations }) {
        if (check) {
            connect(check, &QCheckBox::toggled, this, &ExportDialog::updateState);
        }
    }
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &ExportDialog::style);
    style();
    updateState();
    listWidget->adjustSize();
    m_idealHeight = layout->sizeHint().height() - scroll->sizeHint().height() + row * 38 + (row - 1) * 8 + 12;
}

void ExportDialog::style()
{
    setStyleSheet(Glass::styleSheet() + Glass::fieldStyleSheet() + Glass::checkStyleSheet()
                  + QStringLiteral("QDialog#exportar, QScrollArea { background: transparent; }"
                                   "QLabel#rotulo, QLabel#version { color: %1; }")
                        .arg(Glass::css(Glass::mute())));
}

void ExportDialog::updateState()
{
    const auto format = Exporter::Format(m_format->currentData().toInt());
    // Fountain es solo guion (y su portada); Markdown no lleva la página de título de Aula.
    const bool fountain = format == Exporter::Format::Fountain;
    for (auto& entry : m_rows) {
        const bool allowed = !fountain || entry.group.kind == Manuscript::Kind::Screenplay;
        entry.check->setEnabled(allowed);
        if (entry.version) {
            entry.version->setEnabled(allowed);
        }
    }
    if (m_titlePage) {
        m_titlePage->setEnabled(format != Exporter::Format::Markdown);
    }
    for (auto check : { m_characters, m_locations }) {
        if (check) {
            check->setEnabled(!fountain);
        }
    }
    const auto selected = selection();
    const int count = selected.documents.size() + (selected.characters ? 1 : 0)
        + (selected.locations ? 1 : 0);
    m_accept->setEnabled(count > 0 || selected.titlePage);
}

ExportDialog::Selection ExportDialog::selection() const
{
    Selection result;
    result.format = Exporter::Format(m_format->currentData().toInt());
    result.titlePage = m_titlePage && m_titlePage->isEnabled() && m_titlePage->isChecked();
    for (const auto& entry : m_rows) {
        if (!entry.check->isEnabled() || !entry.check->isChecked()) {
            continue;
        }
        const QString file = entry.version ? entry.version->currentData().toString()
                                           : entry.group.versions.value(0).file;
        for (const auto& version : entry.group.versions) {
            if (version.file == file) {
                result.documents.append(version);
            }
        }
    }
    result.characters = m_characters && m_characters->isEnabled() && m_characters->isChecked();
    result.locations = m_locations && m_locations->isEnabled() && m_locations->isChecked();
    result.oneFile = m_oneFile->isChecked();
    return result;
}

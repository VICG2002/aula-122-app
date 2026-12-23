#include "create_project_dialog.h"

#include "projects/recent_projects.h"
#include "storage/project_folder.h"
#include "theme/glass.h"
#include "theme/glass_panel.h"
#include "theme/theme.h"

#include <QButtonGroup>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QVBoxLayout>

CreateProjectDialog::CreateProjectDialog(QWidget* _parent)
    : QWidget(_parent)
    , m_name(new QLineEdit)
    , m_location(new QLineEdit)
    , m_kinds(new QButtonGroup(this))
    , m_error(new QLabel)
{
    setObjectName("nuevoProyecto");
    m_name->setPlaceholderText(tr("Nombre del proyecto"));
    m_location->setPlaceholderText(tr("Carpeta donde se guarda"));
    m_location->setText(RecentProjects::folder());
    m_error->setObjectName("error");
    m_error->setWordWrap(true);
    // Su lugar siempre apartado: un aviso no empuja lo demás.
    m_error->setMinimumHeight(m_error->fontMetrics().lineSpacing() * 2 + 6);
    m_error->setAlignment(Qt::AlignLeft | Qt::AlignTop);

    const auto label = [](const QString& _text) {
        auto made = new QLabel(_text);
        made->setObjectName("rotulo");
        Theme::setLabelFont(made, Theme::FontRole::Overline);
        return made;
    };

    // Tipo de documento: define el formato de la página (y se puede cambiar de tipografía luego).
    auto kindsRow = new QHBoxLayout;
    kindsRow->setSpacing(8);
    const auto lastKind
        = Manuscript::kindFromString(QSettings().value("proyectos/ultimo-tipo").toString());
    for (auto kind :
         { Manuscript::Kind::Screenplay, Manuscript::Kind::Novel, Manuscript::Kind::Poem }) {
        auto button = new QPushButton(Manuscript::kindDisplayName(kind));
        button->setObjectName("chip");
        button->setCheckable(true);
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        button->setChecked(kind == lastKind);
        m_kinds->addButton(button, int(kind));
        kindsRow->addWidget(button);
    }
    kindsRow->addStretch();
    m_kinds->setExclusive(true);

    const auto push = [this](const QString& _text, const char* _name) {
        auto button = new QPushButton(_text);
        button->setObjectName(_name);
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        return button;
    };
    auto choose = push(tr("Elegir…"), "contorno");
    auto locationRow = new QHBoxLayout;
    locationRow->setSpacing(10);
    locationRow->addWidget(m_location, 1);
    locationRow->addWidget(choose);

    auto cancel = push(tr("Cancelar"), "contorno");
    auto accept = push(tr("Crear"), "lleno");
    auto buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    buttons->addStretch();
    buttons->addWidget(cancel);
    buttons->addWidget(accept);

    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(PageSheet::kNarrowMargin, 4, PageSheet::kNarrowMargin, 28);
    layout->setSpacing(10);
    layout->addWidget(label(tr("Nombre")));
    layout->addWidget(m_name);
    layout->addSpacing(14);
    layout->addWidget(label(tr("Qué vas a escribir")));
    layout->addLayout(kindsRow);
    layout->addSpacing(14);
    layout->addWidget(label(tr("Dónde se guarda")));
    layout->addLayout(locationRow);
    layout->addWidget(m_error);
    layout->addStretch();
    layout->addLayout(buttons);

    connect(choose, &QPushButton::clicked, this, &CreateProjectDialog::chooseLocation);
    connect(cancel, &QPushButton::clicked, this, &CreateProjectDialog::cancelled);
    connect(accept, &QPushButton::clicked, this, &CreateProjectDialog::create);
    connect(m_name, &QLineEdit::returnPressed, this, &CreateProjectDialog::create);
    connect(m_name, &QLineEdit::textChanged, m_error, &QLabel::clear);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &CreateProjectDialog::style);
    style();
    PageSheet::setIdealSize(this, 540, layout->sizeHint().height() + 84);
}

void CreateProjectDialog::begin()
{
    m_name->setFocus();
}

void CreateProjectDialog::style()
{
    setStyleSheet(Glass::styleSheet() + Glass::fieldStyleSheet()
                  + QStringLiteral("QLabel#rotulo { color: %1; } QLabel#error { color: %2; }")
                        .arg(Glass::css(Glass::mute()), Glass::palette().error.name()));
}

void CreateProjectDialog::chooseLocation()
{
    const QString start = QDir(m_location->text()).exists()
        ? m_location->text()
        : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Carpeta del proyecto"), start);
    if (!dir.isEmpty()) {
        m_location->setText(dir);
    }
}

void CreateProjectDialog::create()
{
    QString error;
    const auto kind = Manuscript::Kind(std::max(0, m_kinds->checkedId()));
    const auto project
        = ProjectFolder::create(m_location->text().trimmed(), m_name->text(), kind, &error);
    if (!project.isValid()) {
        m_error->setText(error);
        return;
    }
    RecentProjects::setFolder(m_location->text().trimmed());
    QSettings().setValue("proyectos/ultimo-tipo", Manuscript::kindToString(kind));
    emit projectCreated(project.path());
}

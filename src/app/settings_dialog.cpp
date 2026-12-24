#include "settings_dialog.h"

#include "projects/level_gallery.h"
#include "projects/recent_projects.h"

#include "app/fault_sender.h"
#include "app/preferences.h"
#include "app/settings_history.h"
#include "document/spelling.h"
#include "editor/side_menus.h"
#include "theme/glass_panel.h"
#include "theme/glass.h"
#include "storage/autosaves.h"
#include "storage/backups.h"
#include "theme/theme.h"
#include "theme/widgets.h"

#include <QAction>
#include <QColorDialog>
#include <QHash>
#include <QMenu>
#include <QMenuBar>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLocale>
#include <QMessageBox>
#include <QProcess>
#include <QSpinBox>
#include <QUrl>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QPointer>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QVBoxLayout>

namespace {
QString projectsFolder()
{
    return RecentProjects::folder();
}

/** ¿Se puede escribir en la carpeta elegida? Si no, lo dice y no se guarda. */
bool usable(QWidget* _parent, const QString& _title, const QString& _folder)
{
    // Se escribe de verdad: los permisos de macOS (Documentos, discos) no se ven en los del archivo.
    QTemporaryFile probe(QDir(_folder).filePath(".aula-prueba-XXXXXX"));
    if (probe.open()) {
        return true;
    }
    QMessageBox::warning(_parent, _title,
                         QObject::tr("No se puede escribir en «%1». Elige otra carpeta.").arg(QDir::toNativeSeparators(_folder)));
    return false;
}

/** Abre la carpeta en Finder, o muestra el archivo en su carpeta. */
void reveal(const QString& _path)
{
    if (QFileInfo(_path).isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(_path));
    } else {
        QProcess::startDetached("/usr/bin/open", { "-R", _path });
    }
}

constexpr auto kIconSpelling = u8"\U000F04C6";  // spellcheck
constexpr auto kIconAutoFix = u8"\U000F0068";   // auto-fix
constexpr auto kIconBackups = u8"\U000F006F";   // backup-restore
constexpr auto kIconDesk = u8"\U000F03D8";     // palette
constexpr auto kIconKeyboard = u8"\U000F030C"; // keyboard

QCheckBox* makeSwitch(bool _checked)
{
    auto check = new QCheckBox;
    check->setChecked(_checked);
    check->setCursor(Qt::PointingHandCursor);
    check->setFocusPolicy(Qt::NoFocus);
    return check;
}
} // namespace

SettingsDialog::SettingsDialog(const QString& _sceneNumbers, const QString& _projectPath,
                               QWidget* _parent, bool _dressLater)
    : QDialog(_parent)
    , m_search(new QLineEdit(this))
    , m_sections(new QListWidget(this))
    , m_pages(new QStackedWidget(this))
    , m_theme(new QComboBox)
    , m_folder(new QLabel)
    , m_projectPath(_projectPath)
{
    setWindowTitle(tr("Ajustes"));
    resize(860, 620);
    setMinimumSize(420, 320); // vive en el vidrio: cabe en la ventana más chica
    setObjectName("ajustes");

    m_sections->setFrameShape(QFrame::NoFrame);
    m_sections->setFocusPolicy(Qt::NoFocus);
    m_sections->setIconSize(QSize(20, 20));
    m_sections->setObjectName("secciones");

    auto body = new QHBoxLayout(this);
    body->setContentsMargins(30, 12, 0, 0);
    body->setSpacing(0);
    m_search->setPlaceholderText(tr("Buscar un ajuste"));
    m_search->setObjectName("buscarAjuste");
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(40);
    connect(m_search, &QLineEdit::textChanged, this, &SettingsDialog::search);
    auto side = m_side = new QWidget;
    auto sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(12, 0, 0, 20);
    sideLayout->setSpacing(14);
    sideLayout->addWidget(m_search);
    sideLayout->addWidget(m_sections, 1);
    body->addWidget(side);
    body->addWidget(m_pages, 1);
    connect(m_sections, &QListWidget::currentRowChanged, this, [this](int _row) {
        fill(_row);
        m_pages->setCurrentIndex(_row);
        GlassPanel::settleLayouts();
    });

    // --- General
    auto general = addSection(Theme::kIconSettings, tr("General"));
    m_theme->addItem(tr("Oscura"), int(Theme::Mode::Dark));
    m_theme->addItem(tr("Clara"), int(Theme::Mode::Light));
    m_theme->addItem(tr("Personalizada"), int(Theme::Mode::Custom));
    m_theme->setCurrentIndex(m_theme->findData(int(Theme::mode())));
    connect(m_theme, &QComboBox::activated, this, [this] {
        Theme::setMode(Theme::Mode(m_theme->currentData().toInt()));
    });
    addRow(general, tr("Apariencia"),
           tr("La interfaz; las hojas siempre son crema. «Personalizada» trae los colores que "
              "usabas en STARC y deja cambiar cada uno."),
           m_theme);

    // Los colores del tema personalizado: un cuadro por color, clic para cambiarlo.
    m_customColors = new QWidget;
    auto customLayout = new QVBoxLayout(m_customColors);
    customLayout->setContentsMargins({});
    customLayout->setSpacing(Theme::px12);
    m_customGrid = new QGridLayout;
    m_customGrid->setHorizontalSpacing(Theme::px16);
    m_customGrid->setVerticalSpacing(Theme::px4);
    customLayout->addLayout(m_customGrid);
    auto customButtons = new QHBoxLayout;
    auto fromStarc = new QPushButton(tr("Traer el tema de STARC"));
    fromStarc->setEnabled(!Theme::starcCustomTheme().isEmpty());
    fromStarc->setToolTip(fromStarc->isEnabled() ? tr("Los colores de tu tema personalizado de STARC.")
                                                 : tr("No encontré un tema personalizado en STARC."));
    connect(fromStarc, &QPushButton::clicked, this, [this] {
        Theme::setCustomPalette(Theme::paletteFromString(Theme::starcCustomTheme()));
        fillCustomColors();
    });
    auto fromDark = new QPushButton(tr("Partir de la oscura"));
    connect(fromDark, &QPushButton::clicked, this, [this] {
        Theme::setCustomPalette(Theme::paletteFromString(
            "323740ffffff5796fff8f8f2272b34f8f8f222262ef8f8f2ff4e4e"));
        fillCustomColors();
    });
    customButtons->addWidget(fromStarc);
    customButtons->addWidget(fromDark);
    customButtons->addStretch();
    customLayout->addLayout(customButtons);
    addRow(general, tr("Colores del tema personalizado"),
           tr("Clic en un color para cambiarlo. Rige al momento."), m_customColors, true);
    fillCustomColors();
    // Toda la fila se esconde si el tema no es el personalizado.
    auto customRow = m_customColors->parentWidget();
    connect(m_theme, &QComboBox::activated, customRow,
            [customRow] { customRow->setVisible(Theme::mode() == Theme::Mode::Custom); });
    customRow->setVisible(Theme::mode() == Theme::Mode::Custom);

    auto scale = new QComboBox;
    for (const double value : { 0.85, 1.0, 1.15, 1.3 }) {
        scale->addItem(QString("%1 %").arg(int(std::lround(value * 100))), value);
    }
    {
        int best = 1;
        for (int i = 0; i < scale->count(); ++i) {
            if (std::abs(scale->itemData(i).toDouble() - Preferences::interfaceScale()) < 0.01) {
                best = i;
            }
        }
        scale->setCurrentIndex(best);
    }
    // El tamaño de todo se fija al arrancar: si se eligió otro, un botón la vuelve a abrir donde estaba.
    auto relaunch = new QPushButton(tr("Volver a abrir Aula"));
    relaunch->setObjectName("volverAAbrir");
    relaunch->setAutoDefault(false);
    relaunch->setCursor(Qt::PointingHandCursor);
    connect(relaunch, &QPushButton::clicked, this, &SettingsDialog::relaunchRequested);
    const qreal running = qEnvironmentVariableIsEmpty("QT_SCALE_FACTOR") ? 1.0 : qEnvironmentVariable("QT_SCALE_FACTOR").toDouble();
    const auto needsIt = [relaunch, running] { relaunch->setEnabled(std::abs(Preferences::interfaceScale() - running) > 0.01); };
    needsIt();
    connect(scale, &QComboBox::activated, this, [scale, needsIt] {
        Preferences::setInterfaceScale(scale->currentData().toDouble());
        needsIt();
    });
    auto scaleControls = new QWidget;
    auto scaleRow = new QHBoxLayout(scaleControls);
    scaleRow->setContentsMargins({});
    scaleRow->setSpacing(10);
    scaleRow->addWidget(relaunch);
    scaleRow->addWidget(scale);
    addRow(general, tr("Tamaño de la interfaz"),
           tr("Todo más grande o más chico: letras, menús y botones. Rige al volver a abrir Aula; "
              "regresa a donde estabas."),
           scaleControls);

    auto widgets = new QComboBox;
    widgets->setObjectName("tamanoWidgets");
    widgets->addItem(tr("Chicos"), int(Widgets::Step::Small));
    widgets->addItem(tr("Medianos"), int(Widgets::Step::Medium));
    widgets->addItem(tr("Grandes"), int(Widgets::Step::Large));
    widgets->setCurrentIndex(widgets->findData(int(Widgets::step())));
    connect(widgets, &QComboBox::activated, this, [widgets] { Widgets::setStep(Widgets::Step(widgets->currentData().toInt())); });
    addRow(general, tr("Tamaño de los widgets"),
           tr("Las barras flotantes, la cápsula de iconos, sus menús y los botones redondos, con todo y letras. Rige al momento."), widgets);

    auto mat = new QComboBox;
    mat->addItem(tr("Azul"), "azul");
    mat->addItem(tr("Verde"), "verde");
    mat->setCurrentIndex(Preferences::matColor() == "verde" ? 1 : 0);
    connect(mat, &QComboBox::activated, this, [this, mat] {
        Preferences::setMatColor(mat->currentData().toString());
        emit matColorChanged();
    });
    addRow(general, tr("Tapete de corte"),
           tr("El color de la mesa de la pantalla de proyectos. Rige al momento."), mat);

    auto author = new QLineEdit;
    author->setText(Preferences::authorName());
    author->setPlaceholderText(tr("Tu nombre, como va en la portada"));
    author->setMinimumWidth(200);
    auto commitAuthor = [this, author] {
        const QString previous = Preferences::authorName();
        if (author->text().simplified() == previous) {
            return;
        }
        Preferences::setAuthorName(author->text());
        emit authorChanged(Preferences::authorName(), previous);
    };
    connect(author, &QLineEdit::editingFinished, this, commitAuthor);
    // Si se cierra Ajustes sin salir del campo, también cuenta.
    connect(this, &QDialog::finished, this, commitAuthor);
    addRow(general, tr("Autor"),
           tr("Va debajo del crédito en la página de título de cada proyecto nuevo. Un proyecto "
              "puede tener otro en su pestaña."),
           author);

    m_folder->setText(QDir::toNativeSeparators(projectsFolder()));
    m_folder->setWordWrap(true);
    m_folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_folder->setObjectName("ruta");
    addRow(general, tr("Carpeta de proyectos"),
           tr("Donde se crean los proyectos nuevos. Cambiarla no mueve nada."),
           pathRow(m_folder, projectsFolder(), [this] { chooseProjectsFolder(); }), true);
    auto updates = makeSwitch(Preferences::flag(Preferences::Flag::Updates));
    updates->setObjectName("avisarVersiones");
    connect(updates, &QCheckBox::toggled, this, [](bool _on) { Preferences::setFlag(Preferences::Flag::Updates, _on); });
    addRow(general, tr("Avisar de versiones nuevas"),
           tr("Una vez al día revisa en internet si hay una. No manda nada tuyo ni descarga nada por su cuenta."),
           updates);
    if (!FaultSender::address().isEmpty()) {
        auto faults = makeSwitch(FaultSender::answer() == FaultSender::Answer::Yes);
        faults->setObjectName("mandarFallos");
        connect(faults, &QCheckBox::toggled, this, [](bool _on) { FaultSender::setAnswer(_on, false); });
        addRow(general, tr("Mandar los fallos a Diez50"),
               tr("Si Aula se cierra de golpe, manda en qué parte del programa falló, la versión y qué Mac es. Nunca lo que "
                  "escribes ni los nombres de tus proyectos."),
               faults);
    }
    general->addStretch();

    // Solo se arma la sección que se ve; las demás, al abrirlas o buscar (el autor, 22-dic: Ajustes tardaba en
    // desplegarse; armarlas todas y darles estilo era la mitad de la espera).
    // Un interruptor ligado a un ajuste de sí o no; al cambiar, el editor se entera.
    auto flagSwitch = [this](Preferences::Flag _flag) {
        auto check = makeSwitch(Preferences::flag(_flag));
        connect(check, &QCheckBox::toggled, this, [this, _flag](bool _on) {
            Preferences::setFlag(_flag, _on);
            emit editorSettingsChanged();
        });
        return check;
    };
    // --- La mesa y el vidrio
    auto desk = addSection(kIconDesk, tr("Mesa y vidrio"));
    fillLater([=, this] {
        desk->addWidget(new DeskControls(true));
        desk->addStretch();
    });

    // --- Editor
    auto editor = addSection(Theme::kIconText, tr("Editor"));
    fillLater([=, this] {
        m_sceneNumbers = new QComboBox;
        m_sceneNumbers->addItem(tr("A la izquierda"), "izquierda");
        m_sceneNumbers->addItem(tr("A los dos lados"), "ambos");
        m_sceneNumbers->addItem(tr("Sin número"), "ninguno");
        m_sceneNumbers->setCurrentIndex(std::max(0, m_sceneNumbers->findData(_sceneNumbers)));
        connect(m_sceneNumbers, &QComboBox::activated, this, [this] {
            emit sceneNumbersChanged(m_sceneNumbers->currentData().toString());
        });
        addRow(editor, tr("Número de escena"),
               tr("En el guion. Cada encabezado cuenta como una escena."), m_sceneNumbers);

        addRow(editor, tr("Resaltar la línea actual"),
               tr("Una franja tenue detrás del renglón donde escribes."),
               flagSwitch(Preferences::Flag::HighlightLine));
        addRow(editor, tr("Máquina de escribir"),
               tr("La línea que escribes se queda a media pantalla y la hoja sube, como en una "
                  "máquina de escribir."),
               flagSwitch(Preferences::Flag::Typewriter));
        addRow(editor, tr("Marcatextos en todos los documentos"),
               tr("En los PDF siempre está. Con esto también se puede subrayar en guiones, novelas y poemas: se ve en las "
                  "hojas y en el corcho, pero no cambia el texto ni se exporta."),
               flagSwitch(Preferences::Flag::Marker));
        auto seconds = new QSpinBox;
        seconds->setButtonSymbols(QAbstractSpinBox::NoButtons);
        seconds->setRange(10, 300);
        seconds->setSuffix(tr(" s"));
        seconds->setValue(Preferences::secondsPerPage());
        connect(seconds, &QSpinBox::valueChanged, this, [this](int _value) {
            Preferences::setSecondsPerPage(_value);
            emit editorSettingsChanged();
        });
        addRow(editor, tr("Duración de una página"),
               tr("Para la duración en Estadísticas. La regla de la industria es una página, un "
                  "minuto (60 s); STARC usa lo mismo."),
               seconds);
        editor->addStretch();
    });

    // --- Ortografía
    auto spelling = addSection(kIconSpelling, tr("Ortografía"));
    fillLater([=, this] {
        addRow(spelling, tr("Revisar la ortografía"),
               tr("Lo que no está en el diccionario se subraya en rojo. Clic derecho sobre la palabra "
                  "para ver sugerencias, añadirla al diccionario o ignorarla."),
               flagSwitch(Preferences::Flag::SpellCheck));
        auto dictionary = new QComboBox;
        for (const auto& available : Spelling::availableDictionaries()) {
            dictionary->addItem(available.second, available.first);
        }
        dictionary->setCurrentIndex(std::max(0, dictionary->findData(Preferences::dictionary())));
        connect(dictionary, &QComboBox::activated, this, [this, dictionary] {
            Preferences::setDictionary(dictionary->currentData().toString());
            emit editorSettingsChanged();
        });
        addRow(spelling, tr("Diccionario"),
               tr("Los de LibreOffice, los mismos de STARC. Cualquier idioma que hayas descargado en "
                  "STARC aparece aquí."),
               dictionary);
        addRow(spelling, tr("Ignorar las palabras en MAYÚSCULAS"),
               tr("Nombres de personaje, encabezados y siglas no se revisan."),
               flagSwitch(Preferences::Flag::SkipUppercase));
        m_personalInfo = new QLabel;
        m_personalInfo->setObjectName("pista");
        auto personalButton = new QPushButton(tr("Ver y editar…"));
        connect(personalButton, &QPushButton::clicked, this, &SettingsDialog::editPersonalDictionary);
        auto personalRow = new QWidget;
        auto personalLayout = new QHBoxLayout(personalRow);
        personalLayout->setContentsMargins({});
        personalLayout->addWidget(m_personalInfo, 1);
        personalLayout->addWidget(personalButton);
        addRow(spelling, tr("Diccionario personal"),
               tr("Las palabras que añades con el clic derecho (wey, prepa, Morelos…). Los nombres de "
                  "tus personajes y locaciones ya cuentan como bien escritos."),
               personalRow, true);
        auto countWords = [] {
            const int n = int(Spelling::instance().personalWords().size());
            return n == 1 ? QObject::tr("1 palabra") : QObject::tr("%1 palabras").arg(n);
        };
        m_personalInfo->setText(countWords());
        addRow(spelling, tr("Revisar la puntuación"),
               tr("En azul, como en Word: espacios de más o de menos, ¿? y ¡! sin pareja, paréntesis "
                  "y comillas sin cerrar, signos dobles, minúscula tras punto, palabra repetida, coma "
                  "delante de «pero» y tras «sin embargo». Son reglas fijas, no un modelo: lo que no "
                  "puede afirmar con seguridad, no lo marca."),
               flagSwitch(Preferences::Flag::PunctuationCheck));
        spelling->addStretch();
    });

    // --- Corrección al escribir
    auto correction = addSection(kIconAutoFix, tr("Corrección"));
    fillLater([=, this] {
        addRow(correction, tr("Evitar espacios dobles"),
               tr("Un segundo espacio seguido no se escribe."),
               flagSwitch(Preferences::Flag::AvoidDoubleSpaces));
        addRow(correction, tr("Tres puntos en puntos suspensivos"),
               tr("«...» se vuelve «…», un solo signo."), flagSwitch(Preferences::Flag::Ellipsis));
        addRow(correction, tr("Dos guiones en raya"),
               tr("«--» se vuelve «—», la raya del diálogo."), flagSwitch(Preferences::Flag::EmDash));
        auto quotes = new QComboBox;
        quotes->addItem(tr("Dejarlas rectas \" \""), "rectas");
        quotes->addItem(tr("Inglesas “ ”"), "inglesas");
        quotes->addItem(tr("Latinas « »"), "latinas");
        quotes->setCurrentIndex(std::max(0, quotes->findData(Preferences::quotes())));
        connect(quotes, &QComboBox::activated, this, [this, quotes] {
            Preferences::setQuotes(quotes->currentData().toString());
            emit editorSettingsChanged();
        });
        addRow(correction, tr("Comillas"),
               tr("Al escribir \", se vuelven las de apertura o las de cierre según dónde estén."),
               quotes);
        addRow(correction, tr("Corregir DOble MAyúscula"),
               tr("«DOble» se vuelve «Doble» al terminar la palabra."),
               flagSwitch(Preferences::Flag::DoubleCapitals));
        correction->addStretch();
    });

    // --- Guardado y copias
    auto saving = addSection(kIconBackups, tr("Guardado y copias"));
    fillLater([=, this] {
        if (!m_projectPath.isEmpty()) {
            auto projectPath = new QLabel;
            addRow(saving, tr("Dónde se guarda este proyecto"),
                   tr("Aula guarda sola dos segundos después de que dejas de escribir. Cada documento "
                      "es un archivo .md en esta carpeta; se puede abrir con cualquier editor."),
                   pathRow(projectPath, m_projectPath, {}), true);
        }
        addRow(saving, tr("Hacer copias de seguridad"),
               tr("Una copia completa del proyecto al abrirlo, cada 20 minutos mientras escribes y al "
                  "cerrarlo; solo si algo cambió desde la última."),
               flagSwitch(Preferences::Flag::Backups));
        m_backupsFolder = new QLabel;
        addRow(saving, tr("Carpeta de copias"),
               tr("Una carpeta por proyecto, y dentro una por fecha. Cada copia se abre como un "
                  "proyecto más, con «Abrir proyecto»."),
               pathRow(m_backupsFolder, Preferences::backupsFolder(), [this] { chooseBackupsFolder(); }),
               true);
        auto count = new QSpinBox;
        count->setButtonSymbols(QAbstractSpinBox::NoButtons);
        count->setRange(1, 50);
        count->setValue(Preferences::backupsCount());
        connect(count, &QSpinBox::valueChanged, this, [](int _value) { Preferences::setBackupsCount(_value); });
        addRow(saving, tr("Cuántas copias guardar"),
               tr("Las más recientes de cada proyecto. Además se conserva siempre la última de cada día "
                  "(30 días) y la última de cada mes (12)."),
               count);
        auto autosaves = new QPushButton(tr("Ver en Finder"));
        autosaves->setObjectName("verAutoguardados");
        connect(autosaves, &QPushButton::clicked, this, [this] {
            const QString own = m_projectPath.isEmpty() ? QString() : Autosaves::folderFor(m_projectPath);
            const QString folder = QFileInfo::exists(own) ? own : Autosaves::folder();
            if (folder.isEmpty() || !QFileInfo::exists(folder)) {
                QMessageBox::information(this, tr("Autoguardados"), tr("Todavía no hay ninguno: se hacen al escribir, con las copias prendidas."));
                return;
            }
            QProcess::startDetached("/usr/bin/open", { folder });
        });
        addRow(saving, tr("Autoguardados de cada documento"),
               tr("Aparte de las copias: el texto de cada documento, cada cinco minutos mientras escribes. Se quedan los 12 "
                  "últimos, uno por hora y uno por día. Van con los archivos de la app, no en el proyecto."),
               autosaves);
        if (!m_projectPath.isEmpty()) {
            m_backupsInfo = new QLabel;
            m_backupsInfo->setObjectName("pista");
            m_backupsInfo->setWordWrap(true);
            auto now = new QPushButton(tr("Hacer una copia ahora"));
            connect(now, &QPushButton::clicked, this, &SettingsDialog::backupRequested);
            auto nowRow = new QWidget;
            auto nowLayout = new QHBoxLayout(nowRow);
            nowLayout->setContentsMargins({});
            nowLayout->addWidget(m_backupsInfo, 1);
            nowLayout->addWidget(now);
            addRow(saving, tr("Copias de este proyecto"), QString(), nowRow, true);
            updateBackupsInfo();
        }
        saving->addStretch();
    });

    // --- Memoria
    auto memory = addSection(Theme::kIconMemory, tr("Memoria"));
    fillLater([=, this] {
        auto characters = makeSwitch(Preferences::createCharactersOnDialogue());
        connect(characters, &QCheckBox::toggled, this, [this](bool _on) {
            Preferences::setCreateCharactersOnDialogue(_on);
            emit memorySettingsChanged();
        });
        addRow(memory, tr("Crear personajes al escribirles un diálogo"),
               tr("En cuanto un personaje dice su primera réplica en el guion, aparece su ficha en "
                  "Memoria › Personajes."),
               characters);
        auto locations = makeSwitch(Preferences::createLocationsOnHeading());
        connect(locations, &QCheckBox::toggled, this, [this](bool _on) {
            Preferences::setCreateLocationsOnHeading(_on);
            emit memorySettingsChanged();
        });
        addRow(memory, tr("Crear locaciones con cada encabezado"),
               tr("Al salir de un encabezado de escena, su locación (sin INT./EXT. ni el momento del "
                  "día) gana su ficha en Memoria › Locaciones."),
               locations);
        auto appearances = makeSwitch(Preferences::showAppearances());
        connect(appearances, &QCheckBox::toggled, this, [this](bool _on) {
            Preferences::setShowAppearances(_on);
            emit memorySettingsChanged();
        });
        addRow(memory, tr("Contar apariciones"),
               tr("Junto a cada personaje, cuántas veces aparece: sus réplicas más los párrafos de "
                  "acción que lo nombran. Junto a cada locación, en cuántas escenas está."),
               appearances);
        memory->addStretch();
    });

    // --- Exportar
    auto exporting = addSection(Theme::kIconExport, tr("Exportar"));
    fillLater([=, this] {
        m_exportFolder = new QLabel;
        auto titlePage = makeSwitch(Preferences::exportWithTitlePage());
        connect(titlePage, &QCheckBox::toggled, this,
                [](bool _on) { Preferences::setExportWithTitlePage(_on); });
        addRow(exporting, tr("Incluir la página de título"),
               tr("Al exportar un documento a PDF, Word o Fountain, la página de título va primero."),
               titlePage);
        addRow(exporting, tr("Carpeta de exportación"),
               tr("Donde se propone guardar lo exportado. Se recuerda la última que elijas."),
               pathRow(m_exportFolder, Preferences::exportFolder(), [this] { chooseExportFolder(); }),
               true);

        auto format = new QComboBox;
        format->addItem(tr("PDF"), "pdf");
        format->addItem(tr("Word (.docx)"), "word");
        format->addItem(tr("Fountain"), "fountain");
        format->addItem(tr("Markdown (.md)"), "markdown");
        format->setCurrentIndex(qMax(0, format->findData(Preferences::exportFormat())));
        connect(format, &QComboBox::activated, this,
                [format] { Preferences::setExportFormat(format->currentData().toString()); });
        addRow(exporting, tr("Formato"),
               tr("El que propone Archivo › Exportar › Exportar… (⇧⌘E). Se recuerda el último que uses."),
               format);

        auto oneFile = new QComboBox;
        oneFile->addItem(tr("Todo en un archivo"), true);
        oneFile->addItem(tr("Un archivo por documento"), false);
        oneFile->setCurrentIndex(Preferences::exportOneFile() ? 0 : 1);
        connect(oneFile, &QComboBox::activated, this,
                [oneFile] { Preferences::setExportOneFile(oneFile->currentData().toBool()); });
        addRow(exporting, tr("Varios documentos"),
               tr("Al exportar más de un documento a la vez: juntos en un archivo, o cada uno en el "
                  "suyo (con la página de título delante)."),
               oneFile);

        auto numbers = new QComboBox;
        numbers->addItem(tr("Como en el editor"), "editor");
        numbers->addItem(tr("A la izquierda"), "izquierda");
        numbers->addItem(tr("A los dos lados"), "ambos");
        numbers->addItem(tr("Sin números"), "ninguno");
        numbers->setCurrentIndex(qMax(0, numbers->findData(Preferences::exportSceneNumbers())));
        connect(numbers, &QComboBox::activated, this,
                [numbers] { Preferences::setExportSceneNumbers(numbers->currentData().toString()); });
        addRow(exporting, tr("Números de escena"),
               tr("En el PDF del guion. «Como en el editor» sigue Formato › Guion › Número de escena."),
               numbers);

        auto reveal = makeSwitch(Preferences::exportReveal());
        connect(reveal, &QCheckBox::toggled, this, [](bool _on) { Preferences::setExportReveal(_on); });
        addRow(exporting, tr("Mostrar en Finder al terminar"),
               tr("Lo exportado queda seleccionado en su carpeta."), reveal);
        exporting->addStretch();
    });

    m_sections->setCurrentRow(0);
    connect(Theme::instance(), &Theme::changed, this, &SettingsDialog::applyTheme);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &SettingsDialog::applyTheme);
    if (!_dressLater) {
        dressUp();
    }
}

void SettingsDialog::dressUp()
{
    if (!m_dressed) {
        applyTheme();
    }
}

QVBoxLayout* SettingsDialog::addSection(const char* _glyph, const QString& _title)
{
    auto item = new QListWidgetItem(_title, m_sections);
    item->setData(Qt::UserRole, QString::fromUtf8(_glyph));
    item->setSizeHint(QSize(0, 44));

    auto content = new QWidget;
    content->setObjectName("pagina");
    auto layout = new QVBoxLayout(content);
    layout->setContentsMargins(42, 2, 42, 60);
    layout->setSpacing(0);
    content->setMaximumWidth(860);
    auto heading = new QLabel(_title);
    heading->setObjectName("titulo");
    layout->addWidget(heading);
    layout->addSpacing(Theme::px16);

    auto scroll = new QScrollArea;
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->viewport()->setAutoFillBackground(false);
    content->setAutoFillBackground(false);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // Su lugar siempre apartado: al aparecer tarde, empujaba todo (el autor, 22-dic: «se reacomodan un poco»).
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_pages->addWidget(scroll);
    return layout;
}

void SettingsDialog::addRow(QVBoxLayout* _section, const QString& _title, const QString& _hint,
                            QWidget* _control, bool _below)
{
    SettingsHistory::instance()->watch(_control, _title);
    auto row = new QWidget;
    row->setObjectName("ajuste");
    row->setAttribute(Qt::WA_StyledBackground);
    auto title = new QLabel(_title);
    title->setObjectName("nombre");
    title->setWordWrap(true);
    auto hint = new QLabel(_hint);
    hint->setObjectName("pista");
    hint->setWordWrap(true);
    if (_hint.isEmpty()) {
        hint->hide(); // nunca mostrarla aquí: todavía suelta, macOS le abriría una ventana de verdad
    }
    auto texts = new QVBoxLayout;
    texts->setSpacing(Theme::px4);
    texts->addWidget(title);
    texts->addWidget(hint);

    auto layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 18, 0, 18);
    layout->setSpacing(Theme::px12);
    if (_below) {
        layout->addLayout(texts);
        layout->addWidget(_control);
    } else {
        auto line = new QBoxLayout(QBoxLayout::LeftToRight);
        line->setObjectName("linea"); // se apila si no cabe (fit)
        line->setSpacing(Theme::px24);
        line->addLayout(texts, 1);
        line->addWidget(_control, 0, Qt::AlignVCenter);
        layout->addLayout(line);
    }
    row->setProperty("buscable", true);
    _section->addWidget(row);
}

QWidget* SettingsDialog::pathRow(QLabel* _label, const QString& _path, std::function<void()> _change)
{
    _label->setText(QDir::toNativeSeparators(_path));
    _label->setWordWrap(true);
    _label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    _label->setObjectName("ruta");
    auto row = new QWidget;
    auto layout = new QBoxLayout(QBoxLayout::LeftToRight, row);
    layout->setObjectName("linea");
    layout->setContentsMargins({});
    layout->setSpacing(Theme::px12);
    layout->addWidget(_label, 1);
    auto buttons = new QHBoxLayout;
    buttons->setSpacing(Theme::px12);
    layout->addLayout(buttons);
    if (_change) {
        auto change = new QPushButton(tr("Cambiar…"));
        connect(change, &QPushButton::clicked, this, _change);
        buttons->addWidget(change);
    }
    auto show = new QPushButton(tr("Mostrar en Finder"));
    connect(show, &QPushButton::clicked, this, [_label] {
        const QString path = QDir::fromNativeSeparators(_label->text());
        QDir().mkpath(path);
        reveal(path);
    });
    buttons->addWidget(show);
    buttons->addStretch();
    return row;
}

void SettingsDialog::addShortcuts(const QMenuBar* _menuBar)
{
    if (!_menuBar) {
        return;
    }
    auto section = addSection(kIconKeyboard, tr("Atajos"));
    fillLater([this, section, menuBar = QPointer<const QMenuBar>(_menuBar)] {
        if (menuBar) {
            fillShortcuts(section, menuBar);
        }
    });
    dress(); // el icono de la sección
}

void SettingsDialog::fillShortcuts(QVBoxLayout* section, const QMenuBar* _menuBar)
{
    auto intro = new QLabel(tr("Todos los atajos de Aula 122, por menú. Se leen del menú mismo, así "
                               "que esta lista siempre está al día. Un atajo en rojo está repetido. "
                               "Más adelante se podrán cambiar desde aquí."));
    intro->setObjectName("pista");
    intro->setWordWrap(true);
    section->addWidget(intro);
    section->addSpacing(Theme::px12);
    auto search = new QLineEdit;
    search->setPlaceholderText(tr("Buscar un atajo o una acción"));
    search->setClearButtonEnabled(true);
    section->addWidget(search);
    section->addSpacing(Theme::px16);

    struct Entry {
        QString path;   // "Formato › Guion"
        QString name;   // "Encabezado de escena"
        QString keys;   // "⌘1"
    };
    QVector<QPair<QString, QVector<Entry>>> groups;
    std::function<void(const QMenu*, const QString&, QVector<Entry>&)> collect;
    collect = [&collect](const QMenu* _menu, const QString& _path, QVector<Entry>& _into) {
        for (const auto action : _menu->actions()) {
            if (action->isSeparator()) {
                continue;
            }
            if (action->menu()) {
                collect(action->menu(), _path.isEmpty() ? action->text().remove('&')
                                                        : _path + u" › " + action->text().remove('&'),
                        _into);
                continue;
            }
            QStringList keys;
            for (const auto& sequence : action->shortcuts()) {
                keys.append(sequence.toString(QKeySequence::NativeText));
            }
            if (!keys.isEmpty()) {
                _into.append({ _path, action->text().remove('&'), keys.join(tr(" o ")) });
            }
        }
    };
    for (const auto action : _menuBar->actions()) {
        if (!action->menu()) {
            continue;
        }
        QVector<Entry> entries;
        collect(action->menu(), QString(), entries);
        if (!entries.isEmpty()) {
            groups.append({ action->text().remove('&'), entries });
        }
    }
    // Lo que no está en ningún menú: las teclas del guion.
    groups.append({ tr("Al escribir el guion"),
                    { { QString(), tr("Siguiente bloque (al final de un renglón)"), tr("Tab") },
                      { QString(), tr("Cambiar de bloque (en un renglón vacío): acción → personaje "
                                      "→ transición → acción"),
                        tr("Tab") },
                      { QString(), tr("Renglón nuevo con el bloque que sigue"), tr("Intro") } } });

    QHash<QString, int> uses;
    for (const auto& group : groups) {
        for (const auto& entry : group.second) {
            for (const auto& key : entry.keys.split(tr(" o "))) {
                ++uses[key];
            }
        }
    }
    uses.remove(tr("Tab"));

    const auto& c = Glass::palette();
    QVector<QPair<QWidget*, QString>> rows; // cada renglón y su texto para buscar
    QVector<QPair<QWidget*, QVector<QWidget*>>> boxes;
    for (const auto& group : groups) {
        auto box = new QWidget;
        box->setObjectName("ajuste");
        box->setAttribute(Qt::WA_StyledBackground);
        auto layout = new QVBoxLayout(box);
        layout->setContentsMargins(0, 18, 0, 18);
        layout->setSpacing(Theme::px4);
        auto title = new QLabel(group.first);
        title->setObjectName("nombre");
        layout->addWidget(title);
        QVector<QWidget*> inside;
        for (const auto& entry : group.second) {
            auto row = new QWidget;
            auto line = new QHBoxLayout(row);
            line->setContentsMargins(0, Theme::px4, 0, Theme::px4);
            line->setSpacing(Theme::px16);
            auto name = new QLabel(entry.path.isEmpty()
                                       ? entry.name.toHtmlEscaped()
                                       : QString("<span style=\"color:%1\">%2 ›</span> %3")
                                             .arg(Theme::between(c.onBackground, c.background).name(),
                                                  entry.path.toHtmlEscaped(), entry.name.toHtmlEscaped()));
            name->setObjectName("accion");
            name->setWordWrap(true);
            auto keys = new QLabel(entry.keys);
            keys->setObjectName("atajo");
            bool repeated = false;
            for (const auto& key : entry.keys.split(tr(" o "))) {
                repeated = repeated || uses.value(key) > 1;
            }
            if (repeated) {
                keys->setStyleSheet("color: #E5484D;");
                keys->setToolTip(tr("Este atajo está en más de una acción."));
            }
            line->addWidget(name, 1);
            line->addWidget(keys, 0, Qt::AlignRight | Qt::AlignVCenter);
            layout->addWidget(row);
            rows.append({ row, (group.first + ' ' + entry.path + ' ' + entry.name + ' ' + entry.keys)
                                   .toLower() });
            inside.append(row);
        }
        section->addWidget(box);
        section->addSpacing(Theme::px12);
        boxes.append({ box, inside });
    }
    section->addStretch();

    connect(search, &QLineEdit::textChanged, this, [rows, boxes](const QString& _text) {
        const QString needle = _text.trimmed().toLower();
        for (const auto& row : rows) {
            row.first->setVisible(needle.isEmpty() || row.second.contains(needle));
        }
        for (const auto& box : boxes) {
            bool any = false;
            for (auto row : box.second) {
                any = any || !row->isHidden();
            }
            box.first->setVisible(any);
        }
    });
}

void SettingsDialog::addFolderLevels()
{
    auto section = addSection(Theme::kIconOpen, tr("Carpetas"));
    fillLater([section] {
        section->addWidget(new LevelGallery);
        section->addStretch();
    });
    dress();
}

void SettingsDialog::fillLater(std::function<void()> _fill)
{
    m_pending.insert(m_pages->count() - 1, std::move(_fill));
}

void SettingsDialog::fill(int _section)
{
    if (const auto make = m_pending.take(_section)) {
        make();
        dress();
        fit();
    }
}

void SettingsDialog::resizeEvent(QResizeEvent* _event)
{
    QDialog::resizeEvent(_event);
    fit();
}

void SettingsDialog::fit()
{
    const bool small = width() < 760;
    m_side->setFixedWidth(small ? 218 : 260);
    layout()->setContentsMargins(small ? 16 : 30, 12, 0, 0);
    const int margin = small ? 22 : 42;
    m_side->layout()->setContentsMargins(small ? 0 : 12, 0, 0, 20);
    const int room = width() - m_side->width() - layout()->contentsMargins().left() - 2 * margin;
    const bool stacked = room < 450;
    for (int i = 0; i < m_pages->count(); ++i) {
        auto scroll = qobject_cast<QScrollArea*>(m_pages->widget(i));
        auto content = scroll ? scroll->widget() : nullptr;
        if (!content) {
            continue;
        }
        content->layout()->setContentsMargins(margin, 2, margin, 60);
        if (auto gallery = content->findChild<LevelGallery*>()) {
            gallery->setRoom(room);
        }
        for (auto line : content->findChildren<QBoxLayout*>("linea")) {
            line->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            for (int j = 0; j < line->count(); ++j) {
                if (auto control = line->itemAt(j)->widget(); control && control->objectName() != "ruta") {
                    line->setAlignment(control, stacked ? Qt::AlignLeft : Qt::AlignVCenter);
                }
            }
        }
    }
}

void SettingsDialog::fillCustomColors()
{
    while (auto item = m_customGrid->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    struct Role {
        QString name;
        QColor Theme::Palette::*color;
    };
    const QVector<Role> roles = {
        { tr("Fondo"), &Theme::Palette::background },    { tr("Texto"), &Theme::Palette::onBackground },
        { tr("Paneles"), &Theme::Palette::surface },     { tr("Texto en paneles"), &Theme::Palette::onSurface },
        { tr("Barras"), &Theme::Palette::primary },      { tr("Texto en barras"), &Theme::Palette::onPrimary },
        { tr("Acento"), &Theme::Palette::accent },       { tr("Error"), &Theme::Palette::error },
    };
    const auto palette = Theme::customPalette();
    for (int i = 0; i < roles.size(); ++i) {
        const auto role = roles.at(i);
        auto swatch = new QPushButton;
        swatch->setFixedSize(56, 32);
        swatch->setCursor(Qt::PointingHandCursor);
        swatch->setToolTip(role.name);
        swatch->setStyleSheet(QString("QPushButton { background: %1; border: 1px solid %2; border-radius: 6px; }")
                                  .arg((palette.*(role.color)).name(),
                                       Theme::between(Glass::palette().onBackground, Glass::palette().background).name()));
        connect(swatch, &QPushButton::clicked, this, [this, role] {
            auto current = Theme::customPalette();
            const QColor chosen = QColorDialog::getColor(current.*(role.color), this, role.name);
            if (!chosen.isValid()) {
                return;
            }
            current.*(role.color) = chosen;
            Theme::setCustomPalette(current);
            fillCustomColors();
        });
        auto caption = new QLabel(role.name);
        caption->setObjectName("pista");
        caption->setFont(Theme::font(Theme::FontRole::Caption));
        m_customGrid->addWidget(swatch, (i / 4) * 2, i % 4, Qt::AlignLeft);
        m_customGrid->addWidget(caption, (i / 4) * 2 + 1, i % 4, Qt::AlignLeft);
    }
}

void SettingsDialog::chooseBackupsFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Carpeta de copias"),
                                                             Preferences::backupsFolder());
    if (folder.isEmpty()) {
        return;
    }
    const QString chosen = QFileInfo(folder).canonicalFilePath();
    const QString project = m_projectPath.isEmpty() ? QString() : QFileInfo(m_projectPath).canonicalFilePath();
    // Con la diagonal: «Faro copias» no está dentro de «Faro».
    if (!project.isEmpty() && (chosen == project || chosen.startsWith(project + '/'))) {
        QMessageBox::warning(this, tr("Carpeta de copias"),
                             tr("Las copias no pueden ir dentro del proyecto: elige otra carpeta."));
        return;
    }
    if (!usable(this, tr("Carpeta de copias"), folder)) {
        return;
    }
    Preferences::setBackupsFolder(folder);
    emit editorSettingsChanged();
    m_backupsFolder->setText(QDir::toNativeSeparators(folder));
    updateBackupsInfo();
}

void SettingsDialog::updateBackupsInfo()
{
    if (!m_backupsInfo) {
        return;
    }
    const auto copies = Backups::list(m_projectPath, Preferences::backupsFolder());
    if (copies.isEmpty()) {
        m_backupsInfo->setText(tr("Todavía no hay copias de este proyecto."));
        return;
    }
    const QLocale spanish(QLocale::Spanish, QLocale::Mexico);
    m_backupsInfo->setText((copies.size() == 1 ? tr("1 copia.") : tr("%1 copias.").arg(copies.size()))
                           + " "
                           + tr("La más reciente: %1.")
                                 .arg(spanish.toString(copies.first().when, "d 'de' MMMM, HH:mm")));
}

void SettingsDialog::showBackupResult(const QString& _path, const QString& _error)
{
    updateBackupsInfo();
    if (_path.isEmpty()) {
        QMessageBox::warning(this, tr("Copia de seguridad"),
                             _error.isEmpty() ? tr("Las copias están apagadas.") : _error);
    }
}

void SettingsDialog::editPersonalDictionary()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Diccionario personal"));
    dialog.resize(380, 460);
    auto layout = new QVBoxLayout(&dialog);
    auto list = new QListWidget;
    list->addItems(Spelling::instance().personalWords());
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    layout->addWidget(list, 1);
    auto buttons = new QHBoxLayout;
    auto remove = new QPushButton(tr("Quitar"));
    connect(remove, &QPushButton::clicked, &dialog, [list] {
        for (auto item : list->selectedItems()) {
            Spelling::instance().removeFromPersonal(item->text());
            delete item;
        }
    });
    auto file = new QPushButton(tr("Mostrar el archivo"));
    connect(file, &QPushButton::clicked, &dialog, [] {
        reveal(Spelling::instance().personalDictionaryPath());
    });
    auto close = new QPushButton(tr("Listo"));
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    buttons->addWidget(remove);
    buttons->addWidget(file);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);
    dialog.exec();
    const int n = int(Spelling::instance().personalWords().size());
    m_personalInfo->setText(n == 1 ? tr("1 palabra") : tr("%1 palabras").arg(n));
    emit editorSettingsChanged();
}

void SettingsDialog::chooseProjectsFolder()
{
    // Solo cambia dónde se crean los proyectos nuevos y cuáles se listan: no mueve nada.
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Carpeta de proyectos"),
                                                             projectsFolder());
    if (folder.isEmpty()) {
        return;
    }
    if (!usable(this, tr("Carpeta de proyectos"), folder)) {
        return;
    }
    RecentProjects::setFolder(folder);
    m_folder->setText(QDir::toNativeSeparators(folder));
    emit projectsFolderChanged(folder);
}

void SettingsDialog::chooseExportFolder()
{
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Carpeta de exportación"),
                                                             Preferences::exportFolder());
    if (folder.isEmpty()) {
        return;
    }
    if (!usable(this, tr("Carpeta de exportación"), folder)) {
        return;
    }
    Preferences::setExportFolder(folder);
    m_exportFolder->setText(QDir::toNativeSeparators(folder));
}

void SettingsDialog::applyTheme()
{
    m_dressed = true;
    const auto& c = Glass::palette();
    const QString muted = Theme::between(c.onBackground, c.background).name();
    const QString line = Glass::css(Glass::line());
    setStyleSheet(
        Glass::styleSheet() + Glass::fieldStyleSheet() + Glass::checkStyleSheet()
        + QStringLiteral("QDialog#ajustes, QScrollArea, QWidget#pagina { background: transparent; }"
                         "QListWidget#secciones { background: transparent; color: %1; border: none; outline: none; }"
                         "QListWidget#secciones::item { padding: 0 12px; border-radius: 14px; }"
                         "QListWidget#secciones::item:hover { background: %2; }"
                         "QListWidget#secciones::item:selected { background: %3; color: %1; }"
                         "QWidget#ajuste { background: transparent; border-bottom: 1px solid %4; }"
                         "QLabel#pista, QLabel#ruta { color: %5; }"
                         "QSpinBox { background: %3; color: %1; border: 1px solid transparent; border-radius: 14px;"
                         " padding: 7px 12px; min-width: 70px; }"
                         "QSpinBox:focus { border-color: %6; }")
              .arg(Glass::css(Glass::ink()), Glass::css(Glass::hover()), Glass::css(Glass::on()), line,
                   Glass::css(Glass::mute()), Glass::css(Glass::accent())));
    dress();
}

void SettingsDialog::dress()
{
    if (!m_dressed) {
        return; // se hará de una vez
    }
    const auto& c = Glass::palette();
    const QString muted = Theme::between(c.onBackground, c.background).name();
    m_sections->setFont(Theme::font(Theme::FontRole::Body1));
    for (int i = 0; i < m_sections->count(); ++i) {
        auto item = m_sections->item(i);
        item->setIcon(Theme::glyphIcon(item->data(Qt::UserRole).toString().toUtf8().constData(),
                                       muted, 20));
    }
    for (auto label : findChildren<QLabel*>()) {
        if (label->objectName() == "titulo") {
            label->setFont(Theme::font(Theme::FontRole::H5));
        } else if (label->objectName() == "nombre") {
            label->setFont(Theme::font(Theme::FontRole::Subtitle1));
        } else if (label->objectName() == "accion" || label->objectName() == "atajo") {
            label->setFont(Theme::font(Theme::FontRole::Body1));
        } else if (label->objectName() == "pista" || label->objectName() == "ruta") {
            label->setFont(Theme::font(Theme::FontRole::Body2));
        }
    }
}

void SettingsDialog::search(const QString& _text)
{
    const QString needle = _text.trimmed();
    if (!needle.isEmpty()) {
        for (int section : m_pending.keys()) {
            fill(section);
        }
    }
    int first = -1;
    for (int i = 0; i < m_pages->count(); ++i) {
        const bool section = m_sections->item(i)->text().contains(needle, Qt::CaseInsensitive);
        bool any = needle.isEmpty() || section;
        auto page = static_cast<QScrollArea*>(m_pages->widget(i))->widget();
        for (auto row : page->findChildren<QWidget*>("ajuste")) {
            if (!row->property("buscable").toBool()) {
                continue;
            }
            bool match = needle.isEmpty() || section;
            for (auto label : row->findChildren<QLabel*>()) {
                match = match || label->text().contains(needle, Qt::CaseInsensitive);
            }
            // Los colores del tema personalizado solo salen con ese tema.
            if (row->isAncestorOf(m_customColors)) {
                match = match && Theme::mode() == Theme::Mode::Custom;
            }
            row->setVisible(match);
            any = any || match;
        }
        m_sections->item(i)->setHidden(!any);
        if (any && first < 0) {
            first = i;
        }
    }
    if (first >= 0 && m_sections->currentItem() && m_sections->currentItem()->isHidden()) {
        m_sections->setCurrentRow(first);
    }
}

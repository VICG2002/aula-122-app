#include "app/settings_history.h"

#include "theme/desk.h"

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QSpinBox>
#include <QVariant>

namespace {
constexpr auto kKey = "historial-clave";
constexpr auto kValue = "historial-valor";
constexpr int kSameGestureMs = 700; //!< arrastrar un deslizador es un solo paso

QVariant valueOf(QWidget* _control)
{
    if (auto combo = qobject_cast<QComboBox*>(_control)) {
        return combo->currentIndex();
    }
    if (auto check = qobject_cast<QCheckBox*>(_control)) {
        return check->isChecked();
    }
    if (auto spin = qobject_cast<QSpinBox*>(_control)) {
        return spin->value();
    }
    if (auto line = qobject_cast<QLineEdit*>(_control)) {
        return line->text();
    }
    return {};
}

/** Pone el valor como si se hubiera elegido a mano: el control hace lo suyo. */
void choose(QWidget* _control, const QVariant& _value)
{
    if (auto combo = qobject_cast<QComboBox*>(_control)) {
        combo->setCurrentIndex(_value.toInt());
        emit combo->activated(_value.toInt());
    } else if (auto check = qobject_cast<QCheckBox*>(_control)) {
        if (check->isChecked() != _value.toBool()) {
            check->click();
        }
    } else if (auto spin = qobject_cast<QSpinBox*>(_control)) {
        spin->setValue(_value.toInt());
    } else if (auto line = qobject_cast<QLineEdit*>(_control)) {
        line->setText(_value.toString());
        emit line->editingFinished();
    }
    _control->setProperty(kValue, valueOf(_control));
}
} // namespace

SettingsHistory* SettingsHistory::instance()
{
    static auto history = new SettingsHistory;
    return history;
}

SettingsHistory::SettingsHistory()
    : m_look(now())
{
    connect(Desk::instance(), &Desk::changed, this, &SettingsHistory::lookChanged);
    connect(Glass::Notifier::instance(), &Glass::Notifier::changed, this, &SettingsHistory::lookChanged);
}

bool SettingsHistory::Look::operator==(const Look& _o) const
{
    return kind == _o.kind && vinyl == _o.vinyl && qFuzzyCompare(1 + darkness, 1 + _o.darkness)
        && glass.light == _o.glass.light && glass.tone == _o.glass.tone
        && qFuzzyCompare(1 + glass.frost, 1 + _o.glass.frost) && qFuzzyCompare(1 + glass.shine, 1 + _o.glass.shine)
        && qFuzzyCompare(1 + glass.colour, 1 + _o.glass.colour)
        && qFuzzyCompare(1 + glass.refraction, 1 + _o.glass.refraction);
}

SettingsHistory::Look SettingsHistory::now()
{
    const auto desk = Desk::instance();
    return { desk->kind(), desk->vinyl(), desk->darkness(), Glass::settings() };
}

void SettingsHistory::put(const Look& _look)
{
    auto desk = Desk::instance();
    desk->setKind(_look.kind);
    desk->setVinyl(_look.vinyl);
    desk->setDarkness(_look.darkness);
    Glass::setSettings(_look.glass);
    m_look = now();
    m_lookAfter.reset();
}

void SettingsHistory::lookChanged()
{
    const Look look = now();
    if (m_looks.travelling() || look == m_look) {
        return; // solo llegó la imagen de la mesa
    }
    const bool otherDesk = look.kind != m_look.kind;
    if (m_lookAfter && !otherDesk && m_lookTime.isValid() && m_lookTime.elapsed() < kSameGestureMs && m_looks.can(true)) {
        *m_lookAfter = look;
    } else {
        m_lookAfter = std::make_shared<Look>(look);
        m_looks.add(look.glass.light != m_look.glass.light || look.glass.tone != m_look.glass.tone ? tr("el vidrio")
                                                                                                    : tr("la mesa y el vidrio"),
                    [this, before = m_look](QString*) { put(before); return true; },
                    [this, after = m_lookAfter](QString*) { put(*after); return true; });
    }
    m_look = look;
    m_lookTime.start();
}

void SettingsHistory::watch(QWidget* _control, const QString& _name)
{
    QList<QWidget*> controls = _control->findChildren<QWidget*>();
    controls.prepend(_control);
    int n = 0;
    for (auto control : std::as_const(controls)) {
        if (!valueOf(control).isValid() || qobject_cast<QAbstractSpinBox*>(control->parentWidget())
            || qobject_cast<QComboBox*>(control->parentWidget())) {
            continue; // el campo de adentro de una lista o de un número
        }
        control->setProperty(kKey, QStringLiteral("%1/%2").arg(_name).arg(n++));
        control->setProperty(kValue, valueOf(control));
        const auto tell = [this, control] { changed(control, valueOf(control)); };
        if (auto combo = qobject_cast<QComboBox*>(control)) {
            connect(combo, &QComboBox::activated, this, tell);
        } else if (auto check = qobject_cast<QCheckBox*>(control)) {
            connect(check, &QCheckBox::clicked, this, tell);
        } else if (auto spin = qobject_cast<QSpinBox*>(control)) {
            connect(spin, &QSpinBox::valueChanged, this, tell);
        } else if (auto line = qobject_cast<QLineEdit*>(control)) {
            connect(line, &QLineEdit::editingFinished, this, tell);
        }
    }
}

void SettingsHistory::changed(QWidget* _control, const QVariant& _value)
{
    const QVariant before = _control->property(kValue);
    if (m_controls.travelling() || before == _value) {
        return;
    }
    _control->setProperty(kValue, _value);
    const QString key = _control->property(kKey).toString();
    const auto put = [this, key](const QVariant& _to) {
        for (auto control : m_page ? m_page->findChildren<QWidget*>() : QList<QWidget*>()) {
            if (control->property(kKey).toString() == key) {
                choose(control, _to);
                return true;
            }
        }
        return false;
    };
    m_controls.add(key.section('/', 0, -2), [put, before](QString*) { return put(before); },
                   [put, _value](QString*) { return put(_value); });
}

bool SettingsHistory::can(bool _back, QWidget* _page) const
{
    return m_looks.can(_back) || (_page && m_controls.can(_back));
}

bool SettingsHistory::travel(bool _back, QWidget* _page, QString* _label, QString* _error)
{
    if (!can(_back, _page)) {
        return false;
    }
    // Lo último que se hizo; al rehacer, lo primero que se había deshecho.
    bool looks = m_looks.can(_back);
    if (looks && _page && m_controls.can(_back)) {
        looks = (m_looks.order(_back) > m_controls.order(_back)) == _back;
    }
    m_page = _page;
    auto& history = looks ? m_looks : m_controls;
    const bool done = history.travel(_back, _label, _error);
    if (!done) {
        history.drop(_back);
    }
    m_page = nullptr;
    return done;
}

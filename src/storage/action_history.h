#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QVector>

#include <functional>

/**
 * Lo que se puede deshacer y rehacer fuera del texto (⌘Z en toda la app, el autor, 22-dic): cada paso sabe
 * regresar y volver a hacerse. Un paso que no se puede deshacer (cambió por fuera, no hay permiso) se
 * queda donde estaba y dice por qué; nunca se da por hecho.
 */
class ActionHistory
{
public:
    struct Step {
        QString label; //!< «Se deshizo: …»
        std::function<bool(QString*)> undo;
        std::function<bool(QString*)> redo;
        qint64 order = 0; //!< cuál fue antes, entre varios historiales
    };

    static constexpr int kMaximumSteps = 5000;

    void add(const QString& _label, std::function<bool(QString*)> _undo, std::function<bool(QString*)> _redo)
    {
        if (m_travelling) {
            return; // lo que cambia por deshacer no es un paso nuevo
        }
        static qint64 order = 0;
        m_undo.append({ _label, std::move(_undo), std::move(_redo), ++order });
        if (m_undo.size() > kMaximumSteps) {
            m_undo.removeFirst();
        }
        m_redo.clear();
    }
    /** Deshace (o rehace) uno. Devuelve si se pudo; si no, por qué en _error. */
    bool travel(bool _back, QString* _label = nullptr, QString* _error = nullptr)
    {
        auto& from = _back ? m_undo : m_redo;
        if (from.isEmpty() || m_travelling) {
            return false;
        }
        const Step step = from.last();
        if (_label) {
            *_label = step.label;
        }
        m_travelling = true;
        const bool done = _back ? step.undo(_error) : step.redo(_error);
        m_travelling = false;
        if (done && !from.isEmpty()) { // al deshacer se pudo cerrar todo
            from.removeLast();
            (_back ? m_redo : m_undo).append(step);
        }
        return done;
    }
    bool can(bool _back) const { return !(_back ? m_undo : m_redo).isEmpty(); }
    qint64 order(bool _back) const
    {
        const auto& steps = _back ? m_undo : m_redo;
        return steps.isEmpty() ? 0 : steps.last().order;
    }
    /** Suelta el paso que no se pudo, para llegar a los de antes. */
    void drop(bool _back)
    {
        auto& steps = _back ? m_undo : m_redo;
        if (!steps.isEmpty()) {
            steps.removeLast();
        }
    }
    bool travelling() const { return m_travelling; }
    void clear()
    {
        m_undo.clear();
        m_redo.clear();
    }

private:
    QVector<Step> m_undo;
    QVector<Step> m_redo;
    bool m_travelling = false;
};

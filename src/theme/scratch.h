#pragma once

#include "memory.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>

/**
 * Una imagen de trabajo del tamaño de la ventana (20 MB) que se reusa de un cuadro a otro: pedirla en cada uno también cuesta.
 * Pasado un rato sin usarse se suelta (`Memory`). Solo el hilo de la interfaz.
 */
class Scratch
{
public:
    /** Una de al menos _size, con lo que tenga adentro. */
    QImage& at(const QSize& _size, QImage::Format _format)
    {
        if (!m_known) {
            m_known = true;
            Memory::watch(qApp, QStringLiteral("lienzos de trabajo"), [this] { return qint64(m_image.sizeInBytes()); },
                          [this](Memory::Want _want) {
                              if (m_image.isNull() || (_want == Memory::Want::Unused && m_used.elapsed() < Memory::quietMs() / 4)) {
                                  return false;
                              }
                              m_image = {};
                              return true;
                          });
        }
        m_used.start();
        if (m_image.width() < _size.width() || m_image.height() < _size.height() || m_image.format() != _format) {
            m_image = QImage(m_image.size().expandedTo(_size), _format);
        }
        return m_image;
    }

private:
    QImage m_image;
    QElapsedTimer m_used;
    bool m_known = false;
};

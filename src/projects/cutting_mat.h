#pragma once

#include "board/board_texture.h"

#include <QColor>
#include <QPointF>
#include <QRectF>

#include <functional>
#include <memory>

class QPainter;
class QWidget;

/**
 * La mesa de la pantalla de proyectos: un tapete de corte de vinil, como los de las papelerías
 * (el autor, 21-dic), azul o verde. Modelo: las fotos que mandó el autor. Tinta clara, cuadrícula de
 * 1 cm con la línea de cada 5 más gruesa, sin diagonales, y los números desde el 0 en las orillas de
 * arriba y de la izquierda. La superficie es de plástico, no de papel; encima, cortes de cúter,
 * manchas, polvo y mugre, con las fotos de Adobe Stock del autor si están (`Textures`).
 *
 * Desde el 21-dic se pinta como el corcho: un pedazo de 48 × 36 cm que se repite sin costura
 * (`BoardTexture`), con todo su desgaste ya puesto. Se hace una vez y queda en la caché de la Mac;
 * las siguientes solo se lee, en otro hilo. La cuadrícula y los números no van en la imagen: se
 * pintan en cada cuadro, nítidos a cualquier zoom, y por ellos asoma una segunda imagen, el mismo
 * tapete impreso entero, que les da la textura de la tinta.
 */
class QPixmap;
class CuttingMat
{
public:
    static CuttingMat& instance();

    /** Píxeles lógicos que mide un centímetro en la pantalla del widget (al 75 % del real). */
    static qreal pixelsPerCm(const QWidget* _widget);
    /** Dónde cae la línea 0 (la esquina de la cuadrícula). */
    static QPointF gridOrigin(qreal _pixelsPerCm);
    /** El color del vinil, y volver a leer cuál se eligió en Ajustes. */
    static QColor baseColor();
    static void reloadColor();

    /** Los píxeles por cm con que conviene leer la imagen para esta pantalla. */
    static int texelsPerCm(qreal _pixelsPerCm, qreal _ratio);
    /** Lee (o hace) las imágenes en otros hilos; _done, cada vez que llega una. */
    /** Empieza a leer el tapete cuanto antes, para la pantalla principal: al arrancar, antes de armar la ventana. */
    static void warmUp();
    void preload(int _texelsPerCm, const std::function<void()>& _done = {});
    /** Se va a ver otra vez: lo que se soltó por no usarse se vuelve a leer desde ya. */
    void wake();
    bool ready() const;
    /** Todavía llega algo: las imágenes, o la exacta del último zoom. */
    bool pending() const;

    /**
     * Pinta _area (en cm del tapete) con un pintor que ya está en centímetros. Con _settled false
     * (zoom en movimiento) estira lo que hay.
     */
    void paint(QPainter* _painter, const QRectF& _area, qreal _pixelsPerCm, qreal _ratio, bool _settled,
               QWidget* _viewport = nullptr);

    /**
     * El tapete quieto, azul o verde, de _size píxeles: un solo pedazo de orilla a orilla, con su
     * cuadrícula y sin números (la mesa detrás de los documentos). Sirve desde cualquier hilo.
     */
    static QImage still(bool _green, const QSize& _size);

private:
    enum class Part { Lines, TopNumbers }; //!< las líneas y lo de la izquierda, o los números de arriba
    /** Lo impreso (cuadrícula, reglas y números) en _area, en cm. Corre en varios hilos a la vez: solo lee. */
    void printGrid(QPainter* _painter, const QRectF& _area, qreal _pixelsPerCm, qreal _ratio, const QPixmap& _level, Part _part) const;
    std::unique_ptr<BoardTexture> m_vinyl;
    std::unique_ptr<BoardTexture> m_ink;
    int m_texels = 0;
    bool m_isGreen = false;
};

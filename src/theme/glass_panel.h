#pragma once

#include "menu_rules.h"

#include <QIcon>
#include <QPixmap>
#include <QPointer>
#include <QToolButton>
#include <QWidget>

#include <functional>

class GlassSkin;
class QHBoxLayout;
class QLabel;
class QPainter;
class QVariantAnimation;
class QVBoxLayout;

/**
 * Una pieza de vidrio que crece desde el botón que la abre y vuelve a él. Mientras cambia de tamaño
 * lo de adentro es una foto; al llegar, lo de verdad: nada se reacomoda en cada cuadro.
 */
class GlassPanel : public QWidget
{
    Q_OBJECT

public:
    GlassPanel(QWidget* _parent, qreal _radius);

    /** Qué papel tiene entre los menús (`Menus::Keeper`) y cómo se cierra cuando le toca ceder o se oprime Esc. */
    void setRole(Menus::Role _role, const std::function<void()>& _leave);
    Menus::Role role() const { return m_role; }
    void leave();

    /** Lo de adentro: ponle un acomodo y sus cosas. */
    QWidget* content() const { return m_content; }
    /** Crece desde _origin (el botón) hasta _final; los dos en coordenadas del padre. */
    void openFrom(const QRect& _origin, const QRect& _final);
    /** Vuelve a _origin y se esconde. */
    void closeTo(const QRect& _origin);
    /** Lo de adentro ya cambió: pasa a _final fundiendo _before (la foto de antes) con lo nuevo. */
    void changeTo(const QRect& _final, const QPixmap& _before);
    /** Lo pone en su lugar sin animar (la ventana cambió de tamaño). */
    void place(const QRect& _final);
    void hideNow();

    /** Abierto, o abriéndose. */
    bool isOpen() const { return m_open; }
    bool isMoving() const;
    QRect finalRect() const { return m_final; }
    QPixmap photo();
    /** Termina ya los acomodos pendientes, antes de que se pinte nada. */
    static void settleLayouts();
    /** Lo mismo, y en _root las barras de desplazamiento: Qt las pone y las quita hasta la siguiente vuelta. */
    static void settleLayouts(QWidget* _root);
    /** De dónde sale lo que se ve a través (un rectángulo del padre, en píxeles); sin ella, de la ventana. */
    std::function<QImage(const QRect&)> backdrop;
    void refreshBackdrop();

signals:
    void opened();
    /** Empieza a cerrarse. */
    void closing();
    void closed();
    /** Cuánto va de la apertura (0 a 1); al cerrar, de 1 a 0. */
    void progressed(qreal _progress);

protected:
    void paintEvent(QPaintEvent* _event) override;
    void resizeEvent(QResizeEvent* _event) override;

private:
    void run(const QRectF& _from, const QRectF& _to, int _ms);
    void step(qreal _t);
    void arrive();
    void occupy(const QRect& _area);

    GlassSkin* m_skin = nullptr;
    QWidget* m_content = nullptr;
    QVariantAnimation* m_animation = nullptr;
    qreal m_radius = 26;
    QRect m_final;
    QRectF m_from, m_to, m_now; //!< en coordenadas del padre
    qreal m_t = 1;
    QPixmap m_before, m_after;
    QRect m_beforeRect;
    enum class Move { None, Opening, Closing, Changing } m_move = Move::None;
    bool m_open = false;
    Menus::Role m_role = Menus::Role::None;
    std::function<void()> m_leave;
};

/** Una tarjeta que sale del menú: se cierra con Esc o picándole afuera. */
class GlassCard : public GlassPanel
{
    Q_OBJECT

public:
    explicit GlassCard(QWidget* _parent);
    /** El botón de donde sale. */
    void setAnchor(QWidget* _anchor) { m_anchor = _anchor; }
    QWidget* anchor() const { return m_anchor; }
    QRect anchorRect() const;
    void open(const QRect& _final);
    void dismiss();
    /** El alto que pide lo de adentro con este ancho. */
    int wantedHeight(int _width);

private:
    QPointer<QWidget> m_anchor;
};

/**
 * La hoja de pantalla completa (Proyecto, Memoria, Estadísticas, Ajustes): una lámina de vidrio con el
 * título, la equis y la página, sobrepuesta a lo que se estaba viendo (las hojas, el corcho o el tapete),
 * un poco oscurecido. Nunca pone la mesa encima (el autor, 21-dic). Lo de atrás es una foto fija: así nada
 * de abajo se vuelve a pintar mientras el vidrio crece.
 */
class PageSheet : public QWidget
{
    Q_OBJECT

public:
    explicit PageSheet(QWidget* _parent);

    /** Abre _page (que pasa a vivir aquí) creciendo desde _origin. _behind: lo que se veía. */
    void present(QWidget* _page, const QString& _title, const QRect& _origin, const QPixmap& _behind);
    /** Se cierra hacia _origin; _behind es lo que queda a la vista. */
    void dismiss(const QRect& _origin, const QPixmap& _behind);
    void hideNow();
    /** Lo de atrás cambió (de color, de tamaño): se vuelve a retratar con esto y se funde. */
    std::function<QPixmap()> lookBehind;
    void refreshBehind();
    bool isOpen() const { return m_open; }
    QWidget* page() const { return m_page; }
    GlassPanel* panel() const { return m_panel; }
    /** El espacio libre a la izquierda (la cápsula). */
    void setLeftInset(int _inset);
    void add(QWidget* _page);
    /** Acomoda y pinta _page una vez sin mostrarla: la primera de verdad sale sin tirón. */
    void warmUp(QWidget* _page);
    /** Solo eso de ponerla en su lugar y a su tamaño, sin dibujarla: el primer paso de `warmUp`. Falso si ahora no se puede. */
    bool adopt(QWidget* _page);
    /** Con menos ancho que esto, los márgenes de las páginas pasan de 42 a kNarrowMargin. */
    static constexpr int kNarrow = 700, kNarrowMargin = 28;
    static int sideMargin(int _width) { return _width < kNarrow ? kNarrowMargin : 42; }
    /**
     * Hasta dónde crece el vidrio con esta página (0: todo el alto). En una ventana grande, una página
     * con poco adentro no se estira hasta quedar vacía (el autor, 22-dic).
     */
    static void setIdealSize(QWidget* _page, int _width, int _height = 0);

signals:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* _event) override;
    void resizeEvent(QResizeEvent* _event) override;
    void mousePressEvent(QMouseEvent* _event) override;

private:
    QRect panelRect() const;
    /** Acomoda el vidrio y, si es angosto, sus márgenes. */
    void arrange();
    void style();
    void setBehind(const QPixmap& _behind, bool _fade);
    /** Pinta lo de atrás en _area; _dim, qué tan oscurecido (0 a 1). */
    void paintBehind(QPainter* _painter, const QRect& _area, qreal _dim) const;

    GlassPanel* m_panel = nullptr;
    QLabel* m_title = nullptr;
    QToolButton* m_close = nullptr;
    QVBoxLayout* m_body = nullptr;
    QHBoxLayout* m_header = nullptr;
    QPointer<QWidget> m_page;
    QPixmap m_behind, m_before; //!< lo de atrás, y lo que se está yendo
    qreal m_beforeOpacity = 0;
    QVariantAnimation* m_blend = nullptr;
    qreal m_progress = 0;
    int m_inset = Menus::kMargin;
    bool m_open = false;
};

/** Un botón redondo de vidrio (la tuerca, el logo, las hojas). */
class GlassButton : public QToolButton
{
public:
    GlassButton(QWidget* _parent, int _side);
    void setGlyph(const char* _glyph, int _size);
    /** Otro diámetro (el tamaño de los widgets cambió con la ventana). */
    void setSide(int _side);
    /** Aparece o se va con un fundido (sin efectos de Qt: leen mal lo de abajo). */
    void fade(bool _shown, int _ms);
    qreal opacity() const { return m_opacity; }

protected:
    void paintEvent(QPaintEvent* _event) override;
    void enterEvent(QEnterEvent* _event) override;
    void leaveEvent(QEvent* _event) override;

private:
    const char* m_glyph = nullptr;
    int m_glyphSize = 22;
    bool m_shown = true;
    qreal m_opacity = 1;
    QVariantAnimation* m_fade = nullptr;
};

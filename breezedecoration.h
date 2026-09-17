#ifndef BREEZE_DECORATION_H
#define BREEZE_DECORATION_H

/*
 * Copyright 2014  Martin Gräßlin <mgraesslin@kde.org>
 * Copyright 2014  Hugo Pereira Da Costa <hugo.pereira@free.fr>
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of
 * the License or (at your option) version 3 or any later version
 * accepted by the membership of KDE e.V. (or its successor approved
 * by the membership of KDE e.V.), which shall act as a proxy
 * defined in Section 14 of version 3 of the license.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "breeze.h"
#include "breezesettings.h"

#include <KDecoration3/DecoratedWindow>
#include <KDecoration3/Decoration>
#include <KDecoration3/DecorationSettings>

#include <QPainterPath>
#include <QPalette>
#include <QVariant>
#include <QVariantAnimation>
#include <QVector>

class QVariantAnimation;

namespace KDecoration3
{
class DecorationButton;
class DecorationButtonGroup;
}

namespace Breeze
{
class SizeGrip;
class Button;
class Decoration : public KDecoration3::Decoration
{
    Q_OBJECT

public:
    //* constructor
    explicit Decoration(QObject *parent = nullptr, const QVariantList &args = QVariantList());

    //* destructor
    virtual ~Decoration();

    //* paint
    void paint(QPainter *painter, const QRectF &repaintRegion) override;

    //* internal settings
    InternalSettingsPtr internalSettings() const
    {
        return m_internalSettings;
    }

    //* caption height
    qreal captionHeight() const;

    //* full titlebar strip, in decoration coordinates
    /** Unlike titleBar(), which is the drag/interaction area and is inset from
     * the decoration edges, this covers every pixel the titlebar paints -
     * including the button groups, which sit outside titleBar() on both sides.
     * Use it as the repaint region whenever button or caption state changes.
     */
    QRectF titleBarStrip() const
    {
        // Standalone (applet) decorations carry no borders, so fall back to the
        // whole decoration rather than returning an empty repaint region.
        const QRectF strip(0, 0, size().width(), borderTop());
        return strip.isEmpty() ? rect() : strip;
    }

    //* titlebar icon size (for icon displayed next to title)
    int titleBarIconSize() const;

    //* button height
    int buttonHeight() const;

    //*@name active state change animation
    //@{
    void setOpacity(qreal);

    qreal opacity() const
    {
        return m_opacity;
    }

    //@}

    //*@name colors
    //@{
    QColor titleBarColor() const;
    QColor outlineColor() const;
    QColor rawTitleBarColor() const;
    QColor fontColor() const;
    //@}

    //*@name maximization modes
    //@{
    inline bool isMaximized() const;
    inline bool isMaximizedHorizontally() const;
    inline bool isMaximizedVertically() const;

    inline bool isLeftEdge() const;
    inline bool isRightEdge() const;
    inline bool isTopEdge() const;
    inline bool isBottomEdge() const;

    inline bool hideTitleBar() const;
    inline int titleBarAlpha() const;
    inline bool matchColorForTitleBar() const;
    inline bool drawBackgroundGradient() const;
    inline bool systemForegroundColor() const;
    //@}

    //*@Decoration has a hovered button
    //@{
    bool m_buttonHovered = false;
    bool buttonHovered() const
    {
        return m_buttonHovered;
    }

signals:
    void buttonHoveredChanged();

public Q_SLOTS:
    void setButtonHovered(bool value);

protected:
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    //@}

public Q_SLOTS:
    bool init() override;

private Q_SLOTS:
    void reconfigure();
    void recalculateBorders();
    void updateButtonsGeometry();
    void updateButtonsGeometryDelayed();
    void updateTitleBar();
    void updateAnimationState();
    void updateSizeGripVisibility();
    void updateBlur();
    void createShadow();

private:
    //* return the rect in which caption will be drawn
    QPair<QRect, Qt::Alignment> captionRect() const;

    void createButtons();
    void paintTitleBar(QPainter *painter, const QRectF &repaintRegion);
    void updateShadow();
    void updateActiveShadow();
    void updateInactiveShadow();
    void rebuildShadowCache();
    void buildShadowSet();
    void calculateWindowAndTitleBarShapes(const bool windowShapeOnly = false);

    //*@name device pixel grid
    //@{
    //* scale the decoration is currently rendered at
    qreal scale() const;
    //* scale the next decoration state will be rendered at
    qreal nextScale() const;
    //@}

    //*@name border size
    //@{
    int borderSize(bool bottom = false) const;
    inline bool hasBorders() const;
    inline bool hasNoBorders() const;
    inline bool hasNoSideBorders() const;
    //@}

    //*@name size grip
    //@{
    void createSizeGrip();
    void deleteSizeGrip();
    SizeGrip *sizeGrip() const
    {
        return m_sizeGrip;
    }
    //@}

    InternalSettingsPtr m_internalSettings;
    KDecoration3::DecorationButtonGroup *m_leftButtons = nullptr;
    KDecoration3::DecorationButtonGroup *m_rightButtons = nullptr;

    //* size grip widget
    SizeGrip *m_sizeGrip = nullptr;

    //* active state change animation
    QVariantAnimation *m_animation;

    //* active state change opacity
    qreal m_opacity = 0;

    //* cached shadow state used to avoid rebuilding blur on every animation tick
    int m_shadowSizeEnum = InternalSettings::ShadowLarge;
    int m_shadowStrength = 255;
    QColor m_shadowColor = Qt::black;
    bool m_specificShadowsInactiveWindows = false;
    int m_shadowSizeEnumInactiveWindows = InternalSettings::ShadowLarge;
    int m_shadowStrengthInactiveWindows = 255;
    QColor m_shadowColorInactiveWindows = Qt::black;
    bool m_shadowCacheValid = false;
    int m_lastShadowAnimationFrame = -1;
    std::shared_ptr<KDecoration3::DecorationShadow> m_activeShadow;
    std::shared_ptr<KDecoration3::DecorationShadow> m_inactiveShadow;
    QVector<std::shared_ptr<KDecoration3::DecorationShadow>> m_shadowTransitionCache;

    //* Rectangular area of titlebar without clipped corners
    QRectF m_titleRect;

    //* Exact titlebar path, with clipped rounded corners
    std::shared_ptr<QPainterPath> m_titleBarPath = std::make_shared<QPainterPath>();
    //* Exact window path, with clipped rounded corners
    std::shared_ptr<QPainterPath> m_windowPath = std::make_shared<QPainterPath>();
};

bool Decoration::hasBorders() const
{
    if (m_internalSettings && m_internalSettings->mask() & BorderSize)
        return m_internalSettings->borderSize() > InternalSettings::BorderNoSides;
    else
        return settings()->borderSize() > KDecoration3::BorderSize::NoSides;
}

bool Decoration::hasNoBorders() const
{
    if (m_internalSettings && m_internalSettings->mask() & BorderSize)
        return m_internalSettings->borderSize() == InternalSettings::BorderNone;
    else
        return settings()->borderSize() == KDecoration3::BorderSize::None;
}

bool Decoration::hasNoSideBorders() const
{
    if (m_internalSettings && m_internalSettings->mask() & BorderSize)
        return m_internalSettings->borderSize() == InternalSettings::BorderNoSides;
    else
        return settings()->borderSize() == KDecoration3::BorderSize::NoSides;
}

bool Decoration::isMaximized() const
{
    return window()->isMaximized() && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::isMaximizedHorizontally() const
{
    return window()->isMaximizedHorizontally() && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::isMaximizedVertically() const
{
    return window()->isMaximizedVertically() && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::isLeftEdge() const
{
    return (window()->isMaximizedHorizontally() || window()->adjacentScreenEdges().testFlag(Qt::LeftEdge))
        && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::isRightEdge() const
{
    return (window()->isMaximizedHorizontally() || window()->adjacentScreenEdges().testFlag(Qt::RightEdge))
        && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::isTopEdge() const
{
    return (window()->isMaximizedVertically() || window()->adjacentScreenEdges().testFlag(Qt::TopEdge)) && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::isBottomEdge() const
{
    return (window()->isMaximizedVertically() || window()->adjacentScreenEdges().testFlag(Qt::BottomEdge))
        && !m_internalSettings->drawBorderOnMaximizedWindows();
}

bool Decoration::hideTitleBar() const
{
    return m_internalSettings->hideTitleBar() == 3 || (m_internalSettings->hideTitleBar() == 1 && window()->isMaximized())
        || (m_internalSettings->hideTitleBar() == 2 && (window()->isMaximized() || window()->isMaximizedVertically() || window()->isMaximizedHorizontally()));
}

int Decoration::titleBarAlpha() const
{
    if (m_internalSettings->opaqueTitleBar())
        return 255;
    int a = m_internalSettings->opacityOverride() > -1 ? m_internalSettings->opacityOverride() : m_internalSettings->backgroundOpacity();
    a = qBound(0, a, 100);
    return qRound(static_cast<qreal>(a) * static_cast<qreal>(2.55));
}

bool Decoration::matchColorForTitleBar() const
{
    return m_internalSettings->matchColorForTitleBar();
}

bool Decoration::drawBackgroundGradient() const
{
    return m_internalSettings->drawBackgroundGradient();
}

bool Decoration::systemForegroundColor() const
{
    return m_internalSettings->systemForegroundColor();
}
}

#endif

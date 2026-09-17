/*
 * Copyright 2014  Martin Gräßlin <mgraesslin@kde.org>
 * Copyright 2014  Hugo Pereira Da Costa <hugo.pereira@free.fr>
 * Copyright 2018  Vlad Zahorodnii <vlad.zahorodnii@kde.org>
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

#include "breezedecoration.h"

#include "breeze.h"
#include "breezesettingsprovider.h"
#include "config-breeze.h"
#include "config/breezeconfigwidget.h"

#include "breezebutton.h"
#include "breezesizegrip.h"

#include "breezeboxshadowrenderer.h"

#include <KDecoration3/DecoratedWindow>
#include <KDecoration3/DecorationButtonGroup>
#include <KDecoration3/DecorationSettings>
#include <KDecoration3/DecorationShadow>
#include <KDecoration3/ScaleHelpers>

#include <KColorUtils>
#include <KConfigGroup>
#include <KPluginFactory>
#include <KSharedConfig>

#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QTextStream>
#include <QTimer>

#include <KIconLoader>

#if BREEZE_HAVE_X11
#include <QtGui/private/qtx11extras_p.h>
#endif

#include <cmath>

K_PLUGIN_FACTORY_WITH_JSON(BreezeDecoFactory, "sierrabreezeenhanced.json", registerPlugin<Breeze::Decoration>(); registerPlugin<Breeze::Button>();
                           // registerPlugin<Breeze::ConfigWidget>();
)

namespace
{
constexpr int s_shadowAnimationFrameCount = 12;

// the light text over a dark titlebar (see Decoration::fontColor): white,
// with an alpha that carries the dimming of an inactive window
constexpr int s_lightTextAlphaActive = 255;
constexpr int s_lightTextAlphaInactive = 128;

struct ShadowParams {
    ShadowParams()
        : offset(QPoint(0, 0))
        , radius(0)
        , opacity(0)
    {
    }

    ShadowParams(const QPoint &offset, int radius, qreal opacity)
        : offset(offset)
        , radius(radius)
        , opacity(opacity)
    {
    }

    QPoint offset;
    int radius;
    qreal opacity;
};

struct CompositeShadowParams {
    CompositeShadowParams() = default;

    CompositeShadowParams(const QPoint &offset, const ShadowParams &shadow1, const ShadowParams &shadow2)
        : offset(offset)
        , shadow1(shadow1)
        , shadow2(shadow2)
    {
    }

    bool isNone() const
    {
        return qMax(shadow1.radius, shadow2.radius) == 0;
    }

    QPoint offset;
    ShadowParams shadow1;
    ShadowParams shadow2;
};

struct RenderShadowParams {
    QPointF offset;
    qreal radius = 0;
    qreal opacity = 0;
};

struct RenderCompositeShadowParams {
    QPointF offset;
    RenderShadowParams shadow1;
    RenderShadowParams shadow2;

    bool isNone() const
    {
        return qMax(shadow1.radius, shadow2.radius) <= 0;
    }
};

const CompositeShadowParams s_shadowParams[] = {
    // None
    CompositeShadowParams(),
    // Small
    CompositeShadowParams(QPoint(0, 4), ShadowParams(QPoint(0, 0), 16, 1), ShadowParams(QPoint(0, -2), 8, 0.4)),
    // Medium
    CompositeShadowParams(QPoint(0, 8), ShadowParams(QPoint(0, 0), 32, 0.9), ShadowParams(QPoint(0, -4), 16, 0.3)),
    // Large
    CompositeShadowParams(QPoint(0, 12), ShadowParams(QPoint(0, 0), 48, 0.8), ShadowParams(QPoint(0, -6), 24, 0.2)),
    // Very large
    CompositeShadowParams(QPoint(0, 16), ShadowParams(QPoint(0, 0), 64, 0.7), ShadowParams(QPoint(0, -8), 32, 0.1))};

inline CompositeShadowParams lookupShadowParams(int size)
{
    switch (size) {
    case Breeze::InternalSettings::ShadowNone:
        return s_shadowParams[0];
    case Breeze::InternalSettings::ShadowSmall:
        return s_shadowParams[1];
    case Breeze::InternalSettings::ShadowMedium:
        return s_shadowParams[2];
    case Breeze::InternalSettings::ShadowLarge:
        return s_shadowParams[3];
    case Breeze::InternalSettings::ShadowVeryLarge:
        return s_shadowParams[4];
    default:
        // Fallback to the Large size.
        return s_shadowParams[3];
    }
}

inline CompositeShadowParams lookupShadowParamsInactiveWindows(int size)
{
    switch (size) {
    case Breeze::InternalSettings::ShadowNoneInactiveWindows:
        return s_shadowParams[0];
    case Breeze::InternalSettings::ShadowSmallInactiveWindows:
        return s_shadowParams[1];
    case Breeze::InternalSettings::ShadowMediumInactiveWindows:
        return s_shadowParams[2];
    case Breeze::InternalSettings::ShadowLargeInactiveWindows:
        return s_shadowParams[3];
    case Breeze::InternalSettings::ShadowVeryLargeInactiveWindows:
        return s_shadowParams[4];
    default:
        // Fallback to the Large size.
        return s_shadowParams[3];
    }
}

inline qreal interpolate(qreal from, qreal to, qreal progress)
{
    return from + (to - from) * progress;
}

inline QPointF interpolate(const QPoint &from, const QPoint &to, qreal progress)
{
    return QPointF(interpolate(from.x(), to.x(), progress), interpolate(from.y(), to.y(), progress));
}

inline RenderShadowParams toRenderShadowParams(const ShadowParams &params)
{
    return RenderShadowParams{QPointF(params.offset), static_cast<qreal>(params.radius), params.opacity};
}

inline RenderCompositeShadowParams toRenderShadowParams(const CompositeShadowParams &params)
{
    return RenderCompositeShadowParams{QPointF(params.offset), toRenderShadowParams(params.shadow1), toRenderShadowParams(params.shadow2)};
}

inline RenderShadowParams interpolateShadowParams(const ShadowParams &from, const ShadowParams &to, qreal progress)
{
    return RenderShadowParams{interpolate(from.offset, to.offset, progress),
                              interpolate(from.radius, to.radius, progress),
                              interpolate(from.opacity, to.opacity, progress)};
}

inline RenderCompositeShadowParams interpolateShadowParams(const CompositeShadowParams &from, const CompositeShadowParams &to, qreal progress)
{
    return RenderCompositeShadowParams{interpolate(from.offset, to.offset, progress),
                                       interpolateShadowParams(from.shadow1, to.shadow1, progress),
                                       interpolateShadowParams(from.shadow2, to.shadow2, progress)};
}

inline qreal animationProgress(const QVariantAnimation *animation, bool isActive)
{
    if (animation->state() == QAbstractAnimation::Running) {
        const QVariant currentValue = animation->currentValue();
        if (currentValue.isValid())
            return currentValue.toReal();

        return animation->direction() == QAbstractAnimation::Forward ? 0.0 : 1.0;
    }

    return isActive ? 1.0 : 0.0;
}

std::shared_ptr<KDecoration3::DecorationShadow> buildShadow(const std::shared_ptr<KDecoration3::DecorationSettings> &settings,
                                                            const Breeze::InternalSettingsPtr &internalSettings,
                                                            const RenderCompositeShadowParams &params,
                                                            const QColor &color,
                                                            qreal strength)
{
    if (params.isNone())
        return {};

    auto withOpacity = [](const QColor &shadowColor, qreal opacity) -> QColor {
        QColor c(shadowColor);
        c.setAlphaF(opacity);
        return c;
    };

    const qreal borderRadius = 0.5 * settings->smallSpacing() * (internalSettings->cornerRadius() + 0.5);
    const qreal boundedStrength = qBound(0.0, strength, 1.0);
    const QSize boxSize = Breeze::BoxShadowRenderer::calculateMinimumBoxSize(std::ceil(2 * settings->smallSpacing() * params.shadow1.radius))
                              .expandedTo(Breeze::BoxShadowRenderer::calculateMinimumBoxSize(std::ceil(2 * settings->smallSpacing() * params.shadow2.radius)));

    Breeze::BoxShadowRenderer shadowRenderer;
    shadowRenderer.setBorderRadius(borderRadius);
    shadowRenderer.setBoxSize(boxSize);
    shadowRenderer.addShadow(params.shadow1.offset, params.shadow1.radius, withOpacity(color, params.shadow1.opacity * boundedStrength));
    shadowRenderer.addShadow(params.shadow2.offset, params.shadow2.radius, withOpacity(color, params.shadow2.opacity * boundedStrength));

    QImage shadowTexture = shadowRenderer.render();

    QPainter painter(&shadowTexture);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRect outerRect = shadowTexture.rect();

    QRect boxRect(QPoint(0, 0), boxSize);
    boxRect.moveCenter(outerRect.center());

    const QMargins padding(static_cast<int>(std::ceil(boxRect.left() - outerRect.left() - Breeze::Metrics::Shadow_Overlap - params.offset.x())),
                           static_cast<int>(std::ceil(boxRect.top() - outerRect.top() - Breeze::Metrics::Shadow_Overlap - params.offset.y())),
                           static_cast<int>(std::ceil(outerRect.right() - boxRect.right() - Breeze::Metrics::Shadow_Overlap + params.offset.x())),
                           static_cast<int>(std::ceil(outerRect.bottom() - boxRect.bottom() - Breeze::Metrics::Shadow_Overlap + params.offset.y())));
    const QRect innerRect = outerRect - padding;

    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    painter.drawRoundedRect(innerRect, borderRadius, borderRadius);
    painter.end();

    auto shadow = std::make_shared<KDecoration3::DecorationShadow>();
    shadow->setPadding(padding);
    shadow->setInnerShadowRect(QRect(outerRect.center(), QSize(1, 1)));
    shadow->setShadow(shadowTexture);
    return shadow;
}

/* Every input buildShadow() depends on. Decorations whose keys compare equal
   produce identical textures, so they can share them. */
struct ShadowCacheKey {
    int smallSpacing = 0;
    int cornerRadius = 0;
    int sizeEnum = 0;
    int strength = 0;
    QRgb color = 0;
    bool specificInactive = false;
    int sizeEnumInactive = 0;
    int strengthInactive = 0;
    QRgb colorInactive = 0;

    bool operator==(const ShadowCacheKey &) const = default;
};

struct ShadowCacheEntry {
    ShadowCacheKey key;
    std::shared_ptr<KDecoration3::DecorationShadow> active;
    std::shared_ptr<KDecoration3::DecorationShadow> inactive;
    QVector<std::shared_ptr<KDecoration3::DecorationShadow>> transition;
};

/* Rendering the shadow set blurs 13 large images on the CPU. Doing that for
   every new window stalls the compositor for tens of milliseconds each time a
   window opens, and keeps a private copy of the textures per window. Share the
   rendered sets between decorations instead, like Breeze does. A few entries
   are kept so that window exceptions with their own shadow or corner settings
   do not evict the common set. */
constexpr int s_shadowCacheCapacity = 4;

QList<ShadowCacheEntry> &shadowCache()
{
    static QList<ShadowCacheEntry> cache;
    return cache;
}
}

namespace Breeze
{

using KDecoration3::ColorGroup;
using KDecoration3::ColorRole;

//________________________________________________________________
Decoration::Decoration(QObject *parent, const QVariantList &args)
    : KDecoration3::Decoration(parent, args)
    , m_animation(new QVariantAnimation(this))
{
}

//________________________________________________________________
Decoration::~Decoration()
{
    deleteSizeGrip();
}

//________________________________________________________________
void Decoration::setOpacity(qreal value)
{
    if (m_opacity == value)
        return;
    m_opacity = value;
    update();

    if (m_sizeGrip)
        m_sizeGrip->update();
}

//________________________________________________________________
QColor Decoration::titleBarColor() const
{
    QColor titleBarColor(this->rawTitleBarColor());
    QColor outlineColor(this->outlineColor());

    auto c(window());
    if (drawBackgroundGradient()) // && c->isActive() )
    {
        if (c->isActive()) {
            if (qGray(titleBarColor.rgb()) > 69) {
                if (outlineColor.isValid())
                    titleBarColor = titleBarColor.darker(115);
            } else {
                if (outlineColor.isValid())
                    titleBarColor = titleBarColor.lighter(115);
            }
        } else {
            if (qGray(titleBarColor.rgb()) > 69) {
                if (outlineColor.isValid())
                    titleBarColor = titleBarColor.darker(110);
            } else {
                if (outlineColor.isValid())
                    titleBarColor = titleBarColor.lighter(110);
            }
        }
    } else if (outlineColor.isValid() && c->isActive()) {
        if (qGray(titleBarColor.rgb()) > 69)
            titleBarColor = titleBarColor.darker(115);
        else
            titleBarColor = titleBarColor.lighter(115);
    } else if (outlineColor.isValid()) {
        if (qGray(titleBarColor.rgb()) > 69)
            titleBarColor = titleBarColor.darker(110);
        else
            titleBarColor = titleBarColor.lighter(110);
    }
    return titleBarColor;
}

//________________________________________________________________
QColor Decoration::outlineColor() const
{
    if (!m_internalSettings->drawTitleBarSeparator())
        return QColor();

    QColor titleBarColor(rawTitleBarColor());

    uint r = qRed(titleBarColor.rgb());
    uint g = qGreen(titleBarColor.rgb());
    uint b = qBlue(titleBarColor.rgb());

    qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);

    QColor outlineColor;
    if (colorConditional > 69) // 255 -186
        outlineColor = titleBarColor.darker(140);
    else
        outlineColor = titleBarColor.lighter(140);

    return outlineColor;
}

//________________________________________________________________
QColor Decoration::rawTitleBarColor() const
{
    auto c = window();
    QColor titleBarColor;

    if (!matchColorForTitleBar()) {
        if (m_animation->state() == QAbstractAnimation::Running) {
            titleBarColor = KColorUtils::mix(c->color(ColorGroup::Inactive, ColorRole::TitleBar), c->color(ColorGroup::Active, ColorRole::TitleBar), m_opacity);
        } else
            titleBarColor = c->color(c->isActive() ? ColorGroup::Active : ColorGroup::Inactive, ColorRole::TitleBar);
        titleBarColor.setAlpha(titleBarAlpha());
    } else {
        titleBarColor = m_internalSettings->titleBarCustomColor();
        if (m_internalSettings->opaqueTitleBar()) {
            titleBarColor.setAlpha(255);
        } else {
            const int alpha = qRound(static_cast<qreal>(titleBarColor.alpha()) * static_cast<qreal>(titleBarAlpha()) / 255.0);
            titleBarColor.setAlpha(alpha);
        }
    }
    return titleBarColor;
}

//________________________________________________________________
QColor Decoration::fontColor() const
{
    auto c = window();

    if (systemForegroundColor()) {
        if (m_animation->state() == QAbstractAnimation::Running) {
            return KColorUtils::mix(c->color(ColorGroup::Inactive, ColorRole::Foreground), c->color(ColorGroup::Active, ColorRole::Foreground), m_opacity);
        } else {
            return c->color(c->isActive() ? ColorGroup::Active : ColorGroup::Inactive, ColorRole::Foreground);
        }
    } else {
        QColor darkTextColor(!c->isActive() && matchColorForTitleBar() ? QColor(81, 102, 107) : QColor(34, 45, 50));
        // QColor lightTextColor(!c->isActive() && matchColorForTitleBar() ? QColor(192, 193, 194) : QColor(250, 251, 252));

        // Alpha based color
        QColor lightTextColor(255, 255, 255, !c->isActive() && matchColorForTitleBar() ? s_lightTextAlphaInactive : s_lightTextAlphaActive);

        QColor titleBarColor = this->titleBarColor();

        uint r = qRed(titleBarColor.rgb());
        uint g = qGreen(titleBarColor.rgb());
        uint b = qBlue(titleBarColor.rgb());

        // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
        // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
        // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
        qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
        if (colorConditional > 186 || g > 186) // ( colorConditional > 186 ) // if ( colorConditional > 150 )
            return darkTextColor;
        else
            return lightTextColor;
    }
}

//________________________________________________________________
void Decoration::setButtonHovered(bool value)
{
    if (m_buttonHovered == value) {
        return;
    }
    m_buttonHovered = value;
    emit buttonHoveredChanged();
}

//________________________________________________________________
void Decoration::hoverMoveEvent(QHoverEvent *event)
{
    if (objectName() != "applet-window-buttons") {
        const bool groupContains = m_leftButtons->geometry().contains(event->position()) || m_rightButtons->geometry().contains(event->position());
        setButtonHovered(groupContains);
    }

    KDecoration3::Decoration::hoverMoveEvent(event);
}

//________________________________________________________________
void Decoration::hoverLeaveEvent(QHoverEvent *event)
{
    setButtonHovered(false);
    KDecoration3::Decoration::hoverLeaveEvent(event);
}

//________________________________________________________________
bool Decoration::init()
{
    auto c = window();

    // active state change animation
    // It is important start and end value are of the same type, hence 0.0 and not just 0
    m_animation->setStartValue(0.0);
    m_animation->setEndValue(1.0);
    // Linear to have the same easing as Breeze animations
    m_animation->setEasingCurve(QEasingCurve::Linear);
    connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        setOpacity(value.toReal());
        if (m_internalSettings && m_specificShadowsInactiveWindows)
            updateShadow();
    });

    reconfigure();
    updateTitleBar();
    auto s = settings();
    connect(s.get(), &KDecoration3::DecorationSettings::borderSizeChanged, this, &Decoration::recalculateBorders);
    connect(s.get(), &KDecoration3::DecorationSettings::borderSizeChanged, this, &Decoration::updateBlur); // for the case when a border with transparency

    // a change in font might cause the borders to change
    connect(s.get(), &KDecoration3::DecorationSettings::fontChanged, this, &Decoration::recalculateBorders); // recalculateBorders();
    connect(s.get(), &KDecoration3::DecorationSettings::fontChanged, this, &Decoration::updateBlur); // for the case when a border with transparency
    connect(s.get(), &KDecoration3::DecorationSettings::spacingChanged, this, &Decoration::recalculateBorders);
    connect(s.get(), &KDecoration3::DecorationSettings::spacingChanged, this, &Decoration::updateBlur); // for the case when a border with transparency

    // buttons
    connect(s.get(), &KDecoration3::DecorationSettings::spacingChanged, this, &Decoration::updateButtonsGeometryDelayed);
    connect(s.get(), &KDecoration3::DecorationSettings::decorationButtonsLeftChanged, this, &Decoration::updateButtonsGeometryDelayed);
    connect(s.get(), &KDecoration3::DecorationSettings::decorationButtonsRightChanged, this, &Decoration::updateButtonsGeometryDelayed);

    // full reconfiguration
    connect(s.get(), &KDecoration3::DecorationSettings::reconfigured, this, &Decoration::reconfigure);
    connect(s.get(), &KDecoration3::DecorationSettings::reconfigured, SettingsProvider::self(), &SettingsProvider::reconfigure, Qt::UniqueConnection);
    connect(s.get(), &KDecoration3::DecorationSettings::reconfigured, this, &Decoration::updateButtonsGeometryDelayed);

    connect(c, &KDecoration3::DecoratedWindow::adjacentScreenEdgesChanged, this, &Decoration::recalculateBorders);
    connect(c, &KDecoration3::DecoratedWindow::maximizedHorizontallyChanged, this, &Decoration::recalculateBorders);
    connect(c, &KDecoration3::DecoratedWindow::maximizedVerticallyChanged, this, &Decoration::recalculateBorders);
    connect(c, &KDecoration3::DecoratedWindow::shadedChanged, this, &Decoration::recalculateBorders);
    connect(c, &KDecoration3::DecoratedWindow::captionChanged, this, [this]() {
        // update the caption area
        update(titleBarStrip());
    });

    connect(c, &KDecoration3::DecoratedWindow::activeChanged, this, &Decoration::updateAnimationState);
    connect(c, &KDecoration3::DecoratedWindow::activeChanged, this, &Decoration::createShadow);
    connect(c, &KDecoration3::DecoratedWindow::activeChanged, this, &Decoration::updateBlur);
    connect(c, &KDecoration3::DecoratedWindow::activeChanged, this, [this]() {
        if (!window()->isActive())
            setButtonHovered(false);
    });
    connect(c, &KDecoration3::DecoratedWindow::widthChanged, this, &Decoration::updateTitleBar);
    connect(c, &KDecoration3::DecoratedWindow::maximizedChanged, this, &Decoration::updateTitleBar);
    // connect(c, &KDecoration3::DecoratedWindow::maximizedChanged, this, &Decoration::setOpaque);
    connect(c, &KDecoration3::DecoratedWindow::sizeChanged, this, &Decoration::updateBlur);

    connect(c, &KDecoration3::DecoratedWindow::widthChanged, this, &Decoration::updateButtonsGeometry);
    connect(c, &KDecoration3::DecoratedWindow::maximizedChanged, this, &Decoration::updateButtonsGeometry);
    connect(c, &KDecoration3::DecoratedWindow::adjacentScreenEdgesChanged, this, &Decoration::updateButtonsGeometry);
    connect(c, &KDecoration3::DecoratedWindow::shadedChanged, this, &Decoration::updateButtonsGeometry);

    // setBorders() only writes the *next* decoration state; borderTop() keeps
    // reporting the previous (or zero) value until the compositor applies it.
    // Everything derived from borderTop() therefore has to be recomputed once
    // the new borders actually become current, otherwise a reconfigure can lay
    // the buttons out against a stale titlebar height.
    connect(this, &KDecoration3::Decoration::bordersChanged, this, &Decoration::updateTitleBar);
    connect(this, &KDecoration3::Decoration::bordersChanged, this, &Decoration::updateButtonsGeometry);
    connect(this, &KDecoration3::Decoration::bordersChanged, this, &Decoration::updateBlur);

    // border and button positions are snapped to the target device pixel grid
    connect(c, &KDecoration3::DecoratedWindow::scaleChanged, this, &Decoration::recalculateBorders);
    connect(c, &KDecoration3::DecoratedWindow::scaleChanged, this, &Decoration::updateButtonsGeometry);
    connect(c, &KDecoration3::DecoratedWindow::nextScaleChanged, this, &Decoration::recalculateBorders);

    createButtons();
    createShadow();

    return true;
}

//________________________________________________________________
void Decoration::updateTitleBar()
{
    auto s = settings();
    auto c = window();
    const bool maximized = isMaximized();
    /* Borders are snapped to the device pixel grid, which on a fractional scale
       makes them fractional in logical pixels (a top of 37 becomes 37.333 at
       1.5). Truncating that back to an int here would draw and shape the
       titlebar shorter than the border reserved for it, which leaves a seam
       under it, and would keep the layout from ever agreeing with the borders
       it was computed from -- so the contents would never settle. */
    const qreal width = maximized ? c->width() : c->width() - 2 * s->largeSpacing() * Metrics::TitleBar_SideMargin;
    const qreal height = maximized ? borderTop() : borderTop() - s->smallSpacing() * Metrics::TitleBar_TopMargin;
    const qreal x = maximized ? 0 : s->largeSpacing() * Metrics::TitleBar_SideMargin;
    const qreal y = maximized ? 0 : s->smallSpacing() * Metrics::TitleBar_TopMargin;
    setTitleBar(QRectF(x, y, width, height));
}

//________________________________________________________________
void Decoration::updateAnimationState()
{
    if (m_internalSettings->animationsEnabled()) {
        auto c = window();
        m_animation->setDirection(c->isActive() ? QAbstractAnimation::Forward : QAbstractAnimation::Backward);
        if (m_animation->state() != QAbstractAnimation::Running)
            m_animation->start();
    } else {
        update();
    }
}

//________________________________________________________________
void Decoration::updateShadow()
{
    auto c = window();

    if (!m_specificShadowsInactiveWindows) {
        updateActiveShadow();
        return;
    }

    if (m_internalSettings->animationsEnabled() && m_animation->state() == QAbstractAnimation::Running && !m_shadowTransitionCache.isEmpty()) {
        const int frame = qBound(0, qRound(animationProgress(m_animation, c->isActive()) * s_shadowAnimationFrameCount), s_shadowAnimationFrameCount);
        if (frame == m_lastShadowAnimationFrame)
            return;

        m_lastShadowAnimationFrame = frame;
        setShadow(m_shadowTransitionCache.at(frame));
    } else if (c->isActive())
        updateActiveShadow();
    else
        updateInactiveShadow();
}

//________________________________________________________________
void Decoration::updateActiveShadow()
{
    m_lastShadowAnimationFrame = -1;
    setShadow(m_activeShadow);
}

//________________________________________________________________
void Decoration::updateInactiveShadow()
{
    m_lastShadowAnimationFrame = -1;
    setShadow(m_inactiveShadow);
}

//________________________________________________________________
void Decoration::rebuildShadowCache()
{
    const ShadowCacheKey key{settings()->smallSpacing(),
                             m_internalSettings->cornerRadius(),
                             m_shadowSizeEnum,
                             m_shadowStrength,
                             m_shadowColor.rgba(),
                             m_specificShadowsInactiveWindows,
                             m_shadowSizeEnumInactiveWindows,
                             m_shadowStrengthInactiveWindows,
                             m_shadowColorInactiveWindows.rgba()};

    auto &cache = shadowCache();
    for (qsizetype i = 0; i < cache.size(); ++i) {
        if (cache.at(i).key == key) {
            // keep the most recently used entry at the front
            cache.move(i, 0);
            const ShadowCacheEntry &entry = cache.constFirst();
            m_activeShadow = entry.active;
            m_inactiveShadow = entry.inactive;
            m_shadowTransitionCache = entry.transition;
            m_lastShadowAnimationFrame = -1;
            m_shadowCacheValid = true;
            return;
        }
    }

    buildShadowSet();

    cache.prepend(ShadowCacheEntry{key, m_activeShadow, m_inactiveShadow, m_shadowTransitionCache});
    if (cache.size() > s_shadowCacheCapacity)
        cache.removeLast();
}

//________________________________________________________________
void Decoration::buildShadowSet()
{
    m_activeShadow = buildShadow(settings(),
                                 m_internalSettings,
                                 toRenderShadowParams(lookupShadowParams(m_shadowSizeEnum)),
                                 m_shadowColor,
                                 static_cast<qreal>(m_shadowStrength) / 255.0);

    m_inactiveShadow.reset();
    m_shadowTransitionCache.clear();
    m_lastShadowAnimationFrame = -1;

    if (!m_specificShadowsInactiveWindows) {
        m_shadowCacheValid = true;
        return;
    }

    m_inactiveShadow = buildShadow(settings(),
                                   m_internalSettings,
                                   toRenderShadowParams(lookupShadowParamsInactiveWindows(m_shadowSizeEnumInactiveWindows)),
                                   m_shadowColorInactiveWindows,
                                   static_cast<qreal>(m_shadowStrengthInactiveWindows) / 255.0);

    m_shadowTransitionCache.reserve(s_shadowAnimationFrameCount + 1);
    const CompositeShadowParams inactiveParams = lookupShadowParamsInactiveWindows(m_shadowSizeEnumInactiveWindows);
    const CompositeShadowParams activeParams = lookupShadowParams(m_shadowSizeEnum);
    const qreal inactiveStrength = static_cast<qreal>(m_shadowStrengthInactiveWindows) / 255.0;
    const qreal activeStrength = static_cast<qreal>(m_shadowStrength) / 255.0;

    for (int frame = 0; frame <= s_shadowAnimationFrameCount; ++frame) {
        if (frame == 0) {
            m_shadowTransitionCache.append(m_inactiveShadow);
            continue;
        }

        if (frame == s_shadowAnimationFrameCount) {
            m_shadowTransitionCache.append(m_activeShadow);
            continue;
        }

        const qreal progress = static_cast<qreal>(frame) / s_shadowAnimationFrameCount;
        m_shadowTransitionCache.append(buildShadow(settings(),
                                                   m_internalSettings,
                                                   interpolateShadowParams(inactiveParams, activeParams, progress),
                                                   KColorUtils::mix(m_shadowColorInactiveWindows, m_shadowColor, progress),
                                                   interpolate(inactiveStrength, activeStrength, progress)));
    }

    m_shadowCacheValid = true;
}

//________________________________________________________________
void Decoration::updateSizeGripVisibility()
{
    auto c = window();
    if (m_sizeGrip) {
        m_sizeGrip->setVisible(c->isResizeable() && !isMaximized() && !c->isShaded());
    }
}

//________________________________________________________________
int Decoration::borderSize(bool bottom) const
{
    const int baseSize = settings()->smallSpacing();
    if (m_internalSettings && (m_internalSettings->mask() & BorderSize)) {
        switch (m_internalSettings->borderSize()) {
        case InternalSettings::BorderNone:
            return 0;
        case InternalSettings::BorderNoSides:
            return bottom ? qMax(4, baseSize) : 0;
        default:
        case InternalSettings::BorderTiny:
            return 1;
        case InternalSettings::BorderNormal:
            return bottom ? qMax(4, baseSize) : baseSize;
        case InternalSettings::BorderLarge:
            return baseSize * 2;
        case InternalSettings::BorderVeryLarge:
            return baseSize * 3;
        case InternalSettings::BorderHuge:
            return baseSize * 4;
        case InternalSettings::BorderVeryHuge:
            return baseSize * 5;
        case InternalSettings::BorderOversized:
            return baseSize * 6;
        }
    } else {
        switch (settings()->borderSize()) {
        case KDecoration3::BorderSize::None:
            return 0;
        case KDecoration3::BorderSize::NoSides:
            return bottom ? qMax(4, baseSize) : 0;
        default:
        case KDecoration3::BorderSize::Tiny:
            return 1;
        case KDecoration3::BorderSize::Normal:
            return bottom ? qMax(4, baseSize) : baseSize;
        case KDecoration3::BorderSize::Large:
            return baseSize * 2;
        case KDecoration3::BorderSize::VeryLarge:
            return baseSize * 3;
        case KDecoration3::BorderSize::Huge:
            return baseSize * 4;
        case KDecoration3::BorderSize::VeryHuge:
            return baseSize * 5;
        case KDecoration3::BorderSize::Oversized:
            return baseSize * 6;
        }
    }
}

//________________________________________________________________
void Decoration::reconfigure()
{
    m_internalSettings = SettingsProvider::self()->internalSettings(this);

    // animation
    m_animation->setDuration(m_internalSettings->animationsDuration());

    // borders
    recalculateBorders();

    updateBlur();

    // shadow
    createShadow();

    // size grip
    if (borderSize() <= 1 && m_internalSettings->drawSizeGrip())
        createSizeGrip();
    else
        deleteSizeGrip();
}

//________________________________________________________________
qreal Decoration::scale() const
{
    const qreal value = window()->scale();
    return value > 0 ? value : 1.0;
}

//________________________________________________________________
qreal Decoration::nextScale() const
{
    const qreal value = window()->nextScale();
    return value > 0 ? value : scale();
}

//________________________________________________________________
void Decoration::recalculateBorders()
{
    auto c = window();
    auto s = settings();

    // left, right and bottom borders
    const int left = isLeftEdge() ? 0 : borderSize();
    const int right = isRightEdge() ? 0 : borderSize();
    const int bottom = (c->isShaded() || isBottomEdge()) ? 0 : borderSize(true);

    int top = 0;
    if (hideTitleBar())
        top = bottom;
    else {
        QFontMetrics fm(s->font());
        top += qMax(fm.height(), buttonHeight());

        // padding below
        // extra pixel is used for the active window outline
        const int baseSize = s->smallSpacing();
        top += baseSize * Metrics::TitleBar_BottomMargin + m_internalSettings->buttonPadding(); // + 1;

        // padding above
        top += baseSize * TitleBar_TopMargin + m_internalSettings->buttonPadding();
    }

    // Borders are logical pixels, but KWin positions the window contents on the
    // device pixel grid. On a fractional scale an unsnapped border leaves the
    // titlebar edge half a device pixel away from the contents, which shows up
    // as a thin, more transparent seam under the titlebar.
    const qreal scale = nextScale();
    setBorders(QMarginsF(KDecoration3::snapToPixelGrid(static_cast<qreal>(left), scale),
                         KDecoration3::snapToPixelGrid(static_cast<qreal>(top), scale),
                         KDecoration3::snapToPixelGrid(static_cast<qreal>(right), scale),
                         KDecoration3::snapToPixelGrid(static_cast<qreal>(bottom), scale)));

    // extended sizes
    const int extSize = s->largeSpacing();
    int extHSides = 0;
    int extVSides = 0;
    if (borderSize() <= 1) {
        if (!isMaximizedHorizontally())
            extHSides = extSize;
        if (!isMaximizedVertically())
            extVSides = extSize;
    }

    setResizeOnlyBorders(QMargins(extHSides, extVSides, extHSides, extVSides));
}

//________________________________________________________________
void Decoration::createButtons()
{
    m_leftButtons = new KDecoration3::DecorationButtonGroup(KDecoration3::DecorationButtonGroup::Position::Left, this, &Button::create);
    m_rightButtons = new KDecoration3::DecorationButtonGroup(KDecoration3::DecorationButtonGroup::Position::Right, this, &Button::create);
    updateButtonsGeometryDelayed(); // Calling delayed function because borderTop() is signaling 0 initially.
}

void Decoration::updateBlur()
{
    // access client
    auto c = window();
    Q_ASSERT(c);

    // disable blur if the titlebar is opaque
    if ((m_internalSettings->opaqueTitleBar() && c->isMaximized()) || (m_opacity == 100 && this->titleBarColor().alpha() == 255)) { // opaque titlebar colours
        setBlurRegion(QRegion());
    } else { // transparent titlebar colours
        calculateWindowAndTitleBarShapes(true); // refreshes m_windowPath
        setBlurRegion(QRegion(m_windowPath->toFillPolygon().toPolygon()));
    }
}

void Decoration::calculateWindowAndTitleBarShapes(const bool windowShapeOnly)
{
    auto c = window();
    Q_ASSERT(c);
    auto s = settings();

    if (!windowShapeOnly || c->isShaded()) {
        // set titleBar geometry and path
        m_titleRect = QRectF(QPointF(0, 0), QSizeF(size().width(), borderTop()));
        m_titleBarPath->clear(); // clear the path for subsequent calls to this function
        if (isMaximized() || !s->isAlphaChannelSupported()) {
            m_titleBarPath->addRect(m_titleRect);
        } else if (c->isShaded()) {
            m_titleBarPath->addRoundedRect(m_titleRect,
                                           0.5 * s->smallSpacing() * m_internalSettings->cornerRadius(),
                                           0.5 * s->smallSpacing() * m_internalSettings->cornerRadius());
        } else {
            QPainterPath clipRect;
            clipRect.addRect(m_titleRect);

            // the rect is made a little bit larger to be able to clip away the rounded corners at the bottom and sides
            m_titleBarPath->addRoundedRect(m_titleRect.adjusted(isLeftEdge() ? -0.5 * s->smallSpacing() * m_internalSettings->cornerRadius() : 0,
                                                                isTopEdge() ? -0.5 * s->smallSpacing() * m_internalSettings->cornerRadius() : 0,
                                                                isRightEdge() ? 0.5 * s->smallSpacing() * m_internalSettings->cornerRadius() : 0,
                                                                0.5 * s->smallSpacing() * m_internalSettings->cornerRadius()),
                                           0.5 * s->smallSpacing() * m_internalSettings->cornerRadius(),
                                           0.5 * s->smallSpacing() * m_internalSettings->cornerRadius());

            *m_titleBarPath = m_titleBarPath->intersected(clipRect);
        }
    }

    // set windowPath
    m_windowPath->clear(); // clear the path for subsequent calls to this function
    if (!c->isShaded()) {
        if (s->isAlphaChannelSupported() && !isMaximized())
            m_windowPath->addRoundedRect(rect(),
                                         0.5 * s->smallSpacing() * m_internalSettings->cornerRadius(),
                                         0.5 * s->smallSpacing() * m_internalSettings->cornerRadius());
        else
            m_windowPath->addRect(rect());
    } else {
        *m_windowPath = *m_titleBarPath;
    }
}

//________________________________________________________________
void Decoration::updateButtonsGeometryDelayed()
{
    QTimer::singleShot(0, this, &Decoration::updateButtonsGeometry);
}

//________________________________________________________________
void Decoration::updateButtonsGeometry()
{
    const auto s = settings();

    // borderTop() reports the applied state, which lags behind setBorders(). Laying
    // the buttons out against a titlebar that does not exist yet collapses iconTop
    // to zero and pins them to the top window edge; bordersChanged() calls us again
    // once the real height is current.
    if (!hideTitleBar() && borderTop() <= 0)
        return;

    const qreal pixelScale = scale();
    const int iconSize = buttonHeight();
    const int topPadding = s->smallSpacing() * Metrics::TitleBar_TopMargin;
    const int iconTop = qMax(0, topPadding + qRound((captionHeight() - iconSize) / 2.0));
    const qreal edgeTopPadding = isTopEdge() ? iconTop : 0;
    // Glyphs are drawn from this offset, so keep it on the device pixel grid.
    // Otherwise the same button rasterizes differently depending on how the
    // repaint region happens to round, which makes it jitter on hover.
    const qreal iconOffsetY = KDecoration3::snapToPixelGrid(edgeTopPadding, pixelScale);
    const qreal hitHeight = edgeTopPadding + iconSize;
    const qreal groupTop = KDecoration3::snapToPixelGrid(isTopEdge() ? 0 : iconTop, pixelScale);
    const qreal spacing = 0.5 * s->smallSpacing() * m_internalSettings->buttonSpacing();
    const qreal horizontalMargin = 0.5 * s->smallSpacing()
        * (m_internalSettings->buttonPadding() + m_internalSettings->hOffset());

    m_leftButtons->setSpacing(spacing);
    m_rightButtons->setSpacing(spacing);

    // Always reset the complete visual state first. In particular, this removes
    // edge offsets when a window is restored or its button layout is changed.
    const auto resetButtons = [iconSize, hitHeight, iconOffsetY](KDecoration3::DecorationButtonGroup *group) {
        for (KDecoration3::DecorationButton *decorationButton : group->buttons()) {
            auto *button = static_cast<Button *>(decorationButton);
            decorationButton->setGeometry(QRectF(QPointF(), QSizeF(iconSize, hitHeight)));
            button->setFlag(Button::FlagNone);
            button->setIconSize(QSize(iconSize, iconSize));
            button->setIconOffset(QPointF(0, iconOffsetY));
        }
    };
    resetButtons(m_leftButtons);
    resetButtons(m_rightButtons);

    // KDecoration lays a group out in the application's layout direction. Pick
    // the physically outermost visible button, including in right-to-left UI.
    const bool rightToLeft = QGuiApplication::layoutDirection() == Qt::RightToLeft;
    const auto outerButton = [rightToLeft](KDecoration3::DecorationButtonGroup *group, bool leftSide) -> Button * {
        const auto buttons = group->buttons();
        const bool fromFront = leftSide != rightToLeft;
        for (qsizetype i = 0; i < buttons.size(); ++i) {
            KDecoration3::DecorationButton *button = buttons.at(fromFront ? i : buttons.size() - 1 - i);
            if (button->isVisible()) {
                return static_cast<Button *>(button);
            }
        }
        return nullptr;
    };

    if (Button *button = outerButton(m_leftButtons, true)) {
        if (isLeftEdge()) {
            // Place the group at x=0 and use the usual visual inset as extra
            // hit area. The glyph itself remains aligned with restored windows.
            const qreal edgeInset = KDecoration3::snapToPixelGrid(qMax<qreal>(0, horizontalMargin), pixelScale);
            button->setGeometry(QRectF(QPointF(), QSizeF(iconSize + edgeInset, hitHeight)));
            button->setIconOffset(QPointF(edgeInset, iconOffsetY));
            m_leftButtons->setPos(QPointF(0, groupTop));
        } else {
            m_leftButtons->setPos(QPointF(KDecoration3::snapToPixelGrid(horizontalMargin + borderLeft(), pixelScale), groupTop));
        }
    }

    if (Button *button = outerButton(m_rightButtons, false)) {
        if (isRightEdge()) {
            const qreal edgeInset = KDecoration3::snapToPixelGrid(qMax<qreal>(0, horizontalMargin), pixelScale);
            button->setGeometry(QRectF(QPointF(), QSizeF(iconSize + edgeInset, hitHeight)));
            m_rightButtons->setPos(QPointF(KDecoration3::snapToPixelGrid(size().width() - m_rightButtons->geometry().width(), pixelScale), groupTop));
        } else {
            m_rightButtons->setPos(
                QPointF(KDecoration3::snapToPixelGrid(size().width() - m_rightButtons->geometry().width() - horizontalMargin - borderRight(), pixelScale),
                        groupTop));
        }
    }

    update();
}

//________________________________________________________________
void Decoration::paint(QPainter *painter, const QRectF &repaintRegion)
{
    // TODO: optimize based on repaintRegion
    auto c = window();
    auto s = settings();

    QColor titleBarColor = this->titleBarColor();

    // paint background
    if (!c->isShaded()) {
        painter->fillRect(rect(), Qt::transparent);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setBrush(titleBarColor);

        // clip away the top part
        if (!hideTitleBar())
            painter->setClipRect(QRectF(0, borderTop(), size().width(), size().height() - borderTop()), Qt::IntersectClip);

        // When no borders set, outline will be drawn by shader
        QPen border_pen1;
        if (borderSize() == 0)
            border_pen1 = QPen(titleBarColor);
        else
            border_pen1 = QPen(titleBarColor.darker(125));

        painter->setPen(border_pen1);
        if (s->isAlphaChannelSupported()) {
            painter->drawRoundedRect(rect(),
                                     0.5 * s->smallSpacing() * m_internalSettings->cornerRadius(),
                                     0.5 * s->smallSpacing() * m_internalSettings->cornerRadius());
        } else {
            painter->drawRect(rect());
        }

        painter->restore();
    }

    paintTitleBar(painter, repaintRegion);

    if (hasBorders()) {
        painter->save();
        // painter->setRenderHint(QPainter::Antialiasing, false);
        painter->setBrush(Qt::NoBrush);

        QPen border_pen1(titleBarColor.darker(125));
        painter->setPen(border_pen1);
        if (s->isAlphaChannelSupported())
            painter->drawRoundedRect(rect(),
                                     0.5 * s->smallSpacing() * m_internalSettings->cornerRadius(),
                                     0.5 * s->smallSpacing() * m_internalSettings->cornerRadius());
        else
            painter->drawRect(rect());

        painter->restore();
    }
}

//________________________________________________________________
/* "Mac white": the title is drawn the way macOS draws a label over a frosted
   surface, instead of by making it transparent. Transparency drains the color
   out of a text and leaves it grey; this adds light to the titlebar instead,
   so the tint of the surface and the blur behind it show through the
   letterforms. The recipe is MacWhiteLabel.qml's: white glyphs at some
   opacity, put through QtQuick MultiEffect's brightness/contrast stage. The
   app name runs its subdued variant as it is there; the title its prominent
   one, retuned by eye.

   That stage, per channel of a premultiplied glyph pixel with alpha a, is
   rgb = (rgb - 0.5a)(1 + contrast) + 0.5a + brightness*a. For a white glyph
   rgb == a, so it collapses to rgb = gain*a with gain = 0.5*contrast + 1 +
   brightness, and the color channels end up past the alpha beside them. Such
   a pixel isn't a legal color, but it is a legal premultiplied value, and an
   ordinary source-over of it adds its light while hiding only what its alpha
   says: the app name adds some forty percent of white and hides three
   percent, the title adds 81 percent and hides 20. Nothing underneath
   has to be read for that, which matters because the blur belongs to the
   compositor.

   `strength` is what the layer is finally worth beyond its variant: the
   AppNameOpacity setting, and the dimming of an inactive window. The gain is
   applied to the layer as a whole rather than to each pixel, and capped at
   white there. Neither variant reaches the cap, but a per-pixel cap would
   push the antialiasing of one that did to solid and bloom its edges. */
struct MacWhiteStyle {
    qreal alpha; // what a fully covered glyph hides: the QML's color alpha times its opacity
    qreal brightness;
    qreal contrast;
};
constexpr MacWhiteStyle s_macWhiteSubdued{8.0 / 255.0, 8.8, 6.6}; // "sub": #08FFFFFF at opacity 1
/* "main" is white at opacity 0.44 with brightness 0.88 and contrast 0.1: a gain
   of 1.93, adding 85% of white and hiding 44%. Tuned by eye from there, the
   light held near that while the alpha came down so that more of the surface
   shows through the letters: brightness = light / alpha - 0.5 * contrast - 1 */
constexpr MacWhiteStyle s_macWhiteTitle{0.2, 3.0, 0.1}; // adds 81% of white, hides 20%

static void drawVibrantText(QPainter *painter, int x, int baseline, const QString &text,
                            const QColor &color, const MacWhiteStyle &style, qreal strength)
{
    if (text.isEmpty() || !color.isValid())
        return;
    const qreal alpha = qBound(0.0, style.alpha, 1.0);
    strength = qBound(0.0, strength, 1.0);
    if (alpha <= 0.0 || strength <= 0.0)
        return;

    const QFontMetrics fm(painter->font());
    constexpr qreal pad = 2.0; // room for whatever antialiasing hangs over the box
    const QSizeF boxSize(fm.horizontalAdvance(text) + 2 * pad, fm.height() + 2 * pad);
    if (boxSize.isEmpty())
        return;

    /* A decoration is painted in logical coordinates that the compositor
       scales, and that scale can be a fraction. The layer must therefore be
       rasterized at the scale the painter really draws at: rasterizing it at
       one and leaving the painter to magnify it resamples the glyphs, which
       makes them soft and lets them swim by a fraction of a pixel as the window
       moves. Its origin is put on the device pixel grid for the same reason,
       as the geometry of everything else here is. */
    qreal pixelScale = painter->deviceTransform().m11();
    if (!(pixelScale > 0.0))
        pixelScale = 1.0;
    const QPointF origin = KDecoration3::snapToPixelGrid(
        QPointF(x - pad, baseline - fm.ascent() - pad), pixelScale);

    QImage layer(static_cast<int>(boxSize.width() * pixelScale + 0.999),
                 static_cast<int>(boxSize.height() * pixelScale + 0.999),
                 QImage::Format_ARGB32_Premultiplied);
    if (layer.isNull())
        return;
    layer.setDevicePixelRatio(pixelScale);
    layer.fill(Qt::transparent);
    {
        QPainter p(&layer);
        p.setFont(painter->font());
        p.setRenderHint(QPainter::TextAntialiasing,
                        painter->testRenderHint(QPainter::TextAntialiasing));
        /* laid down opaque, so that the layer holds the coverage of the
           antialiasing at its full precision. The alpha is applied below,
           unrounded: for the app name it is a handful of units that the gain
           then multiplies by more than ten, so drawing at it would quantize
           the coverage into as many steps as it has units, and the setting
           would move in jumps */
        QColor pen(color);
        pen.setAlpha(255);
        p.setPen(pen);
        p.drawText(QPointF(x - origin.x(), baseline - origin.y()), text);
    }

    /* what a fully covered pixel ends at, in units of 255: its alpha, and per
       channel the light the recipe gives that alpha, capped for the layer as
       a whole (see above); both scaled by the strength */
    const qreal layerAlpha = alpha * strength * 255.0;
    const auto light = [&style, alpha, strength](qreal c) {
        const qreal pushed = alpha * ((c - 0.5) * (1.0 + style.contrast) + 0.5 + style.brightness);
        return qMin(1.0, pushed) * strength * 255.0;
    };
    const qreal lightR = light(color.redF());
    const qreal lightG = light(color.greenF());
    const qreal lightB = light(color.blueF());

    for (int y = 0; y < layer.height(); ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(layer.scanLine(y));
        for (int i = 0; i < layer.width(); ++i) {
            const int coverage = qAlpha(line[i]);
            if (coverage == 0)
                continue;
            const qreal c = coverage / 255.0;
            line[i] = qRgba(qRound(c * lightR), qRound(c * lightG), qRound(c * lightB),
                            qRound(c * layerAlpha));
        }
    }

    painter->save();
    /* An ordinary source-over of the layer, in two passes, because the raster
       engine adds a premultiplied source to its destination with a packed add
       that trusts no channel to pass its alpha -- which this layer does on
       purpose, so over a light titlebar a channel would overflow into the next
       one and the text would come out dark. DestinationOut first hides what
       the layer's alpha says it hides, and ignores the layer's color; Plus
       then adds the layer's light and alpha, saturating rather than
       overflowing. Together they are exactly src + dst * (1 - src.alpha),
       which is what lets the title be nearly opaque rather than solid: added
       alone, its alpha would only pile onto the titlebar's. */
    painter->setCompositionMode(QPainter::CompositionMode_DestinationOut);
    painter->drawImage(origin, layer);
    painter->setCompositionMode(QPainter::CompositionMode_Plus);
    painter->drawImage(origin, layer);
    painter->restore();
}

//________________________________________________________________
void Decoration::paintTitleBar(QPainter *painter, const QRectF &repaintRegion)
{
    // Extend titleRect by 1 pixel at the bottom to prevent anti-aliasing gaps
    // between the title bar and window content area
    const QRectF titleRect(QPointF(0, 0), QSizeF(size().width(), borderTop() + 1));
    if (!titleRect.intersects(repaintRegion))
        return;

    auto c = window();
    QColor outlineColor(this->outlineColor());
    QColor titleBarColor = this->titleBarColor();

    painter->save();
    painter->setPen(Qt::NoPen);

    // render a linear gradient on title area
    if (drawBackgroundGradient()) {
        QLinearGradient gradient(0, 0, 0, titleRect.height() - 1); // gradient stops at original borderTop()
        int b = m_internalSettings->gradientOverride() > -1 ? m_internalSettings->gradientOverride() : m_internalSettings->backgroundGradientIntensity();
        if (!c->isActive())
            b *= 0.5;
        b = qBound(0, b, 100);
        gradient.setColorAt(0.0, titleBarColor.lighter(100 + b));
        gradient.setColorAt(1.0, titleBarColor);
        painter->setBrush(gradient);
    } else
        painter->setBrush(titleBarColor);

    auto s = settings();
    if (!s->isAlphaChannelSupported())
        painter->drawRect(titleRect);
    else if (!hasBorders()) {
        // Clip to original titleRect height to maintain proper visual boundary
        painter->setClipRect(QRectF(0, 0, size().width(), borderTop()), Qt::IntersectClip);
        // the rect is made a little bit larger to be able to clip away the rounded corners at the bottom and sides
        QRectF adjustetTitleRect = titleRect.adjusted(isLeftEdge() ? -m_internalSettings->cornerRadius() : 0,
                                                      isTopEdge() ? -m_internalSettings->cornerRadius() : 0,
                                                      isRightEdge() ? m_internalSettings->cornerRadius() : 0,
                                                      m_internalSettings->cornerRadius());

        painter->drawRoundedRect(adjustetTitleRect, m_internalSettings->cornerRadius(), m_internalSettings->cornerRadius());
    } else {
        painter->drawRoundedRect(titleRect, m_internalSettings->cornerRadius(), m_internalSettings->cornerRadius());
    }

    const QRectF originalTitleRect(QPointF(0, 0), QSizeF(size().width(), borderTop()));
    if (!c->isShaded() && !hideTitleBar() && outlineColor.isValid()) {
        // outline
        painter->setRenderHint(QPainter::Antialiasing, false);
        painter->setBrush(Qt::NoBrush);
        QPen pen(outlineColor);
        pen.setWidth(1);
        painter->setPen(pen);
        painter->drawLine(originalTitleRect.bottomLeft() + QPointF(borderSize(), 0), originalTitleRect.bottomRight() - QPointF(borderSize(), 0));
    }

    painter->restore();

    if (!hideTitleBar()) {
        // draw all buttons
        m_leftButtons->paint(painter, repaintRegion);
        m_rightButtons->paint(painter, repaintRegion);

        // a hidden title leaves only the buttons: neither the icon nor the caption
        if (m_internalSettings->hideWindowTitle())
            return;

        // draw caption
        painter->setFont(s->font());
        painter->setPen(fontColor());

        const auto cR = captionRect();

        // Calculate icon dimensions
        const int iconSize = titleBarIconSize();
        const int iconSpacing = m_internalSettings->titleBarIconSpacing();
        const bool showIcon = m_internalSettings->showTitleBarIcon() && iconSize > 0;
        const bool iconIncludedInAlignment = m_internalSettings->iconIncludedInAlignment() && showIcon;

        // Total width of icon + spacing (if icon is shown)
        const int iconTotalWidth = showIcon ? (iconSize + iconSpacing) : 0;

        // Allow text to use up to 85% of available width (leaving ~15% gap to buttons)
        const int availableWidth = cR.first.width();
        const int maxTextWidth = qMax(0, static_cast<int>(availableWidth * 0.85) - iconTotalWidth);
        const QString caption = painter->fontMetrics().elidedText(c->caption(), Qt::ElideMiddle, maxTextWidth);

        // Calculate the actual text position based on alignment
        const int textWidth = painter->fontMetrics().horizontalAdvance(caption);
        const int combinedWidth = iconTotalWidth + textWidth;

        int textX;

        if (cR.second & Qt::AlignHCenter) {
            // Center aligned
            if (iconIncludedInAlignment) {
                // Center the combined (icon + spacing + text) width
                textX = cR.first.left() + (cR.first.width() - combinedWidth) / 2 + iconTotalWidth;
            } else {
                // Center only the text (icon placed to its left)
                textX = cR.first.left() + (cR.first.width() - textWidth) / 2;
            }
        } else if (cR.second & Qt::AlignRight) {
            // Right aligned
            textX = cR.first.right() - textWidth;
        } else {
            // Left aligned
            textX = cR.first.left() + iconTotalWidth;
        }

        // For center alignment with icon, ensure icon doesn't go past left boundary
        // but don't clamp the right side - text truncation handles that
        if (showIcon && (cR.second & Qt::AlignHCenter)) {
            const int minTextX = cR.first.left() + iconTotalWidth;
            if (textX < minTextX) {
                textX = minTextX;
            }
        }

        // draw app icon just before the title text
        const int iconY = cR.first.top() + (cR.first.height() - iconSize) / 2;
        const int iconX = textX - iconSpacing - iconSize;
        const QRect iconRect(iconX, iconY, iconSize, iconSize);

        // Only draw icon if enabled, size > 0, and icon fits within bounds
        if (showIcon && iconX >= cR.first.left()) {
            // Paint the window icon with proper palette and high quality rendering
            painter->save();
            painter->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);

            // Dim icon for inactive windows (same as text dimming)
            if (!c->isActive()) {
                painter->setOpacity(0.5);
            }

            const QPalette activePalette = KIconLoader::global()->customPalette();
            QPalette palette = c->palette();
            palette.setColor(QPalette::WindowText, fontColor());
            KIconLoader::global()->setCustomPalette(palette);
            // Request icon at a larger size for better quality when scaling down
            const int requestSize = iconSize * 2;
            const QIcon icon = c->icon();
            const QPixmap pixmap = icon.pixmap(requestSize, requestSize);
            painter->drawPixmap(iconRect, pixmap);
            if (activePalette == QPalette()) {
                KIconLoader::global()->resetPalette();
            } else {
                KIconLoader::global()->setCustomPalette(activePalette);
            }
            painter->restore();
        }

        // draw caption text

        /* "Document - App Name": the app name after the rightmost separator is
           set apart from the document name */
        int separatorIndex = -1;
        if (m_internalSettings->dimAppName()) {
            // Look for common separators: " - ", " — " (em dash), " – " (en dash), " | ", " : "
            // Find the rightmost separator across all types (app name is typically at the end)
            const QStringList separators = {QStringLiteral(" - "), QStringLiteral(" — "), QStringLiteral(" – "), QStringLiteral(" | "), QStringLiteral(" : ")};
            for (const QString &sep : separators) {
                int idx = caption.lastIndexOf(sep);
                if (idx > separatorIndex) {
                    separatorIndex = idx;
                }
            }
        }
        const QString documentPart = separatorIndex != -1 ? caption.left(separatorIndex) : caption;
        const QString appPart = separatorIndex != -1 ? caption.mid(separatorIndex) : QString();

        // the baseline that centres the text in the caption rect, and where the app name follows the document name
        const QFontMetrics fm = painter->fontMetrics();
        const int textY = cR.first.top() + (cR.first.height() + fm.ascent() - fm.descent()) / 2;
        const int appX = textX + fm.horizontalAdvance(documentPart);

        const QColor textColor = fontColor();
        const qreal appNameOpacity = m_internalSettings->appNameOpacity() / 100.0;
        if (qGray(textColor.rgb()) > 128) {
            /* A light text over a darker titlebar gets the Mac white treatment
               (see drawVibrantText): the title at the recipe's prominent variant,
               the app name at its subdued one as the setting scales it. The
               alpha of the text color carries the dimming of an inactive
               window, and against the active one's it is the strength of the
               layer. */
            const qreal strength = textColor.alphaF() * 255.0 / s_lightTextAlphaActive;
            drawVibrantText(painter, textX, textY, documentPart, textColor, s_macWhiteTitle, strength);
            drawVibrantText(painter, appX, textY, appPart, textColor, s_macWhiteSubdued, strength * appNameOpacity);
        } else {
            // a dark text adds no light: drawn plainly, the app name muted by its alpha
            painter->drawText(textX, textY, documentPart);
            if (!appPart.isEmpty()) {
                QColor muted(textColor);
                muted.setAlphaF(textColor.alphaF() * appNameOpacity);
                painter->setPen(muted);
                painter->drawText(appX, textY, appPart);
            }
        }
    }
}

//________________________________________________________________
int Decoration::buttonHeight() const
{
    return m_internalSettings->buttonSize();
}

//________________________________________________________________
qreal Decoration::captionHeight() const
{
    qreal border = borderTop();
    // set border a minimum value if it is 0,
    // to avoid buttons being overflowed
    if (border < settings()->smallSpacing() * (Metrics::TitleBar_BottomMargin + Metrics::TitleBar_TopMargin)) {
        border = settings()->smallSpacing() * (Metrics::TitleBar_BottomMargin + Metrics::TitleBar_TopMargin);
    }
    return hideTitleBar() ? border : border - settings()->smallSpacing() * (Metrics::TitleBar_BottomMargin + Metrics::TitleBar_TopMargin);
}

//________________________________________________________________
int Decoration::titleBarIconSize() const
{
    // Keep icon sizing independent of button size and titlebar padding. The
    // percentage remains relative to the original default caption height.
    const int sizePercent = m_internalSettings->titleBarIconSize();
    return qRound(TitleBarIconSizing::ReferenceHeight * sizePercent / 100.0);
}

//________________________________________________________________
QPair<QRect, Qt::Alignment> Decoration::captionRect() const
{
    if (hideTitleBar())
        return qMakePair(QRect(), Qt::AlignCenter);
    else {
        auto s = settings();
        auto c = window();
        const int leftOffset = m_leftButtons->buttons().isEmpty() ? Metrics::TitleBar_SideMargin * settings()->smallSpacing()
                + 0.5 * s->smallSpacing() * m_internalSettings->buttonPadding() + 0.5 * s->smallSpacing() * m_internalSettings->hOffset()
                                                                  : m_leftButtons->geometry().x() + m_leftButtons->geometry().width()
                + Metrics::TitleBar_SideMargin * settings()->smallSpacing() + 0.5 * s->smallSpacing() * m_internalSettings->buttonPadding();

        const int rightOffset = m_rightButtons->buttons().isEmpty() ? Metrics::TitleBar_SideMargin * settings()->smallSpacing()
                + 0.5 * s->smallSpacing() * m_internalSettings->buttonPadding() + 0.5 * s->smallSpacing() * m_internalSettings->hOffset()
                                                                    : size().width() - m_rightButtons->geometry().x()
                + Metrics::TitleBar_SideMargin * settings()->smallSpacing() + 0.5 * s->smallSpacing() * m_internalSettings->buttonPadding();

        const int yOffset = settings()->smallSpacing() * Metrics::TitleBar_TopMargin;
        const QRect maxRect(leftOffset, yOffset,
                            qRound(size().width()) - leftOffset - rightOffset,
                            qRound(captionHeight()));

        // Calculate icon width contribution for bounding rect calculations
        const int iconSize = titleBarIconSize();
        const int iconSpacing = m_internalSettings->titleBarIconSpacing();
        const bool showIcon = m_internalSettings->showTitleBarIcon() && iconSize > 0;
        const bool iconIncludedInAlignment = m_internalSettings->iconIncludedInAlignment() && showIcon;
        const int iconTotalWidth = (showIcon && iconIncludedInAlignment) ? (iconSize + iconSpacing) : 0;

        switch (m_internalSettings->titleAlignment()) {
        case InternalSettings::AlignLeft:
            return qMakePair(maxRect, Qt::AlignVCenter | Qt::AlignLeft);

        case InternalSettings::AlignRight:
            return qMakePair(maxRect, Qt::AlignVCenter | Qt::AlignRight);

        case InternalSettings::AlignCenter:
            return qMakePair(maxRect, Qt::AlignCenter);

        default:
        case InternalSettings::AlignCenterFullWidth: {
            // full caption rect - used when content can be centered without overlapping buttons
            const QRect fullRect = QRect(0, yOffset, qRound(size().width()), qRound(captionHeight()));
            QRect boundingRect(settings()->fontMetrics().boundingRect(c->caption()).toRect());

            // text bounding rect - include icon width if icon is shown and included in alignment
            const int totalContentWidth = boundingRect.width() + iconTotalWidth;
            boundingRect.setWidth(totalContentWidth);
            boundingRect.setTop(yOffset);
            boundingRect.setHeight(qRound(captionHeight()));
            boundingRect.moveLeft((size().width() - totalContentWidth) / 2);

            // Check if centered content would overlap with buttons
            const bool overlapsLeft = boundingRect.left() < leftOffset;
            const bool overlapsRight = boundingRect.right() > size().width() - rightOffset;

            if (!overlapsLeft && !overlapsRight) {
                // Perfect - centered content doesn't overlap either side
                return qMakePair(fullRect, Qt::AlignCenter);
            } else {
                /* Centred content would overlap a button group, so the caption
                   is anchored instead. It anchors to the left of maxRect, which
                   already begins past the left buttons and their margin, rather
                   than to whichever side has the room: a title long enough to be
                   elided fills the rect either way, and anchoring it right made
                   a shrinking window slide its title along under the pointer
                   while the icon beside it walked away from the buttons it
                   belongs next to. Reading starts at the left, so that is where
                   an elided title should start too. */
                return qMakePair(maxRect, Qt::AlignVCenter | Qt::AlignLeft);
            }
        }
        }
    }
}

//________________________________________________________________
//________________________________________________________________
void Decoration::createShadow()
{
    const bool shadowSettingsChanged = !m_shadowCacheValid || m_shadowSizeEnum != m_internalSettings->shadowSize()
        || m_shadowStrength != m_internalSettings->shadowStrength() || m_shadowColor != m_internalSettings->shadowColor()
        || m_specificShadowsInactiveWindows != m_internalSettings->specificShadowsInactiveWindows()
        || m_shadowSizeEnumInactiveWindows != m_internalSettings->shadowSizeInactiveWindows()
        || m_shadowStrengthInactiveWindows != m_internalSettings->shadowStrengthInactiveWindows()
        || m_shadowColorInactiveWindows != m_internalSettings->shadowColorInactiveWindows();

    if (shadowSettingsChanged) {
        m_shadowSizeEnum = m_internalSettings->shadowSize();
        m_shadowStrength = m_internalSettings->shadowStrength();
        m_shadowColor = m_internalSettings->shadowColor();
        m_specificShadowsInactiveWindows = m_internalSettings->specificShadowsInactiveWindows();
        m_shadowSizeEnumInactiveWindows = m_internalSettings->shadowSizeInactiveWindows();
        m_shadowStrengthInactiveWindows = m_internalSettings->shadowStrengthInactiveWindows();
        m_shadowColorInactiveWindows = m_internalSettings->shadowColorInactiveWindows();
        rebuildShadowCache();
    }

    updateShadow();
}

//_________________________________________________________________
void Decoration::createSizeGrip()
{
    // do nothing if size grip already exist
    if (m_sizeGrip)
        return;

#if BREEZE_HAVE_X11
    if (!QX11Info::isPlatformX11())
        return;

    // access client
    auto c = window();
    if (!c)
        return;
    //  Commenting out this condition as this property has been dropped since plasma 6.3.
    // if (c->windowId() != 0)
    // {
    m_sizeGrip = new SizeGrip(this);
    connect(c, &KDecoration3::DecoratedWindow::maximizedChanged, this, &Decoration::updateSizeGripVisibility);
    connect(c, &KDecoration3::DecoratedWindow::shadedChanged, this, &Decoration::updateSizeGripVisibility);
    connect(c, &KDecoration3::DecoratedWindow::resizeableChanged, this, &Decoration::updateSizeGripVisibility);
    // }
#endif
}

//_________________________________________________________________
void Decoration::deleteSizeGrip()
{
    if (m_sizeGrip) {
        m_sizeGrip->deleteLater();
        m_sizeGrip = nullptr;
    }
}

} // namespace

#include "breezedecoration.moc"

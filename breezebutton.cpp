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
#include "breezebutton.h"

#include <KDecoration3/DecoratedWindow>
#include <KColorUtils>
#include <KIconLoader>

#include <cmath>

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QRegularExpression>

namespace Breeze
{

    using KDecoration3::ColorRole;
    using KDecoration3::ColorGroup;
    using KDecoration3::DecorationButtonType;

    namespace
    {
        constexpr qreal MutedButtonOpacity = 0.2;
        constexpr qreal MutedDisabledInactiveButtonOpacity = 0.1;
        constexpr qreal MutedHoveredGlyphOpacity = 0.6;
        constexpr qreal ModifiedDotRadiusRatio = 0.4;

        QImage whiteTint(QImage image, qreal opacity, bool highlightDetails, bool preserveLightDetails)
        {
            image = image.convertToFormat(QImage::Format_ARGB32);

            quint64 luminanceWeights[256] = {};
            for (int y = 0; y < image.height(); ++y) {
                const auto *pixels = reinterpret_cast<const QRgb *>(image.constScanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const int alpha = qAlpha(pixels[x]);
                    if (alpha > 0)
                        luminanceWeights[qGray(pixels[x])] += alpha;
                }
            }

            int referenceLuminance = 255;
            quint64 greatestWeight = 0;
            for (int luminance = 0; luminance < 256; ++luminance) {
                if (luminanceWeights[luminance] > greatestWeight) {
                    greatestWeight = luminanceWeights[luminance];
                    referenceLuminance = luminance;
                }
            }

            for (int y = 0; y < image.height(); ++y) {
                auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const QRgb pixel = pixels[x];
                    const int luminance = qGray(pixel);
                    qreal contrast = 0.0;
                    if (luminance < referenceLuminance && referenceLuminance > 0) {
                        contrast = qreal(referenceLuminance - luminance) / referenceLuminance;
                    } else if (luminance > referenceLuminance && referenceLuminance < 255) {
                        contrast = qreal(luminance - referenceLuminance) / (255 - referenceLuminance);
                    }

                    qreal pixelOpacity = opacity;
                    int tint = qRound(255 * (1.0 - contrast));
                    const bool preservedLightDetail = preserveLightDetails
                        && luminance > referenceLuminance;
                    const bool animatedDarkDetail = !preserveLightDetails
                        || (luminance < referenceLuminance
                            && contrast >= 0.35
                            && qAlpha(pixel) >= qRound(255.0 * 0.75));
                    const bool emphasizeDetail = preservedLightDetail
                        || (highlightDetails && animatedDarkDetail);
                    if (preservedLightDetail) {
                        // A glass rim is white laid over the circle, and its
                        // contrast against the circle is exactly how much white
                        // that was. Lay the same amount of white over the muted
                        // circle, so the rim keeps its shape and strength.
                        pixelOpacity += contrast * (1.0 - opacity);
                        tint = 255;
                    } else if (emphasizeDetail) {
                        // Traffic-light glyphs are 60% black, so their normalized
                        // contrast is also about 60%. Map that to a 60%-white
                        // detail while leaving the circle at its base opacity.
                        const qreal detailStrength = qMin<qreal>(1.0, contrast / 0.6);
                        pixelOpacity += detailStrength * (MutedHoveredGlyphOpacity - opacity);
                        tint = 255;
                    }
                    pixels[x] = qRgba(tint, tint, tint, qRound(qAlpha(pixel) * pixelOpacity));
                }
            }
            return image;
        }

        void setupMacButtonPainter(QPainter *painter, const QPointF &topLeft, qreal iconWidth, bool animationsEnabled)
        {
            const qreal scale = (animationsEnabled ? 1.0 : 7.0 / 9.0) * iconWidth / 20.0;

            // Scale around the exact icon center. The former scale-then-(4, 4)
            // transform placed the no-animation center on a fractional offset.
            painter->translate(topLeft + QPointF(iconWidth / 2.0, iconWidth / 2.0));
            painter->scale(scale, scale);
            painter->translate(-9.0, -9.0);
        }

        /* Every style draws the maximize and restore arrows for a button group
           at the right of the titlebar, pointing away from it. Whether this
           window's group is there is decided by the button order KWin is
           configured with rather than by where the button lands, which is also
           the only thing a standalone button has to go on. */
        bool isInLeftButtonGroup(const KDecoration3::DecorationButton *button)
        {
            const auto *decoration = button->decoration();
            return decoration && decoration->settings()->decorationButtonsLeft().contains(button->type());
        }

        void drawModifiedDot(QPainter *painter, const QPointF &center, qreal outerCircleRadius, const QColor &color)
        {
            const qreal innerCircleRadius = outerCircleRadius * ModifiedDotRadiusRatio;

            painter->save();
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawEllipse(center, innerCircleRadius, innerCircleRadius);
            painter->restore();
        }

        /* The macOS glass traffic light, as a stack of layers fitted to a
           screenshot of the real thing: a fill that shifts hue from top to
           bottom, a pool of light in the lower half, a soft glow inside the
           upper edge, and a crisp rim along the top and bottom edges that
           fades out toward the sides. Distances are fractions of the radius,
           so the look holds at any button size and scale. */

        /* A band of light that strengthens toward the circle's edge, drawn
           by fillMacGlassEdgeLight(). It was fitted at a radius of 14 device
           pixels, the size of the screenshot's buttons. */
        struct MacGlassEdge
        {
            qreal offset;       // centre of the light below the circle's, in radii
            qreal width;        // depth of the band at the edge, in radii
            qreal minimumWidth; // and never less deep than this, in device pixels
            qreal falloff;      // exponent of the ramp from the band's inner end to the edge
        };

        /* The inactive rim is two bands: a narrow one that peaks at the top
           (bottom) and a broad, soft one that rides on around the sides to
           about 70 degrees from it, so the rim is bright in the middle and
           tapers off gradually toward its ends. It scales with the button and
           has no minimum depth: held at a few device pixels on a small button
           it turns into a crisp crescent. */
        constexpr MacGlassEdge MacGlassGlowEdge{0.486, 0.438, 0.0, 0.518};
        constexpr MacGlassEdge MacGlassRimEdge{0.568, 0.165, 2.31, 0.73};
        constexpr MacGlassEdge MacGlassMutedRimEdge{0.343, 0.2915, 0.0, 2.237};
        constexpr MacGlassEdge MacGlassMutedRimPeakEdge{2.309, 0.1364, 0.0, 0.475};
        constexpr qreal MacGlassGlowStrength = 0.348;
        constexpr qreal MacGlassRimLight = 0.339;
        constexpr qreal MacGlassMutedRimStrength = 0.375;
        constexpr qreal MacGlassMutedRimPeakStrength = 0.33;
        // A hovered button lights up a little, as on macOS, and a pressed one
        // dims a little: an active one by this much white added over it, or
        // black laid over it, a muted one by raising or lowering the opacity
        // whiteTint() gives it by this fraction.
        constexpr qreal MacGlassHoverLight = 0.16;
        constexpr qreal MacGlassPressShade = 0.08;
        constexpr qreal MacGlassMutedHoverLight = 0.47;
        constexpr qreal MacGlassMutedPressShade = 0.25;
        constexpr qreal MacGlassBloomOffset = 0.692;
        constexpr qreal MacGlassBloomRadius = 0.771;
        constexpr qreal MacGlassBloomCore = 0.452;

        struct MacGlass
        {
            QColor top;    // fill at the top edge
            QColor bottom; // fill at the bottom edge
            QColor bloom;  // light pooled in the lower half
            QColor glow;   // soft light inside the upper edge; alpha is its strength
            QColor rim;    // light on the top and bottom edges; alpha is its strength
            const MacGlassEdge *rimEdge;
            // macOS adds the rim's light to the colour beneath it (plus-lighter),
            // so it brightens every hue alike.
            QPainter::CompositionMode rimMode;
            QColor rimPeak = Qt::transparent; // a second rim band, drawn the same way
            const MacGlassEdge *rimPeakEdge = nullptr;
            qreal light = 0.0; // 1 lights the whole button up, -1 dims it
        };

        QColor withAlpha(QColor color, qreal alpha)
        {
            color.setAlphaF(alpha);
            return color;
        }

        // The three colours macOS has, whichever button wears them here.
        enum class MacGlassHue { Red, Yellow, Green, Other };

        MacGlass macGlass(const QColor &color, MacGlassHue hue, bool muted)
        {
            if (muted) {
                // whiteTint() turns a muted button white at the muted opacity
                // and a white rim laid over it into that much more white, so
                // this is a translucent circle that fades toward the bottom,
                // covered by a white rim. Added light would saturate the
                // button's alpha there and come out brighter than intended.
                // It matches an inactive macOS window's buttons.
                return {withAlpha(color, 0.85), withAlpha(color, 0.575),
                        Qt::transparent, Qt::transparent,
                        withAlpha(Qt::white, MacGlassMutedRimStrength),
                        &MacGlassMutedRimEdge, QPainter::CompositionMode_SourceOver,
                        withAlpha(Qt::white, MacGlassMutedRimPeakStrength),
                        &MacGlassMutedRimPeakEdge};
            }

            const QColor rim = withAlpha(Qt::white, MacGlassRimLight);
            constexpr auto rimMode = QPainter::CompositionMode_Plus;
            switch (hue) {
            case MacGlassHue::Red:
                return {QColor(253, 68, 56), QColor(233, 80, 72), QColor(231, 94, 87),
                        withAlpha(QColor(183, 168, 164), MacGlassGlowStrength),
                        rim, &MacGlassRimEdge, rimMode};
            case MacGlassHue::Yellow:
                return {QColor(255, 159, 5), QColor(246, 197, 0), QColor(243, 196, 29),
                        withAlpha(QColor(162, 198, 26), MacGlassGlowStrength),
                        rim, &MacGlassRimEdge, rimMode};
            case MacGlassHue::Green:
                return {QColor(0, 183, 0), QColor(19, 178, 0), QColor(71, 187, 43),
                        withAlpha(QColor(255, 206, 127), MacGlassGlowStrength),
                        rim, &MacGlassRimEdge, rimMode};
            case MacGlassHue::Other:
                break;
            }

            // Buttons macOS does not have get the same layers, lit by
            // mixing their own colour with white.
            const QColor white(Qt::white);
            return {color, color, KColorUtils::mix(color, white, 0.12),
                    withAlpha(KColorUtils::mix(color, white, 0.5), MacGlassGlowStrength),
                    rim, &MacGlassRimEdge, rimMode};
        }

        /* The gradient is centred edge.offset radii below the circle's centre
           (above it when mirrored) and touches the circle at its top (bottom),
           so the band is deepest there and thins out toward the sides. A band
           with a minimum width keeps at least that many device pixels on a
           small button: scaled down with the radius it would fall within the
           circle's antialiased outline and all but vanish. */
        void fillMacGlassEdgeLight(QPainter *painter, const QRectF &circle, const MacGlassEdge &edge,
                                   bool mirrored, const QColor &color)
        {
            if (color.alpha() == 0)
                return;

            const qreal radius = circle.width() / 2.0;
            qreal width = edge.width * radius;
            const qreal devicePixels = std::abs(painter->deviceTransform().m22());
            if (devicePixels > 0.0)
                width = qMax(width, edge.minimumWidth / devicePixels);
            const qreal lightRadius = radius * (1.0 + edge.offset);
            const qreal start = qMax<qreal>(0.0, 1.0 - width / lightRadius);

            const qreal offset = (mirrored ? -edge.offset : edge.offset) * radius;
            QRadialGradient light(circle.center() + QPointF(0.0, offset), lightRadius);
            constexpr int Stops = 8;
            for (int i = 0; i <= Stops; ++i) {
                const qreal progress = static_cast<qreal>(i) / Stops;
                light.setColorAt(start + (1.0 - start) * progress,
                                 withAlpha(color, color.alphaF() * std::pow(progress, edge.falloff)));
            }
            painter->setBrush(light);
            painter->drawEllipse(circle);
        }

        void drawMacSierraButtonFace(QPainter *painter,
                                     const QPointF &center,
                                     qreal radius,
                                     const QColor &color,
                                     const MacGlass *glass)
        {
            if (color.alpha() == 0)
                return;

            painter->save();
            painter->setPen(Qt::NoPen);

            const QRectF circle(center.x() - radius, center.y() - radius,
                                radius * 2.0, radius * 2.0);
            if (!glass) {
                painter->setBrush(color);
                painter->drawEllipse(circle);
                painter->restore();
                return;
            }

            QLinearGradient fill(circle.topLeft(), circle.bottomLeft());
            fill.setColorAt(0.0, glass->top);
            fill.setColorAt(1.0, glass->bottom);
            painter->setBrush(fill);
            painter->drawEllipse(circle);

            if (glass->bloom.alpha() > 0) {
                QRadialGradient bloom(center + QPointF(0.0, MacGlassBloomOffset * radius),
                                      MacGlassBloomRadius * radius);
                bloom.setColorAt(0.0, glass->bloom);
                bloom.setColorAt(MacGlassBloomCore, glass->bloom);
                bloom.setColorAt(1.0, withAlpha(glass->bloom, 0.0));
                painter->setBrush(bloom);
                painter->drawEllipse(circle);
            }

            fillMacGlassEdgeLight(painter, circle, MacGlassGlowEdge, false, glass->glow);
            if (glass->light != 0.0) {
                const bool lit = glass->light > 0.0;
                painter->setCompositionMode(lit ? QPainter::CompositionMode_Plus
                                                : QPainter::CompositionMode_SourceOver);
                painter->setBrush(withAlpha(lit ? Qt::white : Qt::black,
                                            (lit ? MacGlassHoverLight : MacGlassPressShade)
                                                * std::abs(glass->light)));
                painter->drawEllipse(circle);
            }
            painter->setCompositionMode(glass->rimMode);
            fillMacGlassEdgeLight(painter, circle, *glass->rimEdge, false, glass->rim);
            fillMacGlassEdgeLight(painter, circle, *glass->rimEdge, true, glass->rim);
            if (glass->rimPeakEdge) {
                fillMacGlassEdgeLight(painter, circle, *glass->rimPeakEdge, false, glass->rimPeak);
                fillMacGlassEdgeLight(painter, circle, *glass->rimPeakEdge, true, glass->rimPeak);
            }
            painter->restore();
        }
    }


    //__________________________________________________________________
    Button::Button(DecorationButtonType type, Decoration* decoration, QObject* parent)
        : DecorationButton(type, decoration, parent)
        , m_animation( new QVariantAnimation( this ) )
        , m_lightAnimation( new QVariantAnimation( this ) )
        , m_pressAnimation( new QVariantAnimation( this ) )
    {

        // setup animation
        // It is important start and end value are of the same type, hence 0.0 and not just 0
        m_animation->setStartValue( 0.0 );
        m_animation->setEndValue( 1.0 );
        // Linear to have the same easing as Breeze animations
        m_animation->setEasingCurve( QEasingCurve::Linear );
        connect(m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            setOpacity(value.toReal());
        });
        for (QVariantAnimation *animation : {m_lightAnimation, m_pressAnimation}) {
            animation->setStartValue( 0.0 );
            animation->setEndValue( 1.0 );
            animation->setEasingCurve( QEasingCurve::Linear );
            connect(animation, &QVariantAnimation::valueChanged, this, [decoration]() {
                decoration->update(decoration->titleBarStrip());
            });
        }

        // setup default geometry
        const int height = decoration->buttonHeight();
        setGeometry(QRect(0, 0, height, height));
        setIconSize(QSize( height, height ));

        // connections
        connect(decoration->window(), SIGNAL(iconChanged(QIcon)), this, SLOT(update()));
        if (type == DecorationButtonType::Close) {
            connect(decoration->window(), &KDecoration3::DecoratedWindow::captionChanged, this, [this]() {
                update();
            });
        }
        connect(decoration->settings().get(), &KDecoration3::DecorationSettings::reconfigured, this, &Button::reconfigure);
        connect( this, &KDecoration3::DecorationButton::hoveredChanged, this, &Button::updateAnimationState );
        connect( this, &KDecoration3::DecorationButton::hoveredChanged, this, &Button::setLightHovered );
        connect( this, &KDecoration3::DecorationButton::pressedChanged, this, &Button::setLightPressed );
        const auto updateTitleBar = [decoration]() {
            decoration->update(decoration->titleBarStrip());
        };
        connect(this, &KDecoration3::DecorationButton::hoveredChanged, this, updateTitleBar);
        connect(this, &KDecoration3::DecorationButton::pressedChanged, this, updateTitleBar);
        connect(this, &KDecoration3::DecorationButton::checkedChanged, this, updateTitleBar);
        connect(this, &KDecoration3::DecorationButton::enabledChanged, this, updateTitleBar);

        if (decoration->objectName() == "applet-window-buttons") {
            connect( this, &Button::hoveredChanged, [=](bool hovered){
                    decoration->setButtonHovered(hovered);
                    });
        }
        connect(decoration, &Decoration::buttonHoveredChanged, this, [this, decoration]() {
            if (decoration->internalSettings()->unisonHovering())
                setAnimationHovered(decoration->buttonHovered());
            decoration->update(decoration->titleBarStrip());
        });

        reconfigure();

    }

    //__________________________________________________________________
    Button::Button(QObject *parent, const QVariantList &args)
        : Button(args.at(0).value<DecorationButtonType>(), args.at(1).value<Decoration*>(), parent)
    {
        m_flag = FlagStandalone;
        //! icon size must return to !valid because it was altered from the default constructor,
        //! in Standalone mode the button is not using the decoration metrics but its geometry
        m_iconSize = QSize(-1, -1);
    }

    //__________________________________________________________________
    Button *Button::create(DecorationButtonType type, KDecoration3::Decoration *decoration, QObject *parent)
    {
        if (auto d = qobject_cast<Decoration*>(decoration))
        {
            Button *b = new Button(type, d, parent);
            switch( type )
            {

                case DecorationButtonType::Close:
                b->setEnabled( d->window()->isCloseable() );
                QObject::connect(d->window(), &KDecoration3::DecoratedWindow::closeableChanged, b, &Breeze::Button::setEnabled );
                break;

                case DecorationButtonType::Maximize:
                b->setEnabled( d->window()->isMaximizeable() );
                QObject::connect(d->window(), &KDecoration3::DecoratedWindow::maximizeableChanged, b, &Breeze::Button::setEnabled );
                break;

                case DecorationButtonType::Minimize:
                b->setEnabled( d->window()->isMinimizeable() );
                QObject::connect(d->window(), &KDecoration3::DecoratedWindow::minimizeableChanged, b, &Breeze::Button::setEnabled );
                break;

                case DecorationButtonType::ContextHelp:
                b->setEnabled( d->window()->providesContextHelp() );
                QObject::connect(d->window(), &KDecoration3::DecoratedWindow::providesContextHelpChanged, b, &Breeze::Button::setEnabled );
                break;

                case DecorationButtonType::Shade:
                b->setEnabled( d->window()->isShadeable() );
                QObject::connect(d->window(), &KDecoration3::DecoratedWindow::shadeableChanged, b, &Breeze::Button::setEnabled );
                break;

                case DecorationButtonType::Menu:
                QObject::connect(d->window(), &KDecoration3::DecoratedWindow::iconChanged, b, [b]() { b->update(); });
                break;

                default: break;
            }

            QObject::connect(b, &KDecoration3::DecorationButton::enabledChanged, b, [b]() { b->update(); });

            return b;
        }

        return nullptr;

    }

    //__________________________________________________________________
    void Button::paint(QPainter *painter, const QRectF &repaintRegion)
    {
        Q_UNUSED(repaintRegion)

        if (!decoration()) return;

        painter->save();

        const auto d = qobject_cast<Decoration *>(decoration());
        const bool inactiveWindow = d && !d->window()->isActive();
        const bool muted = inactiveWindow || !isEnabled();
        const bool fadingHoverGlyph = d && d->internalSettings()->animationsEnabled()
            && m_animation->currentValue().toReal() > 0.0;
        const bool persistentCheckedGlyph = d
            && d->internalSettings()->buttonStyle() == InternalSettings::macSierra
            && type() == DecorationButtonType::KeepAbove
            && isChecked();
        const bool highlightMutedGlyph = inactiveWindow && isEnabled()
            && (this->hovered() || fadingHoverGlyph || persistentCheckedGlyph);
        const bool preserveGlassHighlights = muted && d
            && d->internalSettings()->buttonStyle() == InternalSettings::macSierra
            && d->internalSettings()->glassButtonHighlights();

        if (!muted) {
            paintButton(painter);
        } else {
            qreal opacity = inactiveWindow && !isEnabled()
                ? MutedDisabledInactiveButtonOpacity
                : MutedButtonOpacity;
            // whiteTint() measures every shade against the button's own, so
            // light added over a muted glass button would cancel out. It
            // lights up, or dims while pressed, by turning more or less of
            // it white instead.
            if (preserveGlassHighlights && isEnabled()) {
                const qreal light = glassLight();
                opacity *= 1.0 + light * (light < 0.0 ? MacGlassMutedPressShade : MacGlassMutedHoverLight);
            }
            const QRectF buttonRect = geometry();
            const qreal devicePixelRatio = qMax<qreal>(1.0, painter->device()->devicePixelRatioF());
            const QSize imageSize(qMax(1, qCeil(buttonRect.width() * devicePixelRatio)),
                                  qMax(1, qCeil(buttonRect.height() * devicePixelRatio)));

            QImage image(imageSize, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(devicePixelRatio);
            image.fill(Qt::transparent);

            QPainter imagePainter(&image);
            imagePainter.translate(-buttonRect.topLeft());
            paintButton(&imagePainter);
            imagePainter.end();

            painter->drawImage(buttonRect.topLeft(),
                               whiteTint(image, opacity, highlightMutedGlyph, preserveGlassHighlights));
        }

        painter->restore();
    }

    //__________________________________________________________________
    void Button::setOpacity(qreal value)
    {
        if (m_opacity == value)
            return;

        m_opacity = value;
        if (auto *d = qobject_cast<Decoration *>(decoration()))
            d->update(d->titleBarStrip());
    }

    //__________________________________________________________________
    void Button::paintButton(QPainter *painter)
    {

        // Keep the glyph independent from any extra hit area added for Fitts' law.
        // The offset always remains inside geometry(), so button-local repaints also
        // cover every pixel drawn by the button.
        painter->translate(m_iconOffset);

        if( !m_iconSize.isValid() || isStandAlone() ) m_iconSize = geometry().size().toSize();

        // With the group on the left the arrows would point at the titlebar
        // instead of away from it, so the glyph is mirrored. Each style maps its
        // drawing into the same square -- it starts at geometry().topLeft() and
        // is m_iconSize wide -- so one flip about that square's vertical centre
        // serves all of them, and nothing else a button draws is horizontally
        // asymmetric: the discs are centred on it and the only gradients run
        // from top to bottom.
        if (type() == DecorationButtonType::Maximize && isInLeftButtonGroup(this)) {
            const qreal axis = geometry().left() + 0.5 * m_iconSize.width();
            painter->translate(axis, 0);
            painter->scale(-1, 1);
            painter->translate(-axis, 0);
        }

        // menu button
        if (type() == DecorationButtonType::Menu)
        {

            const QRectF iconRect( geometry().topLeft(), 0.8*m_iconSize );
            const qreal width( m_iconSize.width() );
            painter->translate( 0.1*width, 0.1*width );
            if (auto deco =  qobject_cast<Decoration*>(decoration())) {
              const QPalette activePalette = KIconLoader::global()->customPalette();
              QPalette palette = decoration()->window()->palette();
              palette.setColor(QPalette::WindowText, deco->fontColor());
              KIconLoader::global()->setCustomPalette(palette);
              decoration()->window()->icon().paint(painter, iconRect.toRect());
              if (activePalette == QPalette()) {
                KIconLoader::global()->resetPalette();
              }    else {
                KIconLoader::global()->setCustomPalette(palette);
              }
            } else {
              decoration()->window()->icon().paint(painter, iconRect.toRect());
            }

        } else {

            auto d = qobject_cast<Decoration*>( decoration() );

            if ( d && d->internalSettings()->buttonStyle() == 0 )
                drawIconPlasma( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 1 )
                drawIconGnome( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 2 )
                drawIconMacSierra( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 3 )
                drawIconMacDarkAurorae( painter );
            else if ( d && ( d->internalSettings()->buttonStyle() == 4 || d->internalSettings()->buttonStyle() == 5 || d->internalSettings()->buttonStyle() == 6 ) )
                drawIconSBEsierra( painter );
            else if ( d && ( d->internalSettings()->buttonStyle() == 7 || d->internalSettings()->buttonStyle() == 8 || d->internalSettings()->buttonStyle() == 9 ) )
                drawIconSBEdarkAurorae( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 10 )
                drawIconSierraColorSymbols( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 11 )
                drawIconDarkAuroraeColorSymbols( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 12 )
                drawIconSierraMonochromeSymbols( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 13 )
                drawIconDarkAuroraeMonochromeSymbols( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 14 )
                drawIconMacMono( painter );
            else if ( d && d->internalSettings()->buttonStyle() == 15 )
                drawIconZephyr( painter );


        }
    }

    //__________________________________________________________________
    void Button::drawIconPlasma(QPainter *painter) const {
        painter->setRenderHints(QPainter::Antialiasing);

        /*
        scale painter so that its window matches QRect(-1, -1, 20, 20)
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect(0, 0, 18, 18)
        */
        painter->translate(geometry().topLeft());

        const double STROKE_WIDTH = 1.5;

        const qreal width(m_iconSize.width());
        painter->scale(width/20, width/20);
        painter->translate(1, 1);

        // Get the base foreground color with initial opacity
        QColor foregroundColor(255, 255, 255, 125);

        // Apply animation when enabled
        auto d = qobject_cast<Decoration*>(decoration());
        bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

        // Calculate opacity based on animation state
        qreal opacity = 0.5;  // Base opacity (125/255)

        if (animationsEnabled) {
            if (isPressed()) {
                // When pressed, reduce opacity
                opacity = 0.5 - 0.2 * m_animation->currentValue().toReal();
            } else {
                // Animate between normal (0.5) and hover (1.0) states in both directions
                // When hovered, m_animation runs forward from 0.0 to 1.0
                // When unhovered, m_animation runs backward from 1.0 to 0.0
                opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
            }
        } else {
            // Without animations, use instant opacity changes
            if (this->hovered()) {
                opacity = 1.0;  // Full opacity (255/255)
            } else if (isPressed()) {
                opacity = 0.3;  // Reduced opacity when pressed
            }
        }

        // Apply calculated opacity
        foregroundColor.setAlphaF(opacity);

        // setup painter
        QPen pen(foregroundColor);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::MiterJoin);
        pen.setWidthF(STROKE_WIDTH * qMax((qreal)1.0, 20/width));

        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);

        switch (type()) {
            case DecorationButtonType::Close:
            {
                painter->drawLine(QPointF(5, 5), QPointF(13, 13));
                painter->drawLine(13, 5, 5, 13);
                break;
            }

            case DecorationButtonType::Maximize:
            {
                if (isChecked()) {
                    pen.setJoinStyle(Qt::RoundJoin);
                    painter->setPen(pen);

                    painter->drawPolygon(QVector<QPointF>{
                        QPointF(4, 9),
                        QPointF(9, 4),
                        QPointF(14, 9),
                        QPointF(9, 14)});
                } else {
                    painter->drawPolyline(QVector<QPointF>{
                        QPointF(4, 11),
                        QPointF(9, 6),
                        QPointF(14, 11)});
                }
                break;
            }

            case DecorationButtonType::Minimize:
            {
                painter->drawPolyline(QVector<QPointF>{
                    QPointF(4, 6.5),
                    QPointF(9, 11.5),
                    QPointF(14, 6.5)});
                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                painter->setPen(Qt::NoPen);
                painter->setBrush(foregroundColor);

                if (isChecked()) {
                    // outer ring
                    painter->drawEllipse(QRectF(3, 3, 12, 12));

                    // center dot
                    QColor backgroundColor(this->backgroundColor());
                    auto d = qobject_cast<Decoration*>(decoration());
                    if (!backgroundColor.isValid() && d) backgroundColor = d->titleBarColor();

                    if (backgroundColor.isValid()) {
                        painter->setBrush(backgroundColor);
                        painter->drawEllipse(QRectF(8, 8, 2, 2));
                    }
                } else {
                    painter->drawPolygon(QVector<QPointF>{
                        QPointF(6.5, 8.5),
                        QPointF(12, 3),
                        QPointF(15, 6),
                        QPointF(9.5, 11.5)});

                    painter->setPen(pen);
                    painter->drawLine(QPointF(5.5, 7.5), QPointF(10.5, 12.5));
                    painter->drawLine(QPointF(12, 6), QPointF(4.5, 13.5));
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                if (isChecked()) {
                    painter->drawLine(QPointF(4, 5.5), QPointF(14, 5.5));
                    painter->drawPolyline(QVector<QPointF>{
                        QPointF(4, 8),
                        QPointF(9, 13),
                        QPointF(14, 8)});
                } else {
                    painter->drawLine(QPointF(4, 5.5), QPointF(14, 5.5));
                    painter->drawPolyline(QVector<QPointF>{
                        QPointF(4, 13),
                        QPointF(9, 8),
                        QPointF(14, 13)});
                }
                break;
            }

            case DecorationButtonType::KeepBelow:
            {
                painter->drawPolyline(QVector<QPointF>{
                    QPointF(4, 5),
                    QPointF(9, 10),
                    QPointF(14, 5)});

                painter->drawPolyline(QVector<QPointF>{
                    QPointF(4, 9),
                    QPointF(9, 14),
                    QPointF(14, 9)});
                break;
            }

            case DecorationButtonType::KeepAbove:
            {
                // Set color to white if checked or hovered
                if (this->hovered() && !isChecked()) {
                    // Just brighter outline for hover state
                    painter->setBrush(Qt::NoBrush);
                } else if (isChecked()) {
                    // Fill the circle when checked
                    painter->setBrush(foregroundColor);
                } else {
                    // Normal state - just outline
                    painter->setBrush(Qt::NoBrush);
                }

                // Draw the circle outline and/or filled circle
                painter->drawEllipse(QRectF(4, 5, 8, 8));
                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                painter->drawRect(QRectF(3.5, 4.5, 11, 1));
                painter->drawRect(QRectF(3.5, 8.5, 11, 1));
                painter->drawRect(QRectF(3.5, 12.5, 11, 1));
                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QPainterPath path;
                path.moveTo(5, 6);
                path.arcTo(QRectF(5, 3.5, 8, 5), 180, -180);
                path.cubicTo(QPointF(12.5, 9.5), QPointF(9, 7.5), QPointF(9, 11.5));
                painter->drawPath(path);

                painter->drawRect(QRectF(9, 15, 0.5, 0.5));
                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    void Button::drawIconGnome( QPainter *painter ) const
    {

        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        painter->translate( geometry().topLeft() );

        const qreal width( m_iconSize.width() );
        painter->scale( width/20, width/20 );
        painter->translate( 1, 1 );

        auto d = qobject_cast<Decoration*>( decoration() );

        // render background
        QColor backgroundColor;
        if ( isChecked() || this->hovered() || isHovered() )
            backgroundColor = d->titleBarColor();
        else
            backgroundColor = QColor();

        if( backgroundColor.isValid() )
        {
          if ( qGray(backgroundColor.rgb()) > 69 ) {
            painter->setPen(backgroundColor.darker(150));

            QLinearGradient gradient( 0, 0, 0, width );
            int b = 10;
            if ( isChecked() && isHovered() ) {
              backgroundColor = backgroundColor.darker(115);
              gradient.setColorAt(0.0, backgroundColor.lighter( 100 + 2*b ));
              gradient.setColorAt(1.0, backgroundColor);
            }
            else if ( isChecked() ) {
              backgroundColor = backgroundColor.darker(115);
              gradient.setColorAt(0.0, backgroundColor.lighter( 100 + b ));
              gradient.setColorAt(1.0, backgroundColor);
            }
            else if ( this->hovered() ) {
              backgroundColor = backgroundColor.darker(115);
              gradient.setColorAt(0.0, backgroundColor.lighter( 100 + 3*b ));
              gradient.setColorAt(1.0, backgroundColor);
            }
            painter->setBrush(gradient);
            painter->drawRoundedRect( QRectF( -1, -1, 19, 19 ), 1, 1);
          }
          else{
            painter->setPen(backgroundColor.lighter(180));

            QLinearGradient gradient( 0, 0, 0, width );
            int b = 40;
            if ( isChecked() && isHovered() ) {
              backgroundColor = backgroundColor.lighter(130);
              gradient.setColorAt(0.0, backgroundColor.lighter( 100 + b ));
              gradient.setColorAt(1.0, backgroundColor.darker ( 120));
            }
            else if ( isChecked() ) {
              backgroundColor = backgroundColor.lighter(110);
              gradient.setColorAt(0.0, backgroundColor.lighter( 100 + b ));
              gradient.setColorAt(1.0, backgroundColor.darker ( 120 ));
            }
            else if ( this->hovered() ) {
              backgroundColor = backgroundColor.lighter(150);
              gradient.setColorAt(0.0, backgroundColor.lighter( 100 + b ));
              gradient.setColorAt(1.0, backgroundColor.darker ( 120 ));
            }
            painter->setBrush(gradient);
            painter->drawRoundedRect( QRectF( -1, -1, 19, 19 ), 1, 1);
          }
        }

        // render mark
        QColor foregroundColor = d->fontColor();
        if( foregroundColor.isValid() )
        {
            // setup painter
            QPen pen( foregroundColor );
            pen.setJoinStyle( Qt::MiterJoin );
            pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

            switch( type() )
            {

                case DecorationButtonType::Close:
                {
                    painter->setPen( pen );
                    painter->setBrush( Qt::NoBrush );

                    painter->drawLine( QPointF( 6.5, 6.5 ), QPointF( 11.5, 11.5 ) );
                    painter->drawLine( QPointF( 11.5, 6.5 ), QPointF( 6.5, 11.5 ) );
                    break;
                }

                case DecorationButtonType::Maximize:
                {
                    painter->setPen( pen );
                    painter->setBrush( Qt::NoBrush );

                    if( isChecked() )
                        painter->drawRect(QRectF(7.5, 7.5, 3, 3));
                    else
                        painter->drawRect(QRectF(6.5, 6.5, 5, 5));
                    break;
                }

                case DecorationButtonType::Minimize:
                {
                    painter->setPen( pen );
                    painter->setBrush( Qt::NoBrush );

                    painter->drawLine( QPointF( 6.5, 11.5 ), QPointF( 11.5, 11.5 ) );
                    break;
                }

                case DecorationButtonType::OnAllDesktops:
                {

                    painter->setPen( Qt::NoPen );
                    painter->setBrush( foregroundColor );

                    QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                    if( isChecked()) {
                        painter->drawEllipse( c, 1.0, 1.0 );
                    }
                    else {
                        painter->drawEllipse( c, 2.0, 2.0 );
                    }
                    break;
                }

                case DecorationButtonType::Shade:
                {

                    painter->setPen( pen );

                    if (isChecked())
                    {

                        painter->drawLine( 6, 12.5, 12, 12.5 );

                        QPainterPath path;
                        path.moveTo(9, 12.5);
                        path.lineTo(5, 6.5);
                        path.lineTo(13, 6.5);
                        painter->fillPath(path, QBrush(foregroundColor));


                    } else {

                        painter->drawLine( 6, 7.5, 12, 7.5 );

                        QPainterPath path;
                        path.moveTo(9, 7.5);
                        path.lineTo(5, 12.5);
                        path.lineTo(13, 12.5);
                        painter->fillPath(path, QBrush(foregroundColor));

                    }

                    break;

                }

                case DecorationButtonType::KeepBelow:
                {

                    painter->setPen( Qt::NoPen );

                    QPainterPath path;
                    path.moveTo(9, 11.5);
                    path.lineTo(5, 6.5);
                    path.lineTo(13, 6.5);
                    painter->fillPath(path, QBrush(foregroundColor));

                    break;

                }

                case DecorationButtonType::KeepAbove:
                {

                    painter->setPen( Qt::NoPen );

                    QPainterPath path;
                    path.moveTo(9, 6.5);
                    path.lineTo(5, 11.5);
                    path.lineTo(13, 11.5);
                    painter->fillPath(path, QBrush(foregroundColor));

                    break;
                }


                case DecorationButtonType::ApplicationMenu:
                {
                    painter->setPen( pen );
                    painter->setBrush( Qt::NoBrush );

                    painter->drawLine( QPointF( 6.5, 6.5 ), QPointF( 11.5, 6.5 ) );
                    painter->drawLine( QPointF( 6.5, 9 ), QPointF( 11.5, 9 ) );
                    painter->drawLine( QPointF( 6.5, 11.5 ), QPointF( 11.5, 11.5 ) );
                    break;
                }

                case DecorationButtonType::ContextHelp:
                {
                    painter->setPen( pen );

                    int startAngle = 260 * 16;
                    int spanAngle = 280 * 16;
                    painter->drawArc( QRectF( 7, 5.5, 4, 4), startAngle, spanAngle );

                    painter->setBrush( foregroundColor );

                    QPointF c = QPointF (static_cast<qreal>(9), static_cast<qreal>(12));
                    painter->drawEllipse( c, 0.5, 0.5 );

                    break;
                }

                default: break;
            }

        }

    }

    //__________________________________________________________________
    void Button::drawIconMacSierra( QPainter *painter ) const
    {

        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        const qreal width( m_iconSize.width() );
        auto d = qobject_cast<Decoration*>( decoration() );
        const bool animationsEnabled = d->internalSettings()->animationsEnabled();
        const bool glassHighlights = d->internalSettings()->glassButtonHighlights();
        setupMacButtonPainter(painter, geometry().topLeft(), width, true);

        bool inactiveWindow( d && !d->window()->isActive() );
        bool isMatchTitleBarColor( d && d->internalSettings()->matchColorForTitleBar() );

        QColor darkSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(81, 102, 107) : QColor(34, 45, 50) );
        QColor lightSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(192, 193, 194) : QColor(250, 251, 252) );

        QColor titleBarColor (d->titleBarColor());

        // symbols color

        QColor symbolColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor)
          symbolColor = this->fontColor();
        else {
          if ( inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
            symbolColor = lightSymbolColor;
          else if ( inactiveWindow && qGray(titleBarColor.rgb()) > 128 )
            symbolColor = darkSymbolColor;
          else
            symbolColor = this->autoColor( false, true, false, darkSymbolColor, lightSymbolColor );
        }

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        symbol_pen.setWidthF( 9./7.*1.7*qMax((qreal)1.0, 20/width ) );

        QColor trafficLightGlyphColor(Qt::black);
        trafficLightGlyphColor.setAlphaF(inactiveWindow ? 0.6 : 0.5);
        QPen trafficLightGlyphPen(symbol_pen);
        trafficLightGlyphPen.setColor(trafficLightGlyphColor);

        const qreal hoverProgress = isEnabled() && animationsEnabled
            ? m_animation->currentValue().toReal()
            : (isEnabled() && this->hovered() ? 1.0 : 0.0);
        const bool showHoverGlyph = hoverProgress > 0.0;

        const auto beginGlyphPainting = [painter](qreal opacity) {
            painter->save();
            painter->translate(9.0, 9.0);
            painter->scale(7.0 / 9.0, 7.0 / 9.0);
            painter->translate(-9.0, -9.0);
            painter->setOpacity(painter->opacity() * opacity);
        };
        const auto endGlyphPainting = [painter]() {
            painter->restore();
        };

        // Circles stay in the native coordinate system. Glyphs use the same
        // compact transform in every state and animate only as a composited layer.
        const qreal outerCircleRadius = 7.0;
        // A muted button goes through whiteTint(), so it gets the translucent
        // glass that survives being turned white.
        const bool mutedGlass = inactiveWindow || !isEnabled();
        // The light follows this button's own hover even when unison
        // hovering brings every glyph up together.
        const qreal light = glassLight();
        const auto drawFace = [painter, glassHighlights, mutedGlass, light](const QPointF &center, qreal radius,
                                                                           const QColor &color, MacGlassHue hue) {
            if (!glassHighlights) {
                drawMacSierraButtonFace(painter, center, radius, color, nullptr);
                return;
            }
            MacGlass glass = macGlass(color, hue, mutedGlass);
            // Button::paint() lights a muted button up through whiteTint().
            if (!mutedGlass)
                glass.light = light;
            drawMacSierraButtonFace(painter, center, radius, color, &glass);
        };

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor button_color;
                if ( !inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(255, 96, 92);
                else if( !inactiveWindow )
                  button_color = QColor(255, 96, 92);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Red);
                painter->setBrush( Qt::NoBrush );
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, trafficLightGlyphColor);
                }
                else if ( showHoverGlyph )
                {
                  beginGlyphPainting(hoverProgress);
                  painter->setPen( trafficLightGlyphPen );
                  // it's a cross
                  painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 12 ) );
                  painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 6 ) );
                  endGlyphPainting();
                }
                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color;
                if ( !inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(255, 189, 68);
                else if( !inactiveWindow )
                  button_color = QColor(255, 189, 68);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Yellow);
                painter->setBrush( Qt::NoBrush );
                if ( showHoverGlyph )
                {
                  beginGlyphPainting(hoverProgress);
                  painter->setPen( Qt::NoPen );

                  // two triangles
                  QPainterPath path1, path2;
                  if( isChecked() )
                  {
                      path1.moveTo(8.5, 9.5);
                      path1.lineTo(2.5, 9.5);
                      path1.lineTo(8.5, 15.5);

                      path2.moveTo(9.5, 8.5);
                      path2.lineTo(15.5, 8.5);
                      path2.lineTo(9.5, 2.5);
                  }
                  else
                  {
                      path1.moveTo(5, 13);
                      path1.lineTo(11, 13);
                      path1.lineTo(5, 7);

                      path2.moveTo(13, 5);
                      path2.lineTo(7, 5);
                      path2.lineTo(13, 11);
                  }

                  painter->fillPath(path1, QBrush(trafficLightGlyphColor));
                  painter->fillPath(path2, QBrush(trafficLightGlyphColor));
                  endGlyphPainting();
                }
                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color;
                if ( !inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(0, 202, 78);
                else if( !inactiveWindow )
                  button_color = QColor(0, 202, 78);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Green);
                painter->setBrush( Qt::NoBrush );
                if ( showHoverGlyph )
                {
                  beginGlyphPainting(hoverProgress);
                  painter->setPen( trafficLightGlyphPen );
                  painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );
                  endGlyphPainting();
                }
                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(125, 209, 200);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Other);
                painter->setBrush( Qt::NoBrush );

                if ( showHoverGlyph || isChecked() )
                {
                  beginGlyphPainting(isChecked() ? 1.0 : hoverProgress);
                  painter->setPen( Qt::NoPen );
                  painter->setBrush(QBrush(trafficLightGlyphColor));
                  painter->drawEllipse( QRectF( 6, 6, 6, 6 ) );
                  endGlyphPainting();
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(204, 176, 213);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Other);
                painter->setBrush( Qt::NoBrush );

                if ( isChecked() )
                {
                    beginGlyphPainting(1.0);
                    painter->setPen( trafficLightGlyphPen );
                    painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 12 ) );
                    painter->setPen( Qt::NoPen );
                    QPainterPath path;
                    path.moveTo(9, 11);
                    path.lineTo(5, 6);
                    path.lineTo(13, 6);
                    painter->fillPath(path, QBrush(trafficLightGlyphColor));
                    endGlyphPainting();

                }
                else if ( showHoverGlyph ) {
                    beginGlyphPainting(hoverProgress);
                    painter->setPen( trafficLightGlyphPen );
                    painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 6 ) );
                    painter->setPen( Qt::NoPen );
                    QPainterPath path;
                    path.moveTo(9, 7);
                    path.lineTo(5, 12);
                    path.lineTo(13, 12);
                    painter->fillPath(path, QBrush(trafficLightGlyphColor));
                    endGlyphPainting();
                }
                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(255, 137, 241);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Other);
                painter->setBrush( Qt::NoBrush );

                if ( showHoverGlyph || isChecked() )
                {
                  beginGlyphPainting(isChecked() ? 1.0 : hoverProgress);
                  painter->setPen( Qt::NoPen );

                  QPainterPath path;
                  path.moveTo(9, 12);
                  path.lineTo(5, 6);
                  path.lineTo(13, 6);
                  painter->fillPath(path, QBrush(trafficLightGlyphColor));
                  endGlyphPainting();
                }
                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color;
                if ( !inactiveWindow ) {
                  if ( !d->internalSettings()->alwaysShowOnTopButton() && !isChecked() && !this->hovered() )
                    button_color = QColor(0, 0, 0, 0);
                  else
                  button_color = QColor(135, 206, 249);
                }
                else if ( qGray(titleBarColor.rgb()) < 128 ) {
                  if ( !d->internalSettings()->alwaysShowOnTopButton() && !isChecked() && !this->hovered() )
                    button_color = QColor(0, 0, 0, 0);
                  else
                  button_color = QColor(100, 100, 100);
                }
                else {
                  if ( !d->internalSettings()->alwaysShowOnTopButton() && !isChecked() && !this->hovered() )
                    button_color = QColor(0, 0, 0, 0);
                else
                  button_color = QColor(200, 200, 200);
                }

                // else
                //   button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Other);
                painter->setBrush( Qt::NoBrush );

                if ( showHoverGlyph || isChecked() )
                {
                  beginGlyphPainting(isChecked() ? 1.0 : hoverProgress);
                  painter->setPen( Qt::NoPen );

                  QPainterPath path;
                  path.moveTo(9, 6);
                  path.lineTo(5, 12);
                  path.lineTo(13, 12);
                  painter->fillPath(path, QBrush(trafficLightGlyphColor));
                  endGlyphPainting();
                }
                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                QColor menuSymbolColor;
                bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
                if (isSystemForegroundColor)
                  menuSymbolColor = this->fontColor();
                else {
                  uint r = qRed(titleBarColor.rgb());
                  uint g = qGreen(titleBarColor.rgb());
                  uint b = qBlue(titleBarColor.rgb());
                  // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
                  // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
                  // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
                  qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
                  if ( colorConditional > 186 || g > 186 )
                    menuSymbolColor = darkSymbolColor;
                  else
                    menuSymbolColor = lightSymbolColor;
                }

                QPen menuSymbol_pen( menuSymbolColor );
                menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                menuSymbol_pen.setWidthF( 9./7.*1.7*qMax((qreal)1.0, 20/width ) );

                beginGlyphPainting(1.0);
                painter->setPen( menuSymbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );
                endGlyphPainting();

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(102, 156, 246);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                const qreal r = outerCircleRadius;
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                drawFace(c, r, button_color, MacGlassHue::Other);
                painter->setBrush( Qt::NoBrush );

                if ( showHoverGlyph || isChecked() )
                {
                  beginGlyphPainting(isChecked() ? 1.0 : hoverProgress);
                  painter->setPen(trafficLightGlyphPen);
                  QPainterPath path;
                  path.moveTo( 6, 6 );
                  path.arcTo( QRectF( 5.5, 4, 7.5, 4.5 ), 180, -180 );
                  path.cubicTo( QPointF(11, 9), QPointF( 9, 6 ), QPointF( 9, 10 ) );
                  painter->drawPath( path );
                  painter->drawPoint( 9, 13 );
                  endGlyphPainting();
                }
                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    // Same as Mac Sierra but in monochrome with primary color asa #5A5A5A
    void Button::drawIconMacMono( QPainter *painter ) const {
        painter->setRenderHints( QPainter::Antialiasing );

        const qreal width( m_iconSize.width() );
        auto d = qobject_cast<Decoration*>( decoration() );
        setupMacButtonPainter(painter, geometry().topLeft(), width, d->internalSettings()->animationsEnabled());

        // New monochrome colors using QColor(R,G,B,A)
        QColor ellipseColor( QColor(255, 255, 255, 55) );
        QColor symbolColor(QColor(255, 255, 255, 180));
        QColor outlineColor( QColor(255, 255, 255, 56) );

        // symbols pen
        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        if ( d->internalSettings()->animationsEnabled() )
          symbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );
        else
          symbol_pen.setWidthF( 9./7.*1.7*qMax((qreal)1.0, 20/width ) );

        QPen button_pen(outlineColor);
        button_pen.setJoinStyle( Qt::MiterJoin );
        if ( d->internalSettings()->animationsEnabled() )
          button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
        else
          button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

        const qreal outerCircleRadius = this->buttonRadius();
        const QPointF circleCenter(static_cast<qreal>(9), static_cast<qreal>(9));

        // Keep the legacy hidden-until-hover behavior unless the user opts
        // into treating KeepAbove like the other traffic-light buttons.
        if (type() != DecorationButtonType::KeepAbove
            || d->internalSettings()->alwaysShowOnTopButton()
            || this->hovered()
            || isChecked())
        {
            painter->setBrush( ellipseColor );
            painter->setPen( button_pen );
            painter->drawEllipse(circleCenter, outerCircleRadius, outerCircleRadius);
        }

        painter->setBrush( Qt::NoBrush );

        const bool showModifiedDot = type() == DecorationButtonType::Close && shouldShowCloseConfirmationDot();
        if (showModifiedDot)
        {
            drawModifiedDot(painter, circleCenter, outerCircleRadius, symbolColor);
        }
        else if ( this->hovered() ||
            (type() == DecorationButtonType::KeepAbove && isChecked()) ||
            (type() == DecorationButtonType::OnAllDesktops && isChecked()) ||
            (type() == DecorationButtonType::KeepBelow && isChecked()) )
        {
            painter->setPen( symbol_pen );

            QPainterPath path1, path2;

            switch( type() )
            {
                case DecorationButtonType::Close:
                    painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 12 ) );
                    painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 6 ) );
                    break;

                case DecorationButtonType::Maximize:
                    painter->setPen( Qt::NoPen );
                    if( isChecked() )
                    {
                        path1.moveTo(8.5, 9.5);
                        path1.lineTo(2.5, 9.5);
                        path1.lineTo(8.5, 15.5);

                        path2.moveTo(9.5, 8.5);
                        path2.lineTo(15.5, 8.5);
                        path2.lineTo(9.5, 2.5);
                    }
                    else
                    {
                        path1.moveTo(5, 13);
                        path1.lineTo(11, 13);
                        path1.lineTo(5, 7);

                        path2.moveTo(13, 5);
                        path2.lineTo(7, 5);
                        path2.lineTo(13, 11);
                    }
                    painter->fillPath(path1, QBrush(symbolColor));
                    painter->fillPath(path2, QBrush(symbolColor));
                    break;

                case DecorationButtonType::Minimize:
                    painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );
                    break;

                case DecorationButtonType::OnAllDesktops:
                    painter->setBrush(QBrush(symbolColor));
                    painter->drawEllipse( QRectF( 6, 6, 6, 6 ) );
                    break;

                case DecorationButtonType::Shade:
                    if ( isChecked() )
                    {
                        painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 12 ) );
                        path1.moveTo(9, 11);
                        path1.lineTo(5, 6);
                        path1.lineTo(13, 6);
                    }
                    else
                    {
                        painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 6 ) );
                        path1.moveTo(9, 7);
                        path1.lineTo(5, 12);
                        path1.lineTo(13, 12);
                    }
                    painter->fillPath(path1, QBrush(symbolColor));
                    break;

                case DecorationButtonType::KeepBelow:
                    path1.moveTo(9, 12);
                    path1.lineTo(5, 6);
                    path1.lineTo(13, 6);
                    painter->fillPath(path1, QBrush(symbolColor));
                    break;

                case DecorationButtonType::KeepAbove:
                    path1.moveTo(9, 6);
                    path1.lineTo(5, 12);
                    path1.lineTo(13, 12);
                    painter->fillPath(path1, QBrush(symbolColor));
                    break;

                case DecorationButtonType::ApplicationMenu:
                {
                    QPen menuSymbol_pen( symbolColor );
                    menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                    menuSymbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

                    painter->setPen( menuSymbol_pen );

                    painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                    painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                    painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );
                    break;
                }

                case DecorationButtonType::ContextHelp:
                {
                    QPainterPath path;
                    path.moveTo( 6, 6 );
                    path.arcTo( QRectF( 5.5, 4, 7.5, 4.5 ), 180, -180 );
                    path.cubicTo( QPointF(11, 9), QPointF( 9, 6 ), QPointF( 9, 10 ) );
                    painter->drawPath( path );
                    painter->drawPoint( 9, 13 );
                    break;
                }

                default: break;
            }
        }
    }

    //__________________________________________________________________
    void Button::drawIconZephyr( QPainter *painter ) const {
      /*
      A simple button style that is used in the Zephyr decoration. - □ ✗

      For copilot:
      - These are simple Windows OS like buttons.
      - The buttons dont have a border.
      - The buttons only have a hover effect. Hover effect is a simple color change.
      - The buttons have a simple icon in the center.
      */


      painter->setRenderHint(QPainter::Antialiasing, true);


      /*
      scale painter so that its window matches QRect( -1, -1, 20, 20 )
      this makes all further rendering and scaling simpler
      all further rendering is preformed inside QRect( 0, 0, 18, 18 )
      */
      painter->translate( geometry().topLeft() );

      const qreal width( m_iconSize.width() + 0.5 ); // Value from the settings
      painter->scale( width/20, width/20 );
      painter->translate( 1, 1 );

      QColor darkSymbolColor = QColor(34, 45, 50);
      QColor lightSymbolColor = QColor(255, 255, 255, 125);
      QColor foregroundColor = QColor(255, 255, 255, 125);

      auto d = qobject_cast<Decoration*>( decoration() );
      // Change the pen color to white if animations are enabled
      QColor symbolColor = d->internalSettings()->animationsEnabled() ? QColor(255, 255, 255) : this->autoColor( false, true, false, darkSymbolColor, lightSymbolColor );

      // symbols pen
      const double STROKE_WIDTH = 1.6; // Stroke width of the icon
      QPen symbol_pen( foregroundColor );
      symbol_pen.setJoinStyle( Qt::MiterJoin );
      symbol_pen.setWidthF( STROKE_WIDTH*qMax((qreal)1.0, 20/width ) );

      switch( type() ) {
        case DecorationButtonType::Close: {
          // Draw the close button
          // painter->setPen( symbol_pen ); // Set the pen color
          // painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 13 ) );
          // painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 5 ) );

          QColor buttonColor = foregroundColor;
          qreal opacity = 1.0;

          auto d = qobject_cast<Decoration*>(decoration());
          bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

          if (isPressed()) {
              opacity = 1 - 0.3 * m_animation->currentValue().toReal();
          } else if (animationsEnabled && isHovered()) {
              opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
          } else if (!isHovered()) {
              opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
          }

          buttonColor.setAlphaF(opacity);

          QPen pen(buttonColor);
          pen.setWidthF(STROKE_WIDTH);  // Slightly thicker line to reduce artifacting
          pen.setCapStyle(Qt::RoundCap);  // Round line ends
          pen.setJoinStyle(Qt::RoundJoin);  // Round line joins
          painter->setPen(pen);

          // Draw the close button
          painter->drawLine( QPointF( 5, 3.5 ), QPointF( 13, 11.5 ) );
          painter->drawLine( QPointF( 5, 11.5 ), QPointF( 13, 3.5 ) );

          break;
        }

        case DecorationButtonType::Maximize: {

          // Draw the maximize button
          // painter->setPen( symbol_pen ); // Set the pen color

          // // Use rect to draw a square
          // painter->drawRect( QRectF(5, 5, 8, 8) );

          QColor buttonColor = foregroundColor;
          qreal opacity = 0.5;

          auto d = qobject_cast<Decoration*>(decoration());
          bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

          if (isPressed()) {
              opacity = 1 - 0.3 * m_animation->currentValue().toReal();
          } else if (animationsEnabled && isHovered()) {
              opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
          } else if (!isHovered()) {
              opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
          }

          buttonColor.setAlphaF(opacity);

          QPen pen(buttonColor);
          pen.setWidthF(STROKE_WIDTH);  // Slightly thicker line to reduce artifacting
          pen.setCapStyle(Qt::RoundCap);  // Round line ends
          pen.setJoinStyle(Qt::RoundJoin);  // Round line joins
          painter->setPen(pen);

          // Draw the maximize button
          // painter->drawRect( QRectF(5, 5, 8, 8) );
          // Checked means the window is maximized
          // if (isChecked()) {
          //     painter->drawPolyline(QPolygonF()
          //                           << QPointF(7, 3.5) << QPointF(13.5, 3.5) << QPointF(13.5, 9.5));


          //     painter->drawRect(QRectF(4.0, 6, 7.0, 7.0)); // x,y,w,h
          // } else {
          //     painter->drawRect(QRectF(5.0, 4, 8.0, 8.0));
          // }

          // Updated with current coordinates
          if (isChecked()) {
              painter->drawPolyline(QPolygonF() << QPointF(7.5, 2.5) << QPointF(14, 2.5) << QPointF(14, 8.5)); // -|
              painter->drawRect(QRectF(3.5, 5.5, 7.5, 7.0)); // x,y,w,h //
          } else {
              painter->drawRect(QRectF(5.0, 3.5, 8.0, 8.0));
          }

          break;
        }

        case DecorationButtonType::Minimize: {
          // Draw the minimize button
          // painter->setPen( symbol_pen ); // Set the pen color
          // painter->drawLine( QPointF( 3, 10 ), QPointF( 12, 10 ) );

          QColor buttonColor = foregroundColor;
          qreal opacity = 1.0;

          auto d = qobject_cast<Decoration*>(decoration());
          bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

          if (isPressed()) {
              opacity = 1 - 0.3 * m_animation->currentValue().toReal();
          } else if (animationsEnabled && isHovered()) {
              opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
          } else if (!isHovered()) {
              opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
          }

          buttonColor.setAlphaF(opacity);

          QPen pen(buttonColor);
          pen.setWidthF(STROKE_WIDTH);  // Slightly thicker line to reduce artifacting
          pen.setCapStyle(Qt::RoundCap);  // Round line ends
          pen.setJoinStyle(Qt::RoundJoin);  // Round line joins
          painter->setPen(pen);

          // Draw the minimize button
          painter->drawLine( QPointF( 3, 8.5 ), QPointF( 12, 8.5 ) );

          break;
        }

        case DecorationButtonType::OnAllDesktops: {
          painter->setRenderHint(QPainter::Antialiasing, true);
          painter->setPen(symbol_pen);

          QColor innerCircleColor = foregroundColor;
          QColor outerCircleColor = foregroundColor;
          qreal innerOpacity = 1.0;
          qreal outerOpacity = 0.0;
          qreal outerCircleSize = 18.0;  // Set to full size by default

          auto d = qobject_cast<Decoration*>(decoration());
          bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

          if (isPressed() || isChecked()) {
              // innerOpacity = isChecked() ? 1.0 : 0.5;
              innerOpacity = isPressed() ? 0.5 : 1.0;
              outerOpacity = isChecked() ? 0.15 : 0.0;
              outerCircleSize = 18.0;
          } else if (animationsEnabled) {
              if (isHovered() && !isChecked()) {
                  innerOpacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
              }
              else if (!isHovered() && !isChecked()) {
                  innerOpacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
              }
              else if (isChecked()) {
                outerOpacity = 0.15;
                outerCircleSize = 18.0;
              }
          } else {
              if (!isHovered() && !isChecked()) {
                  innerOpacity = 0.5;
              }
              else if (isChecked()) {
                outerOpacity = 0.15;
                outerCircleSize = 18.0;
              }
          }

          innerCircleColor.setAlphaF(innerOpacity);
          outerCircleColor.setAlphaF(outerOpacity);

          // Define the center and sizes for both circles
          qreal centerX = 8.0;
          qreal centerY = 8.5;
          qreal smallCircleSize = 6.0;

          // Always draw the outer circle, but with varying opacity
          painter->setPen(Qt::NoPen);
          painter->setBrush(outerCircleColor);
          painter->drawEllipse(QRectF(
              centerX - outerCircleSize / 2,
              centerY - outerCircleSize / 2,
              outerCircleSize,
              outerCircleSize
          ));

          // Draw the inner solid circle
          painter->setPen(Qt::NoPen);
          painter->setBrush(innerCircleColor);
          painter->drawEllipse(QRectF(
              centerX - smallCircleSize / 2,
              centerY - smallCircleSize / 2,
              smallCircleSize,
              smallCircleSize
          ));

          break;
        }


        case DecorationButtonType::KeepBelow: {
          painter->setRenderHint(QPainter::Antialiasing, true);

          QColor buttonColor = foregroundColor;
          qreal opacity = 1.0;

          auto d = qobject_cast<Decoration*>(decoration());
          bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

          if (isPressed()) {
              opacity = 0.7;
          } else if (animationsEnabled) {
              if (isHovered() && !isChecked()) {
                  opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
              } else if (!isHovered() && !isChecked()) {
                  opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
              }
          } else {
              if (!isHovered() && !isChecked()) {
                  opacity = 0.5;
              }
          }

          buttonColor.setAlphaF(opacity);

          QPen pen(buttonColor);
          pen.setWidthF(STROKE_WIDTH);  // Slightly thicker line to reduce artifacting
          pen.setCapStyle(Qt::RoundCap);  // Round line ends
          pen.setJoinStyle(Qt::RoundJoin);  // Round line joins
          painter->setPen(pen);

          // Draw two backslashes
          painter->drawLine(QPointF(5.5, 4), QPointF(10.5, 12));
          painter->drawLine(QPointF(10.5, 4), QPointF(15.5, 12));

          // Draw additional slash if checked
          if (isChecked()) {
              painter->drawLine(QPointF(0.5, 4), QPointF(5.5, 12));
          }

          break;
        }

        case DecorationButtonType::KeepAbove: {
          painter->setRenderHint(QPainter::Antialiasing, true);

          QColor buttonColor = foregroundColor;
          qreal opacity = 1.0;

          auto d = qobject_cast<Decoration*>(decoration());
          bool animationsEnabled = d && d->internalSettings()->animationsEnabled();

          if (isPressed()) {
              opacity = 0.7;
          } else if (animationsEnabled) {
              if (isHovered() && !isChecked()) {
                  opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
              } else if (!isHovered() && !isChecked()) {
                  opacity = 0.5 + 0.5 * m_animation->currentValue().toReal();
              }
          } else {
              if (!isHovered() && !isChecked()) {
                  opacity = 0.5;
              }
          }

          buttonColor.setAlphaF(opacity);

          QPen pen(buttonColor);
          pen.setWidthF(STROKE_WIDTH);  // Slightly thicker line to reduce artifacting
          pen.setCapStyle(Qt::RoundCap);  // Round line ends
          pen.setJoinStyle(Qt::RoundJoin);  // Round line joins
          painter->setPen(pen);

          // Draw two forward slashes
          painter->drawLine(QPointF(8, 11), QPointF(13, 4));
          painter->drawLine(QPointF(13, 11), QPointF(18, 4));

          // Draw additional slash if checked
          if (isChecked()) {
              painter->drawLine(QPointF(3, 11), QPointF(8, 4));
          }

          // // Draw two forward slashes
          // painter->drawLine(QPointF(5.5, 12), QPointF(10.5, 4));
          // painter->drawLine(QPointF(10.5, 12), QPointF(15.5, 4));

          // // Draw additional slash if checked
          // if (isChecked()) {
          //     painter->drawLine(QPointF(0.5, 12), QPointF(5.5, 4));
          // }

          break;
        }
      }
    }


    //__________________________________________________________________
    void Button::drawIconMacDarkAurorae( QPainter *painter ) const
    {

        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        const qreal width( m_iconSize.width() );
        auto d = qobject_cast<Decoration*>( decoration() );
        setupMacButtonPainter(painter, geometry().topLeft(), width, d->internalSettings()->animationsEnabled());

        bool inactiveWindow( d && !d->window()->isActive() );
        bool isMatchTitleBarColor( d && d->internalSettings()->matchColorForTitleBar() );

        QColor darkSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(81, 102, 107) : QColor(34, 45, 50) );
        QColor lightSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(192, 193, 194) : QColor(250, 251, 252) );

        QColor titleBarColor (d->titleBarColor());

        // symbols color

        QColor symbolColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor)
          symbolColor = this->fontColor();
        else {
          if ( inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
              symbolColor = lightSymbolColor;
          else if ( inactiveWindow && qGray(titleBarColor.rgb()) > 128 )
              symbolColor = darkSymbolColor;
          else
              symbolColor = this->autoColor( false, true, false, darkSymbolColor, lightSymbolColor );
        }

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        if ( d->internalSettings()->animationsEnabled() )
          symbol_pen.setWidthF( 1.2*qMax((qreal)1.0, 20/width ) );
        else
          symbol_pen.setWidthF( 9./7.*1.2*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor button_color;
                if ( !inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(238, 102, 90);
                else if( !inactiveWindow )
                  button_color = QColor(255, 94, 88);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                const qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, symbolColor);
                }
                else if ( this->hovered() )
                {
                  painter->setPen( symbol_pen );
                  // it's a cross
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 5 ) );
                }
                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color;
                if ( !inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 196, 86);
                else if( !inactiveWindow )
                  button_color = QColor(40, 200, 64);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                if ( this->hovered() )
                {

                  painter->setPen( symbol_pen );

                  // solid vs. open rectangle
                  if( isChecked() )
                  {
                      painter->drawLine( QPointF( 4.5, 6 ), QPointF( 13.5, 6 ) );
                      painter->drawLine( QPointF( 13.5, 6 ), QPointF( 13.5, 12 ) );
                      painter->drawLine( QPointF( 4.5, 6 ), QPointF( 4.5, 12 ) );
                      painter->drawLine( QPointF( 4.5, 12 ), QPointF( 13.5, 12 ) );
                  }
                  else
                  {
                      painter->drawLine( QPointF( 4.5, 4.5 ), QPointF( 13.5, 4.5 ) );
                      painter->drawLine( QPointF( 13.5, 4.5 ), QPointF( 13.5, 9 ) );
                      painter->drawLine( QPointF( 4.5, 9 ), QPointF( 4.5, 13.5 ) );
                      painter->drawLine( QPointF( 4.5, 13.5 ), QPointF( 13.5, 13.5 ) );
                  }

                }
                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color;
                if ( !inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(223, 192, 76);
                else if( !inactiveWindow )
                  button_color = QColor(255, 188, 48);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() )
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );
                }
                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(125, 209, 200);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() && !isChecked() )
                {
                  painter->setPen( symbol_pen );

                  if ( !isHovered() && d->internalSettings()->animationsEnabled() ) {
                    painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 5 ) );
                    painter->drawLine( QPointF( 13, 5 ), QPointF( 13, 13 ) );
                    painter->drawLine( QPointF( 5, 5 ), QPointF( 5, 13 ) );
                    painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 13 ) );

                    painter->setBrush(QBrush(symbolColor));
                    painter->drawEllipse( c, 0.5, 0.5 );
                  }
                  else {
                    painter->drawLine( QPointF( 7, 5 ), QPointF( 15, 5 ) );
                    painter->drawLine( QPointF( 15, 5 ), QPointF( 15, 13 ) );
                    painter->drawLine( QPointF( 7, 5 ), QPointF( 7, 13 ) );
                    painter->drawLine( QPointF( 7, 13 ), QPointF( 15, 13 ) );

                    painter->drawLine( QPointF( 3, 5 ), QPointF( 3, 13 ) );
                    painter->drawLine( QPointF( 3, 5 ), QPointF( 4.5, 5 ) );
                    painter->drawLine( QPointF( 3, 13 ), QPointF( 4.5, 13 ) );
                  }

                }
                else if ( isChecked() )
                {
                  painter->setPen( symbol_pen );

                  painter->drawLine( QPointF( 5, 5 ), QPointF( 11, 5 ) );
                  painter->drawLine( QPointF( 11, 5 ), QPointF( 11, 11 ) );
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 5, 11 ) );
                  painter->drawLine( QPointF( 5, 11 ), QPointF( 11, 11 ) );

                  painter->drawLine( QPointF( 7, 7 ), QPointF( 13, 7 ) );
                  painter->drawLine( QPointF( 13, 7 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 7, 7 ), QPointF( 7, 13 ) );
                  painter->drawLine( QPointF( 7, 13 ), QPointF( 13, 13 ) );
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(204, 176, 213);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( isChecked() )
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 4, 12 ), QPointF( 14, 12 ) );

                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 8, 6, 2, 2 ) );
                }
                else if ( this->hovered() )
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 4, 6 ), QPointF( 14, 6 ) );

                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 8, 10, 2, 2 ) );
                }
                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(255, 137, 241);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() )
                {
                  painter->setPen( symbol_pen );
                  painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 7 ),
                           QPointF( 9, 12 ),
                           QPointF( 14, 7 ) });
                }
                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(135, 206, 249);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() )
                {
                  painter->setPen( symbol_pen );
                  painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 11 ),
                           QPointF( 9, 6 ),
                           QPointF( 14, 11 )});
                }
                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                QColor menuSymbolColor;
                bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
                if (isSystemForegroundColor)
                  menuSymbolColor = this->fontColor();
                else {
                  uint r = qRed(titleBarColor.rgb());
                  uint g = qGreen(titleBarColor.rgb());
                  uint b = qBlue(titleBarColor.rgb());
                  // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
                  // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
                  // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
                  qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
                  if ( colorConditional > 186 || g > 186 )
                    menuSymbolColor = darkSymbolColor;
                  else
                    menuSymbolColor = lightSymbolColor;
                }

                QPen menuSymbol_pen( menuSymbolColor );
                menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                menuSymbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

                painter->setPen( menuSymbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color;
                if ( !inactiveWindow )
                  button_color = QColor(102, 156, 246);
                else if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 100, 100);
                else
                  button_color = QColor(200, 200, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                painter->setBrush( button_color );
                painter->setPen( button_pen );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() )
                {
                  painter->setPen( symbol_pen );
                  int startAngle = 260 * 16;
                  int spanAngle = 280 * 16;
                  painter->drawArc( QRectF( 6, 4, 6, 6), startAngle, spanAngle );

                  painter->setBrush(QBrush(symbolColor));
                  r = static_cast<qreal>(1);
                  c = QPointF (static_cast<qreal>(9), static_cast<qreal>(13));
                  painter->drawEllipse( c, r, r );
                }
                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    void Button::drawIconSBEsierra( QPainter *painter ) const
    {

        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        const qreal width( m_iconSize.width() );
        auto d = qobject_cast<Decoration*>( decoration() );
        setupMacButtonPainter(painter, geometry().topLeft(), width, d->internalSettings()->animationsEnabled());

        bool inactiveWindow( d && !d->window()->isActive() );
        bool useActiveButtonStyle( d && d->internalSettings()->buttonStyle() == 5 );
        bool useInactiveButtonStyle( d && d->internalSettings()->buttonStyle() == 6 );
        bool isMatchTitleBarColor( d && d->internalSettings()->matchColorForTitleBar() );

        QColor darkSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(81, 102, 107) : QColor(34, 45, 50) );
        QColor lightSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(192, 193, 194) : QColor(250, 251, 252) );

        QColor titleBarColor (d->titleBarColor());

        // symbols color

        QColor symbolColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor)
          symbolColor = this->fontColor();
        else
          symbolColor = this->autoColor( inactiveWindow, useActiveButtonStyle, useInactiveButtonStyle, darkSymbolColor, lightSymbolColor );

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        if ( d->internalSettings()->animationsEnabled() )
          symbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );
        else
          symbol_pen.setWidthF( 9./7.*1.7*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor button_color;
                if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(238, 102, 90);
                else
                  button_color = QColor(255, 94, 88);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && this->hovered() )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }
                const qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, symbolColor);
                }
                else if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  // it's a cross
                  painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 12 ) );
                  painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 6 ) );
                }
                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color;
                if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 196, 86);
                else
                  button_color = QColor(40, 200, 64);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && this->hovered() )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }
                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( Qt::NoPen );

                  // two triangles
                  QPainterPath path1, path2;
                  if( isChecked() )
                  {
                      path1.moveTo(8.5, 9.5);
                      path1.lineTo(2.5, 9.5);
                      path1.lineTo(8.5, 15.5);

                      path2.moveTo(9.5, 8.5);
                      path2.lineTo(15.5, 8.5);
                      path2.lineTo(9.5, 2.5);
                  }
                  else
                  {
                      path1.moveTo(5, 13);
                      path1.lineTo(11, 13);
                      path1.lineTo(5, 7);

                      path2.moveTo(13, 5);
                      path2.lineTo(7, 5);
                      path2.lineTo(13, 11);
                  }

                  painter->fillPath(path1, QBrush(symbolColor));
                  painter->fillPath(path2, QBrush(symbolColor));
                }
                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color;
                if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(223, 192, 76);
                else
                  button_color = QColor(255, 188, 48);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && this->hovered() )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }
                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );
                }
                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color = QColor(125, 209, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() ||  ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( Qt::NoPen );
                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 6, 6, 6, 6 ) );
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color = QColor(204, 176, 213);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if (isChecked())
                {
                    painter->setPen( symbol_pen );
                    painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 12 ) );
                    painter->setPen( Qt::NoPen );
                    QPainterPath path;
                    path.moveTo(9, 11);
                    path.lineTo(5, 6);
                    path.lineTo(13, 6);
                    painter->fillPath(path, QBrush(symbolColor));

                }
                else if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) {
                    painter->setPen( symbol_pen );
                    painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 6 ) );
                    painter->setPen( Qt::NoPen );
                    QPainterPath path;
                    path.moveTo(9, 7);
                    path.lineTo(5, 12);
                    path.lineTo(13, 12);
                    painter->fillPath(path, QBrush(symbolColor));
                }
                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color = QColor(255, 137, 241);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() ||  ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( Qt::NoPen );

                  QPainterPath path;
                  path.moveTo(9, 12);
                  path.lineTo(5, 6);
                  path.lineTo(13, 6);
                  painter->fillPath(path, QBrush(symbolColor));
                }
                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color = QColor(135, 206, 249);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() ||  ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( Qt::NoPen );

                  QPainterPath path;
                  path.moveTo(9, 6);
                  path.lineTo(5, 12);
                  path.lineTo(13, 12);
                  painter->fillPath(path, QBrush(symbolColor));
                }
                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                QColor menuSymbolColor;
                bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
                if (isSystemForegroundColor)
                  menuSymbolColor = this->fontColor();
                else {
                  uint r = qRed(titleBarColor.rgb());
                  uint g = qGreen(titleBarColor.rgb());
                  uint b = qBlue(titleBarColor.rgb());
                  // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
                  // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
                  // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
                  qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
                  if ( colorConditional > 186 || g > 186 )
                    menuSymbolColor = darkSymbolColor;
                  else
                    menuSymbolColor = lightSymbolColor;
                }

                QPen menuSymbol_pen( menuSymbolColor );
                menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                menuSymbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

                painter->setPen( menuSymbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color = QColor(102, 156, 246);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  QPainterPath path;
                  path.moveTo( 6, 6 );
                  path.arcTo( QRectF( 5.5, 4, 7.5, 4.5 ), 180, -180 );
                  path.cubicTo( QPointF(11, 9), QPointF( 9, 6 ), QPointF( 9, 10 ) );
                  painter->drawPath( path );
                  painter->drawPoint( 9, 13 );
                }
                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    void Button::drawIconSBEdarkAurorae( QPainter *painter ) const
    {

        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        const qreal width( m_iconSize.width() );
        auto d = qobject_cast<Decoration*>( decoration() );
        setupMacButtonPainter(painter, geometry().topLeft(), width, d->internalSettings()->animationsEnabled());

        bool inactiveWindow( d && !d->window()->isActive() );
        bool useActiveButtonStyle( d && d->internalSettings()->buttonStyle() == 8 );
        bool useInactiveButtonStyle( d && d->internalSettings()->buttonStyle() == 9 );
        bool isMatchTitleBarColor( d && d->internalSettings()->matchColorForTitleBar() );

        QColor darkSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(81, 102, 107) : QColor(34, 45, 50) );
        QColor lightSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(192, 193, 194) : QColor(250, 251, 252) );

        QColor titleBarColor (d->titleBarColor());

        // symbols color

        QColor symbolColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor)
          symbolColor = this->fontColor();
        else
          symbolColor = this->autoColor( inactiveWindow, useActiveButtonStyle, useInactiveButtonStyle, darkSymbolColor, lightSymbolColor );

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        if ( d->internalSettings()->animationsEnabled() )
          symbol_pen.setWidthF( 1.2*qMax((qreal)1.0, 20/width ) );
        else
          symbol_pen.setWidthF( 9./7.*1.2*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor button_color;
                if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(238, 102, 90);
                else
                  button_color = QColor(255, 94, 88);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && this->hovered() )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }
                const qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, symbolColor);
                }
                else if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  // it's a cross
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 5 ) );
                }
                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color;
                if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(100, 196, 86);
                else
                  button_color = QColor(40, 200, 64);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && this->hovered() )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }
                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {

                  painter->setPen( symbol_pen );

                  // solid vs. open rectangle
                  if( isChecked() )
                  {
                      painter->drawLine( QPointF( 4.5, 6 ), QPointF( 13.5, 6 ) );
                      painter->drawLine( QPointF( 13.5, 6 ), QPointF( 13.5, 12 ) );
                      painter->drawLine( QPointF( 4.5, 6 ), QPointF( 4.5, 12 ) );
                      painter->drawLine( QPointF( 4.5, 12 ), QPointF( 13.5, 12 ) );
                  }
                  else
                  {
                      painter->drawLine( QPointF( 4.5, 4.5 ), QPointF( 13.5, 4.5 ) );
                      painter->drawLine( QPointF( 13.5, 4.5 ), QPointF( 13.5, 9 ) );
                      painter->drawLine( QPointF( 4.5, 9 ), QPointF( 4.5, 13.5 ) );
                      painter->drawLine( QPointF( 4.5, 13.5 ), QPointF( 13.5, 13.5 ) );
                  }

                }
                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color;
                if ( qGray(titleBarColor.rgb()) < 128 )
                  button_color = QColor(223, 192, 76);
                else
                  button_color = QColor(255, 188, 48);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && this->hovered() )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );
                }
                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color = QColor(125, 209, 200);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( !isChecked() && ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) )
                {
                  painter->setPen( symbol_pen );

                  if ( !isHovered() && d->internalSettings()->animationsEnabled() ) {
                    painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 5 ) );
                    painter->drawLine( QPointF( 13, 5 ), QPointF( 13, 13 ) );
                    painter->drawLine( QPointF( 5, 5 ), QPointF( 5, 13 ) );
                    painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 13 ) );

                    painter->setBrush(QBrush(symbolColor));
                    painter->drawEllipse( c, 0.5, 0.5 );
                  }
                  else {
                    painter->drawLine( QPointF( 7, 5 ), QPointF( 15, 5 ) );
                    painter->drawLine( QPointF( 15, 5 ), QPointF( 15, 13 ) );
                    painter->drawLine( QPointF( 7, 5 ), QPointF( 7, 13 ) );
                    painter->drawLine( QPointF( 7, 13 ), QPointF( 15, 13 ) );

                    painter->drawLine( QPointF( 3, 5 ), QPointF( 3, 13 ) );
                    painter->drawLine( QPointF( 3, 5 ), QPointF( 4.5, 5 ) );
                    painter->drawLine( QPointF( 3, 13 ), QPointF( 4.5, 13 ) );
                  }
                }
                else if ( isChecked() && ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) )
                {
                  painter->setPen( symbol_pen );

                  painter->drawLine( QPointF( 5, 5 ), QPointF( 11, 5 ) );
                  painter->drawLine( QPointF( 11, 5 ), QPointF( 11, 11 ) );
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 5, 11 ) );
                  painter->drawLine( QPointF( 5, 11 ), QPointF( 11, 11 ) );

                  painter->drawLine( QPointF( 7, 7 ), QPointF( 13, 7 ) );
                  painter->drawLine( QPointF( 13, 7 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 7, 7 ), QPointF( 7, 13 ) );
                  painter->drawLine( QPointF( 7, 13 ), QPointF( 13, 13 ) );
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color = QColor(204, 176, 213);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if (isChecked())
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 4, 12 ), QPointF( 14, 12 ) );

                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 8, 6, 2, 2 ) );
                }
                else if ( this->hovered() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  painter->drawLine( QPointF( 4, 6 ), QPointF( 14, 6 ) );

                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 8, 10, 2, 2 ) );
                }
                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color = QColor(255, 137, 241);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() ||  ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 7 ),
                           QPointF( 9, 12 ),
                           QPointF( 14, 7 ) });
                }
                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color = QColor(135, 206, 249);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() ||  ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 11 ),
                           QPointF( 9, 6 ),
                           QPointF( 14, 11 )});
                }
                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                QColor menuSymbolColor;
                bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
                if (isSystemForegroundColor)
                  menuSymbolColor = this->fontColor();
                else {
                  uint r = qRed(titleBarColor.rgb());
                  uint g = qGreen(titleBarColor.rgb());
                  uint b = qBlue(titleBarColor.rgb());
                  // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
                  // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
                  // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
                  qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
                  if ( colorConditional > 186 || g > 186 )
                    menuSymbolColor = darkSymbolColor;
                  else
                    menuSymbolColor = lightSymbolColor;
                }

                QPen menuSymbol_pen( menuSymbolColor );
                menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                menuSymbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

                painter->setPen( menuSymbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color = QColor(102, 156, 246);
                QPen button_pen( qGray(titleBarColor.rgb()) < 69 ? button_color.lighter(115) : button_color.darker(115) );
                button_pen.setJoinStyle( Qt::MiterJoin );
                if ( d->internalSettings()->animationsEnabled() )
                  button_pen.setWidthF( PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );
                else
                  button_pen.setWidthF( 9./7.*PenWidth::Symbol*qMax((qreal)1.0, 20/width ) );

                if ( ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle ) && ( this->hovered() || isChecked() ) )
                {
                  // ring
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( button_pen );
                }
                else if ( ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  // nothing
                  painter->setBrush( Qt::NoBrush );
                  painter->setPen( Qt::NoPen );
                }
                else
                {
                  // filled
                  painter->setBrush( button_color );
                  painter->setPen( button_pen );
                }

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                if ( this->hovered() || isChecked() || ( inactiveWindow && !useActiveButtonStyle ) || useInactiveButtonStyle )
                {
                  painter->setPen( symbol_pen );
                  int startAngle = 260 * 16;
                  int spanAngle = 280 * 16;
                  painter->drawArc( QRectF( 6, 4, 6, 6), startAngle, spanAngle );

                  painter->setBrush(QBrush(symbolColor));
                  r = static_cast<qreal>(1);
                  c = QPointF (static_cast<qreal>(9), static_cast<qreal>(13));
                  painter->drawEllipse( c, r, r );
                }
                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    void Button::drawIconSierraColorSymbols( QPainter *painter ) const
    {
        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        painter->translate( geometry().topLeft() );

        const qreal width( m_iconSize.width() );
        painter->scale( width/20, width/20 );
        painter->translate( 1, 1 );

        auto d = qobject_cast<Decoration*>( decoration() );

        bool inactiveWindow( d && !d->window()->isActive() );
        bool isMatchTitleBarColor( d && d->internalSettings()->matchColorForTitleBar() );

        QColor darkSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(81, 102, 107) : QColor(34, 45, 50) );
        QColor lightSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(192, 193, 194) : QColor(250, 251, 252) );

        QColor titleBarColor (d->titleBarColor());

        // symbols color

        QColor symbolColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor)
          symbolColor = this->fontColor();
        else {
          if ( inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
              symbolColor = lightSymbolColor;
          else if ( inactiveWindow && qGray(titleBarColor.rgb()) > 128 )
              symbolColor = darkSymbolColor;
          else
              symbolColor = this->autoColor( false, true, false, darkSymbolColor, lightSymbolColor );
        }

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        symbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor  button_color = QColor(238, 102, 90);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, mycolor);
                }
                else
                {
                  painter->setPen( symbol_pen );
                  // it's a cross
                  painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 12 ) );
                  painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 6 ) );
                }

                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color = QColor(100, 196, 86);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );
                painter->setPen( Qt::NoPen );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);

                // two triangles
                QPainterPath path1, path2;
                if( isChecked() )
                {
                    path1.moveTo(8.5, 9.5);
                    path1.lineTo(2.5, 9.5);
                    path1.lineTo(8.5, 15.5);

                    path2.moveTo(9.5, 8.5);
                    path2.lineTo(15.5, 8.5);
                    path2.lineTo(9.5, 2.5);
                }
                else
                {
                    path1.moveTo(5, 13);
                    path1.lineTo(11, 13);
                    path1.lineTo(5, 7);

                    path2.moveTo(13, 5);
                    path2.lineTo(7, 5);
                    path2.lineTo(13, 11);
                }

                painter->fillPath(path1, QBrush(mycolor));
                painter->fillPath(path2, QBrush(mycolor));

                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color = QColor(223, 192, 76);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                // it's a horizontal line
                painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );

                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color = QColor(125, 209, 200);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                    mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                // painter->setPen( symbol_pen );
                painter->setPen( Qt::NoPen );
                painter->setBrush(QBrush(mycolor));
                painter->drawEllipse( QRectF( 6, 6, 6, 6 ) );

                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color = QColor(204, 176, 213);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                  mycolor = this->mixColors(button_color.darker (100), symbolColor, m_opacity);
                painter->setPen( mycolor );

                // it's a triangle with a dash
                if (isChecked())
                {
                    painter->setPen( symbol_pen );
                    painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 12 ) );
                    painter->setPen( Qt::NoPen );
                    QPainterPath path;
                    path.moveTo(9, 11);
                    path.lineTo(5, 6);
                    path.lineTo(13, 6);
                    painter->fillPath(path, QBrush(mycolor));

                }
                else {
                    painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 6 ) );
                    painter->setPen( Qt::NoPen );
                    QPainterPath path;
                    path.moveTo(9, 7);
                    path.lineTo(5, 12);
                    path.lineTo(13, 12);
                    painter->fillPath(path, QBrush(mycolor));
                }

                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color = QColor(255, 137, 241);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                    mycolor = this->mixColors(button_color.darker (100), symbolColor, m_opacity);
                painter->setPen( Qt::NoPen );

                // it's a downward pointing triangle
                QPainterPath path;
                path.moveTo(9, 12);
                path.lineTo(5, 6);
                path.lineTo(13, 6);
                painter->fillPath(path, QBrush(mycolor));

                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color = QColor(135, 206, 249);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                    mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                painter->setPen( Qt::NoPen );

                // it's a upward pointing triangle
                QPainterPath path;
                path.moveTo(9, 6);
                path.lineTo(5, 12);
                path.lineTo(13, 12);
                painter->fillPath(path, QBrush(mycolor));

                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                QColor menuSymbolColor;
                bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
                if (isSystemForegroundColor)
                  menuSymbolColor = this->fontColor();
                else {
                  uint r = qRed(titleBarColor.rgb());
                  uint g = qGreen(titleBarColor.rgb());
                  uint b = qBlue(titleBarColor.rgb());
                  // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
                  // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
                  // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
                  qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
                  if ( colorConditional > 186 || g > 186 )
                    menuSymbolColor = darkSymbolColor;
                  else
                    menuSymbolColor = lightSymbolColor;
                }

                QPen menuSymbol_pen( menuSymbolColor );
                menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                menuSymbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

                painter->setPen( menuSymbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color = QColor(102, 156, 246);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                // it's a question mark
                QPainterPath path;
                path.moveTo( 6, 6 );
                path.arcTo( QRectF( 5.5, 4, 7.5, 4.5 ), 180, -180 );
                path.cubicTo( QPointF(11, 9), QPointF( 9, 6 ), QPointF( 9, 10 ) );
                painter->drawPath( path );
                painter->drawPoint( 9, 13 );

                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    void Button::drawIconDarkAuroraeColorSymbols( QPainter *painter ) const
    {
        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        painter->translate( geometry().topLeft() );

        const qreal width( m_iconSize.width() );
        painter->scale( width/20, width/20 );
        painter->translate( 1, 1 );

        auto d = qobject_cast<Decoration*>( decoration() );

        bool inactiveWindow( d && !d->window()->isActive() );
        bool isMatchTitleBarColor( d && d->internalSettings()->matchColorForTitleBar() );

        QColor darkSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(81, 102, 107) : QColor(34, 45, 50) );
        QColor lightSymbolColor( ( inactiveWindow && isMatchTitleBarColor ) ? QColor(192, 193, 194) : QColor(250, 251, 252) );

        QColor titleBarColor (d->titleBarColor());

        // symbols color

        QColor symbolColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor)
          symbolColor = this->fontColor();
        else {
          if ( inactiveWindow && qGray(titleBarColor.rgb()) < 128 )
              symbolColor = lightSymbolColor;
          else if ( inactiveWindow && qGray(titleBarColor.rgb()) > 128 )
              symbolColor = darkSymbolColor;
          else
              symbolColor = this->autoColor( false, true, false, darkSymbolColor, lightSymbolColor );
        }

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        symbol_pen.setWidthF( 1.2*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor button_color = QColor(238, 102, 90);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, mycolor);
                }
                else
                {
                  painter->setPen( symbol_pen );
                  // it's a cross
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 5 ) );
                }

                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color = QColor(100, 196, 86);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );

                // solid vs. open rectangle
                if( isChecked() )
                {
                    painter->drawLine( QPointF( 4.5, 6 ), QPointF( 13.5, 6 ) );
                    painter->drawLine( QPointF( 13.5, 6 ), QPointF( 13.5, 12 ) );
                    painter->drawLine( QPointF( 4.5, 6 ), QPointF( 4.5, 12 ) );
                    painter->drawLine( QPointF( 4.5, 12 ), QPointF( 13.5, 12 ) );
                }
                else
                {
                    painter->drawLine( QPointF( 4.5, 4.5 ), QPointF( 13.5, 4.5 ) );
                    painter->drawLine( QPointF( 13.5, 4.5 ), QPointF( 13.5, 9 ) );
                    painter->drawLine( QPointF( 4.5, 9 ), QPointF( 4.5, 13.5 ) );
                    painter->drawLine( QPointF( 4.5, 13.5 ), QPointF( 13.5, 13.5 ) );
                }

                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color = QColor(223, 192, 76);

                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                // it's a horizontal line
                painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );

                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color = QColor(125, 209, 200);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                  mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );

                if (isChecked())
                {
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 11, 5 ) );
                  painter->drawLine( QPointF( 11, 5 ), QPointF( 11, 11 ) );
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 5, 11 ) );
                  painter->drawLine( QPointF( 5, 11 ), QPointF( 11, 11 ) );

                  painter->drawLine( QPointF( 7, 7 ), QPointF( 13, 7 ) );
                  painter->drawLine( QPointF( 13, 7 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 7, 7 ), QPointF( 7, 13 ) );
                  painter->drawLine( QPointF( 7, 13 ), QPointF( 13, 13 ) );
                }
                else {
                  painter->drawLine( QPointF( 7, 5 ), QPointF( 15, 5 ) );
                  painter->drawLine( QPointF( 15, 5 ), QPointF( 15, 13 ) );
                  painter->drawLine( QPointF( 7, 5 ), QPointF( 7, 13 ) );
                  painter->drawLine( QPointF( 7, 13 ), QPointF( 15, 13 ) );

                  painter->drawLine( QPointF( 3, 5 ), QPointF( 3, 13 ) );
                  painter->drawLine( QPointF( 3, 5 ), QPointF( 4.5, 5 ) );
                  painter->drawLine( QPointF( 3, 13 ), QPointF( 4.5, 13 ) );
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color = QColor(204, 176, 213);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                  mycolor = this->mixColors(button_color.darker (100), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                if (isChecked())
                {
                  painter->drawLine( QPointF( 4, 12 ), QPointF( 14, 12 ) );
                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 8, 6, 2, 2 ) );
                }
                else {
                  painter->drawLine( QPointF( 4, 6 ), QPointF( 14, 6 ) );
                  painter->setBrush(QBrush(mycolor));
                  painter->drawEllipse( QRectF( 8, 10, 2, 2 ) );
                }

                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color = QColor(255, 137, 241);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                  mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 7 ),
                           QPointF( 9, 12 ),
                           QPointF( 14, 7 ) });

                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color = QColor(135, 206, 249);
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( !isChecked() )
                  mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 11 ),
                           QPointF( 9, 6 ),
                           QPointF( 14, 11 )});

                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                QColor menuSymbolColor;
                bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
                if (isSystemForegroundColor)
                  menuSymbolColor = this->fontColor();
                else {
                  uint r = qRed(titleBarColor.rgb());
                  uint g = qGreen(titleBarColor.rgb());
                  uint b = qBlue(titleBarColor.rgb());
                  // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
                  // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
                  // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
                  qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
                  if ( colorConditional > 186 || g > 186 )
                    menuSymbolColor = darkSymbolColor;
                  else
                    menuSymbolColor = lightSymbolColor;
                }

                QPen menuSymbol_pen( menuSymbolColor );
                menuSymbol_pen.setJoinStyle( Qt::MiterJoin );
                menuSymbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

                painter->setPen( menuSymbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color = QColor(102, 156, 246);
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color.darker( 100 ), symbolColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                // it's a question mark

                painter->setPen( symbol_pen );
                int startAngle = 260 * 16;
                int spanAngle = 280 * 16;
                painter->drawArc( QRectF( 6, 4, 6, 6), startAngle, spanAngle );

                painter->setBrush(QBrush(symbolColor));
                r = static_cast<qreal>(1);
                c = QPointF (static_cast<qreal>(9), static_cast<qreal>(13));
                painter->drawEllipse( c, r, r );

                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    void Button::drawIconSierraMonochromeSymbols( QPainter *painter ) const
    {
        painter->setRenderHints( QPainter::Antialiasing );

        /*
         *        scale painter so that its window matches QRect( -1, -1, 20, 20 )
         *        this makes all further rendering and scaling simpler
         *        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
         */
        painter->translate( geometry().topLeft() );

        const qreal width( m_iconSize.width() );
        painter->scale( width/20, width/20 );
        painter->translate( 1, 1 );

        QColor darkSymbolColor = QColor(34, 45, 50);
        QColor lightSymbolColor = QColor(250, 251, 252);

        auto d = qobject_cast<Decoration*>( decoration() );
        QColor titleBarColor (d->titleBarColor());

        QColor symbolColor;
        QColor symbolBgdColor;
        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor) {
          symbolColor = this->foregroundColor();
          symbolBgdColor = this->backgroundColor();
        } else {
          uint r = qRed(titleBarColor.rgb());
          uint g = qGreen(titleBarColor.rgb());
          uint b = qBlue(titleBarColor.rgb());

          // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
          // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
          // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
          qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
          if ( colorConditional > 186 || g > 186 ) {
            symbolColor = darkSymbolColor;
            symbolBgdColor = lightSymbolColor;
          }
          else {
            symbolColor = lightSymbolColor;
            symbolBgdColor = darkSymbolColor;
          }
        }

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        symbol_pen.setWidthF( 1.7*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

          case DecorationButtonType::Close:
          {
            QColor button_color = symbolColor;
            button_color.setAlpha( button_color.alpha()*m_opacity );
            painter->setPen( Qt::NoPen );
            painter->setBrush( button_color );

            const qreal r = static_cast<qreal>(7)
            + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
            painter->setBrush( Qt::NoBrush );

            button_color.setAlpha( 255 );
            symbolBgdColor.setAlpha( 255 );
            QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
            symbol_pen.setColor(mycolor);
            if (shouldShowCloseConfirmationDot())
            {
              drawModifiedDot(painter, c, r, mycolor);
            }
            else
            {
              painter->setPen( symbol_pen );
              // it's a cross
              painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 12 ) );
              painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 6 ) );
            }

            break;
          }

          case DecorationButtonType::Maximize:
          {
            QColor button_color = symbolColor;
            button_color.setAlpha( button_color.alpha()*m_opacity );
            painter->setPen( Qt::NoPen );
            painter->setBrush( button_color );

            qreal r = static_cast<qreal>(7)
            + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
            painter->setBrush( Qt::NoBrush );
            painter->setPen( Qt::NoPen );

            button_color.setAlpha( 255 );
            symbolBgdColor.setAlpha( 255 );
            QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);

            // two triangles
            QPainterPath path1, path2;
            if( isChecked() )
            {
              path1.moveTo(8.5, 9.5);
              path1.lineTo(2.5, 9.5);
              path1.lineTo(8.5, 15.5);

              path2.moveTo(9.5, 8.5);
              path2.lineTo(15.5, 8.5);
              path2.lineTo(9.5, 2.5);
            }
            else
            {
              path1.moveTo(5, 13);
              path1.lineTo(11, 13);
              path1.lineTo(5, 7);

              path2.moveTo(13, 5);
              path2.lineTo(7, 5);
              path2.lineTo(13, 11);
            }

            painter->fillPath(path1, QBrush(mycolor));
            painter->fillPath(path2, QBrush(mycolor));

            break;
        }

        case DecorationButtonType::Minimize:
        {
          QColor button_color = symbolColor;
          button_color.setAlpha( button_color.alpha()*m_opacity );
          painter->setPen( Qt::NoPen );
          painter->setBrush( button_color );

          qreal r = static_cast<qreal>(7)
          + static_cast<qreal>(2) * m_animation->currentValue().toReal();
          QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
          painter->drawEllipse( c, r, r );
          painter->setBrush( Qt::NoBrush );

          button_color.setAlpha( 255 );
          symbolBgdColor.setAlpha( 255 );
          QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
          symbol_pen.setColor(mycolor);
          painter->setPen( symbol_pen );
          // it's a horizontal line
          painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );

          break;
        }

        case DecorationButtonType::OnAllDesktops:
        {
          QColor button_color = symbolColor;
          if ( !isChecked() )
            button_color.setAlpha( button_color.alpha()*m_opacity );
          painter->setPen( Qt::NoPen );
          painter->setBrush( button_color );

          if ( !isChecked() ) {
            qreal r = static_cast<qreal>(7)
                      + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
          }
          else {
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                  painter->drawEllipse( c, 9, 9 );
          }
          painter->setBrush( Qt::NoBrush );

          button_color.setAlpha( 255 );
          symbolBgdColor.setAlpha( 255 );
          QColor mycolor = symbolColor;
          if ( isChecked() && !this->hovered() )
            mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
          else
            mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
          symbol_pen.setColor(mycolor);
          painter->setPen( Qt::NoPen );
          painter->setBrush(QBrush(mycolor));
          painter->drawEllipse( QRectF( 6, 6, 6, 6 ) );

          break;
        }

        case DecorationButtonType::Shade:
        {
          QColor button_color = symbolColor;
          if ( !isChecked() )
              button_color.setAlpha( button_color.alpha()*m_opacity );
          painter->setPen( Qt::NoPen );
          painter->setBrush( button_color );

          if ( !isChecked() ) {
            qreal r = static_cast<qreal>(7)
                      + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
          }
          else {
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                  painter->drawEllipse( c, 9, 9 );
          }
          painter->setBrush( Qt::NoBrush );

          button_color.setAlpha( 255 );
          symbolBgdColor.setAlpha( 255 );
          QColor mycolor = symbolColor;
          if ( isChecked() && !this->hovered() )
            mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
          else
            mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
          symbol_pen.setColor(mycolor);
          painter->setPen( symbol_pen );
          // it's a triangle with a dash
          if (isChecked())
          {
            painter->setPen( symbol_pen );
            painter->drawLine( QPointF( 6, 12 ), QPointF( 12, 12 ) );
            painter->setPen( Qt::NoPen );
            QPainterPath path;
            path.moveTo(9, 11);
            path.lineTo(5, 6);
            path.lineTo(13, 6);
            painter->fillPath(path, QBrush(mycolor));
          }
          else {
            painter->setPen( symbol_pen );
            painter->drawLine( QPointF( 6, 6 ), QPointF( 12, 6 ) );
            painter->setPen( Qt::NoPen );
            QPainterPath path;
            path.moveTo(9, 7);
            path.lineTo(5, 12);
            path.lineTo(13, 12);
            painter->fillPath(path, QBrush(mycolor));
          }

          break;

        }

        case DecorationButtonType::KeepBelow:
        {
          QColor button_color = symbolColor;
          if ( !isChecked() )
            button_color.setAlpha( button_color.alpha()*m_opacity );
          painter->setPen( Qt::NoPen );
          painter->setBrush( button_color );

          if ( !isChecked() ) {
            qreal r = static_cast<qreal>(7)
                      + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
          }
          else {
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                  painter->drawEllipse( c, 9, 9 );
          }
          painter->setBrush( Qt::NoBrush );

          button_color.setAlpha( 255 );
          symbolBgdColor.setAlpha( 255 );
          QColor mycolor = symbolColor;
          if ( isChecked() && !this->hovered() )
            mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
          else
            mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
          painter->setPen( Qt::NoPen );

          // it's a downward pointing triangle
          QPainterPath path;
          path.moveTo(9, 12);
          path.lineTo(5, 6);
          path.lineTo(13, 6);
          painter->fillPath(path, QBrush(mycolor));

          break;

        }

        case DecorationButtonType::KeepAbove:
        {
          QColor button_color = symbolColor;
          if ( !isChecked() )
            button_color.setAlpha( button_color.alpha()*m_opacity );
          painter->setPen( Qt::NoPen );
          painter->setBrush( button_color );

          if ( !isChecked() ) {
            qreal r = static_cast<qreal>(7)
                      + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
          }
          else {
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                  painter->drawEllipse( c, 9, 9 );
          }
          painter->setBrush( Qt::NoBrush );

          button_color.setAlpha( 255 );
          symbolBgdColor.setAlpha( 255 );
          QColor mycolor = symbolColor;
          if ( isChecked() && !this->hovered() )
            mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
          else
            mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
          painter->setPen( Qt::NoPen );

          // it's a upward pointing triangle
          QPainterPath path;
          path.moveTo(9, 6);
          path.lineTo(5, 12);
          path.lineTo(13, 12);
          painter->fillPath(path, QBrush(mycolor));

          break;
        }

        case DecorationButtonType::ApplicationMenu:
        {
          painter->setPen( symbol_pen );

          painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
          painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
          painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

          break;
        }

        case DecorationButtonType::ContextHelp:
        {
          QColor button_color = symbolColor;
          button_color.setAlpha( button_color.alpha()*m_opacity );
          painter->setPen( Qt::NoPen );
          painter->setBrush( button_color );

          if ( !isChecked() ) {
            qreal r = static_cast<qreal>(7)
                      + static_cast<qreal>(2) * m_animation->currentValue().toReal();
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
            painter->drawEllipse( c, r, r );
          }
          else {
            QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                  painter->drawEllipse( c, 9, 9 );
          }
          painter->setBrush( Qt::NoBrush );

          button_color.setAlpha( 255 );
          symbolBgdColor.setAlpha( 255 );
          QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
          symbol_pen.setColor(mycolor);
          painter->setPen( symbol_pen );

          // it's a question mark

          QPainterPath path;
          path.moveTo( 6, 6 );
          path.arcTo( QRectF( 5.5, 4, 7.5, 4.5 ), 180, -180 );
          path.cubicTo( QPointF(11, 9), QPointF( 9, 6 ), QPointF( 9, 10 ) );
          painter->drawPath( path );
          painter->drawPoint( 9, 13 );

          break;
        }

        default: break;
      }
    }

    //__________________________________________________________________
    void Button::drawIconDarkAuroraeMonochromeSymbols( QPainter *painter ) const
    {
        painter->setRenderHints( QPainter::Antialiasing );

        /*
        scale painter so that its window matches QRect( -1, -1, 20, 20 )
        this makes all further rendering and scaling simpler
        all further rendering is preformed inside QRect( 0, 0, 18, 18 )
        */
        painter->translate( geometry().topLeft() );

        const qreal width( m_iconSize.width() );
        painter->scale( width/20, width/20 );
        painter->translate( 1, 1 );

        QColor darkSymbolColor = QColor(34, 45, 50);
        QColor lightSymbolColor = QColor(250, 251, 252);

        auto d = qobject_cast<Decoration*>( decoration() );
        QColor titleBarColor (d->titleBarColor());

        QColor symbolColor;
        QColor symbolBgdColor;

        bool isSystemForegroundColor( d && d->internalSettings()->systemForegroundColor() );
        if (isSystemForegroundColor) {
          symbolColor = this->foregroundColor();
          symbolBgdColor = this->backgroundColor();
        } else {
          uint r = qRed(titleBarColor.rgb());
          uint g = qGreen(titleBarColor.rgb());
          uint b = qBlue(titleBarColor.rgb());

          // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
          // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
          // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
          qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
          if ( colorConditional > 186 || g > 186 ) {
            symbolColor = darkSymbolColor;
            symbolBgdColor = lightSymbolColor;
          }
          else {
            symbolColor = lightSymbolColor;
            symbolBgdColor = darkSymbolColor;
          }
        }

        // symbols pen

        QPen symbol_pen( symbolColor );
        symbol_pen.setJoinStyle( Qt::MiterJoin );
        symbol_pen.setWidthF( 1.2*qMax((qreal)1.0, 20/width ) );

        switch( type() )
        {

            case DecorationButtonType::Close:
            {
                QColor button_color = symbolColor;
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                if (shouldShowCloseConfirmationDot())
                {
                  drawModifiedDot(painter, c, r, mycolor);
                }
                else
                {
                  painter->setPen( symbol_pen );
                  // it's a cross
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 5, 13 ), QPointF( 13, 5 ) );
                }

                break;
            }

            case DecorationButtonType::Maximize:
            {
                QColor button_color = symbolColor;
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );

                // solid vs. open rectangle
                if( isChecked() )
                {
                    painter->drawLine( QPointF( 4.5, 6 ), QPointF( 13.5, 6 ) );
                    painter->drawLine( QPointF( 13.5, 6 ), QPointF( 13.5, 12 ) );
                    painter->drawLine( QPointF( 4.5, 6 ), QPointF( 4.5, 12 ) );
                    painter->drawLine( QPointF( 4.5, 12 ), QPointF( 13.5, 12 ) );
                }
                else
                {
                    painter->drawLine( QPointF( 4.5, 4.5 ), QPointF( 13.5, 4.5 ) );
                    painter->drawLine( QPointF( 13.5, 4.5 ), QPointF( 13.5, 9 ) );
                    painter->drawLine( QPointF( 4.5, 9 ), QPointF( 4.5, 13.5 ) );
                    painter->drawLine( QPointF( 4.5, 13.5 ), QPointF( 13.5, 13.5 ) );
                }

                break;
            }

            case DecorationButtonType::Minimize:
            {
                QColor button_color = symbolColor;
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                // it's a horizontal line
                painter->drawLine( QPointF( 5, 9 ), QPointF( 13, 9 ) );

                break;
            }

            case DecorationButtonType::OnAllDesktops:
            {
                QColor button_color = symbolColor;
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( isChecked() && !this->hovered() )
                  mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
                else
                  mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );

                if (isChecked())
                {
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 11, 5 ) );
                  painter->drawLine( QPointF( 11, 5 ), QPointF( 11, 11 ) );
                  painter->drawLine( QPointF( 5, 5 ), QPointF( 5, 11 ) );
                  painter->drawLine( QPointF( 5, 11 ), QPointF( 11, 11 ) );

                  painter->drawLine( QPointF( 7, 7 ), QPointF( 13, 7 ) );
                  painter->drawLine( QPointF( 13, 7 ), QPointF( 13, 13 ) );
                  painter->drawLine( QPointF( 7, 7 ), QPointF( 7, 13 ) );
                  painter->drawLine( QPointF( 7, 13 ), QPointF( 13, 13 ) );
                }
                else {
                  painter->drawLine( QPointF( 7, 5 ), QPointF( 15, 5 ) );
                  painter->drawLine( QPointF( 15, 5 ), QPointF( 15, 13 ) );
                  painter->drawLine( QPointF( 7, 5 ), QPointF( 7, 13 ) );
                  painter->drawLine( QPointF( 7, 13 ), QPointF( 15, 13 ) );

                  painter->drawLine( QPointF( 3, 5 ), QPointF( 3, 13 ) );
                  painter->drawLine( QPointF( 3, 5 ), QPointF( 4.5, 5 ) );
                  painter->drawLine( QPointF( 3, 13 ), QPointF( 4.5, 13 ) );
                }
                break;
            }

            case DecorationButtonType::Shade:
            {
                QColor button_color = symbolColor;
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( isChecked() && !this->hovered() )
                  mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
                else
                  mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                if (isChecked())
                {
                  painter->drawLine( QPointF( 4, 12 ), QPointF( 14, 12 ) );
                  painter->setBrush(QBrush(symbolColor));
                  painter->drawEllipse( QRectF( 8, 6, 2, 2 ) );
                }
                else {
                  painter->drawLine( QPointF( 4, 6 ), QPointF( 14, 6 ) );
                  painter->setBrush(QBrush(mycolor));
                  painter->drawEllipse( QRectF( 8, 10, 2, 2 ) );
                }

                break;

            }

            case DecorationButtonType::KeepBelow:
            {
                QColor button_color = symbolColor;
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( isChecked() && !this->hovered() )
                  mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
                else
                  mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 7 ),
                           QPointF( 9, 12 ),
                           QPointF( 14, 7 ) });

                break;

            }

            case DecorationButtonType::KeepAbove:
            {
                QColor button_color = symbolColor;
                if ( !isChecked() )
                    button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = symbolColor;
                if ( isChecked() && !this->hovered() )
                  mycolor = this->mixColors(symbolBgdColor, button_color, m_opacity);
                else
                  mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );
                painter->drawPolyline( QVector<QPointF>{
                           QPointF( 4, 11 ),
                           QPointF( 9, 6 ),
                           QPointF( 14, 11 )});

                break;
            }

            case DecorationButtonType::ApplicationMenu:
            {
                painter->setPen( symbol_pen );

                painter->drawLine( QPointF( 3.5, 5 ), QPointF( 14.5, 5 ) );
                painter->drawLine( QPointF( 3.5, 9 ), QPointF( 14.5, 9 ) );
                painter->drawLine( QPointF( 3.5, 13 ), QPointF( 14.5, 13 ) );

                break;
            }

            case DecorationButtonType::ContextHelp:
            {
                QColor button_color = symbolColor;
                button_color.setAlpha( button_color.alpha()*m_opacity );
                painter->setPen( Qt::NoPen );
                painter->setBrush( button_color );

                qreal r = this->buttonRadius();
                QPointF c(static_cast<qreal>(9), static_cast<qreal>(9));
                painter->drawEllipse( c, r, r );
                painter->setBrush( Qt::NoBrush );

                button_color.setAlpha( 255 );
                symbolBgdColor.setAlpha( 255 );
                QColor mycolor = this->mixColors(button_color, symbolBgdColor, m_opacity);
                symbol_pen.setColor(mycolor);
                painter->setPen( symbol_pen );

                // it's a question mark

                painter->setPen( symbol_pen );
                int startAngle = 260 * 16;
                int spanAngle = 280 * 16;
                painter->drawArc( QRectF( 6, 4, 6, 6), startAngle, spanAngle );

                painter->setBrush(QBrush(symbolColor));
                r = static_cast<qreal>(1);
                c = QPointF (static_cast<qreal>(9), static_cast<qreal>(13));
                painter->drawEllipse( c, r, r );

                break;
            }

            default: break;
        }
    }

    //__________________________________________________________________
    // https://stackoverflow.com/questions/25514812/how-to-animate-color-of-qbrush
    QColor Button::mixColors(const QColor &cstart, const QColor &cend, qreal progress) const
    {
        int sh = cstart.hsvHue();
        int eh = cend.hsvHue();
        int ss = cstart.hsvSaturation();
        int es = cend.hsvSaturation();
        int sv = cstart.value();
        int ev = cend.value();
        int hr = qAbs( sh - eh );
        int sr = qAbs( ss - es );
        int vr = qAbs( sv - ev );
        int dirh =  sh > eh ? -1 : 1;
        int dirs =  ss > es ? -1 : 1;
        int dirv =  sv > ev ? -1 : 1;

        return QColor::fromHsv( sh + dirh * progress * hr,
                                ss + dirs * progress * sr,
                                sv + dirv * progress * vr );
    }

    //__________________________________________________________________
    QColor Button::fontColor() const
    {
        auto d = qobject_cast<Decoration*>( decoration() );
        QColor titleBarColor ( d->titleBarColor() );

        if( !d ) {

            return QColor();

        } else {

            return d->fontColor();

        }

    }

    //__________________________________________________________________
    QColor Button::foregroundColor() const
    {
        auto d = qobject_cast<Decoration*>( decoration() );
        QColor titleBarColor ( d->titleBarColor() );

        if( !d ) {

            return QColor();

        } else if( isPressed() ) {

            return titleBarColor;

        } else if( ( type() == DecorationButtonType::KeepBelow || type() == DecorationButtonType::KeepAbove || type() == DecorationButtonType::Shade ) && isChecked() ) {

            return titleBarColor;

        } else if( m_animation->state() == QAbstractAnimation::Running ) {

            return KColorUtils::mix( d->fontColor(), titleBarColor, m_opacity );

        } else if( this->hovered() ) {

            return titleBarColor;

        } else {

            return d->fontColor();

        }

    }

        //__________________________________________________________________
    QColor Button::backgroundColor() const
    {
        auto d = qobject_cast<Decoration*>( decoration() );
        if( !d ) {

            return QColor();

        }

        auto c = d->window();
        if( isPressed() ) {

            if( type() == DecorationButtonType::Close ) return c->color( ColorGroup::Warning, ColorRole::Foreground );
            else return KColorUtils::mix( d->titleBarColor(), d->fontColor(), 0.3 );

        } else if( ( type() == DecorationButtonType::KeepBelow || type() == DecorationButtonType::KeepAbove || type() == DecorationButtonType::Shade ) && isChecked() ) {

            return d->fontColor();

        } else if( m_animation->state() == QAbstractAnimation::Running ) {

            if( type() == DecorationButtonType::Close )
            {
                QColor color( c->color( ColorGroup::Warning, ColorRole::Foreground ).lighter() );
                color.setAlpha( color.alpha()*m_opacity );
                return color;

            } else {

                QColor color( d->fontColor() );
                color.setAlpha( color.alpha()*m_opacity );
                return color;

            }

        } else if( this->hovered() ) {

            if( type() == DecorationButtonType::Close ) return c->color( ColorGroup::Warning, ColorRole::Foreground ).lighter();
            else return d->fontColor();

        } else {

            return QColor();

        }

    }

    //__________________________________________________________________
    qreal Button::buttonRadius() const
    {
        auto d = qobject_cast<Decoration*>( decoration() );

        if ( d->internalSettings()->animationsEnabled() && ( !isChecked() || ( isChecked() && type() == DecorationButtonType::Maximize ) ) ) {
          return static_cast<qreal>(7) + static_cast<qreal>(2) * m_animation->currentValue().toReal();
        }
        else
          return static_cast<qreal>(9);
    }


    //__________________________________________________________________
    QColor Button::autoColor( const bool inactiveWindow, const bool useActiveButtonStyle, const bool useInactiveButtonStyle, const QColor darkSymbolColor, const QColor lightSymbolColor ) const
    {
        QColor col;

        if ( useActiveButtonStyle || ( !inactiveWindow && !useInactiveButtonStyle ) )
            col = darkSymbolColor;
        else
        {
            auto d = qobject_cast<Decoration*>( decoration() );
            QColor titleBarColor ( d->titleBarColor() );

            uint r = qRed(titleBarColor.rgb());
            uint g = qGreen(titleBarColor.rgb());
            uint b = qBlue(titleBarColor.rgb());

            // modified from https://stackoverflow.com/questions/3942878/how-to-decide-font-color-in-white-or-black-depending-on-background-color
            // qreal titleBarLuminance = (0.2126 * static_cast<qreal>(r) + 0.7152 * static_cast<qreal>(g) + 0.0722 * static_cast<qreal>(b)) / 255.;
            // if ( titleBarLuminance >  sqrt(1.05 * 0.05) - 0.05 )
            qreal colorConditional = 0.299 * static_cast<qreal>(r) + 0.587 * static_cast<qreal>(g) + 0.114 * static_cast<qreal>(b);
            if ( colorConditional > 186 || g > 186 )
                col = darkSymbolColor;
            else
                col = lightSymbolColor;
        }
        return col;
    }

    //__________________________________________________________________
    bool Button::hovered() const
    {
      auto d = qobject_cast<Decoration*>( decoration() );
      return isEnabled() && ( isHovered() || ( d->buttonHovered() && d->internalSettings()->unisonHovering() ) );
    }

    //__________________________________________________________________
    bool Button::shouldShowCloseConfirmationDot() const
    {
        const auto d = qobject_cast<Decoration *>(decoration());
        const auto decoratedWindow = d ? d->window() : nullptr;
        if (!decoratedWindow)
            return false;

        // KDecoration3 currently has no modified-state API. Prefer an explicit
        // property if a backend adds one before falling back to the caption.
        static constexpr const char *stateProperties[] = {
            "modified",
            "windowModified",
            "closeRequiresConfirmation",
        };
        bool hasExplicitState = false;
        bool explicitState = false;
        for (const char *propertyName : stateProperties) {
            const QVariant propertyValue = decoratedWindow->property(propertyName);
            if (propertyValue.isValid()) {
                hasExplicitState = true;
                explicitState = explicitState || propertyValue.toBool();
            }
        }
        if (hasExplicitState)
            return explicitState;

        // Qt/KDE put '*' at the document boundary for windowModified. Some
        // non-Qt applications use a leading bullet for the same purpose.
        static const QRegularExpression modifiedMarker(QStringLiteral(
            R"((?:^[*●•]\s*)|(?:[*●•]{1,2}\s*(?=(?:[-–—]\s)|$)))"));
        return modifiedMarker.match(decoratedWindow->caption().trimmed()).hasMatch();
    }

    //________________________________________________________________
    void Button::reconfigure()
    {

        // animation
        auto d = qobject_cast<Decoration*>(decoration());
        if( d ) {
            m_animation->setDuration( d->internalSettings()->animationsDuration() );
            m_lightAnimation->setDuration( d->internalSettings()->animationsDuration() );
            m_pressAnimation->setDuration( d->internalSettings()->animationsDuration() );
        }

    }

    //__________________________________________________________________
    void Button::updateAnimationState( bool hovered )
    {

        auto d = qobject_cast<Decoration*>(decoration());
        if (!d || d->internalSettings()->unisonHovering())
            return;

        setAnimationHovered(hovered);

    }

    //__________________________________________________________________
    void Button::setAnimationHovered(bool hovered)
    {

        auto d = qobject_cast<Decoration*>(decoration());
        if( !d || !isEnabled() || !d->internalSettings()->animationsEnabled() || (d->internalSettings()->buttonStyle() == 1) ) return;

        QAbstractAnimation::Direction dir = hovered ? QAbstractAnimation::Forward : QAbstractAnimation::Backward;
        if( m_animation->state() == QAbstractAnimation::Running && m_animation->direction() != dir )
            m_animation->stop();
        m_animation->setDirection( dir );
        if( m_animation->state() != QAbstractAnimation::Running ) m_animation->start();

    }

    //__________________________________________________________________
    void Button::setLightHovered(bool hovered)
    { runLightAnimation(m_lightAnimation, hovered); }

    //__________________________________________________________________
    void Button::setLightPressed(bool pressed)
    { runLightAnimation(m_pressAnimation, pressed); }

    //__________________________________________________________________
    void Button::runLightAnimation(QVariantAnimation *animation, bool forward)
    {

        // Only glass buttons light up, so nothing else needs the frames.
        auto d = qobject_cast<Decoration*>(decoration());
        if( !d || !d->internalSettings()->animationsEnabled()
            || d->internalSettings()->buttonStyle() != InternalSettings::macSierra
            || !d->internalSettings()->glassButtonHighlights() ) return;

        QAbstractAnimation::Direction dir = forward ? QAbstractAnimation::Forward : QAbstractAnimation::Backward;
        if( animation->state() == QAbstractAnimation::Running && animation->direction() != dir )
            animation->stop();
        animation->setDirection( dir );
        if( animation->state() != QAbstractAnimation::Running ) animation->start();

    }

    //__________________________________________________________________
    qreal Button::glassLight() const
    {

        if( !isEnabled() ) return 0.0;
        auto d = qobject_cast<Decoration*>(decoration());
        const bool animated = d && d->internalSettings()->animationsEnabled();
        const qreal hover = animated ? m_lightAnimation->currentValue().toReal() : (isHovered() ? 1.0 : 0.0);
        const qreal press = animated ? m_pressAnimation->currentValue().toReal() : (isPressed() ? 1.0 : 0.0);

        // Pressing fades the hover light out as the shade comes in, so the
        // two cross through unlit instead of jumping from one to the other.
        return hover * (1.0 - press) - press;

    }

} // namespace

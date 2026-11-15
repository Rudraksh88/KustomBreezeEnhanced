#ifndef BREEZE_BUTTONS_H
#define BREEZE_BUTTONS_H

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
#include <KDecoration3/DecorationButton>
#include "breezedecoration.h"

#include <QHash>
#include <QImage>

#include <QVariantAnimation>

class QVariantAnimation;

namespace Breeze
{

    class Button : public KDecoration3::DecorationButton
    {
        Q_OBJECT

        public:

        //* constructor
        explicit Button(QObject *parent, const QVariantList &args);

        //* destructor
        virtual ~Button() = default;

        //* button creation
        static Button *create(KDecoration3::DecorationButtonType type, KDecoration3::Decoration *decoration, QObject *parent);

        //* render
        virtual void paint(QPainter *painter, const QRectF &repaintRegion) override;

        //* flag
        enum Flag
        {
            FlagNone,
            FlagStandalone
        };

        //* flag
        void setFlag( Flag value )
        { m_flag = value; }

        //* standalone buttons
        bool isStandAlone() const { return m_flag == FlagStandalone; }

        //* icon offset inside the button's hit target
        void setIconOffset(const QPointF &value)
        { m_iconOffset = value; }

        //* set icon size
        void setIconSize( const QSize& value )
        { m_iconSize = value; }

        //*@name active state change animation
        //@{
        void setOpacity(qreal value);

        qreal opacity() const
        { return m_opacity; }

        //@}

        private Q_SLOTS:

        //* apply configuration changes
        void reconfigure();

        //* animation state
        void updateAnimationState(bool);

        private:

        //* private constructor
        explicit Button(KDecoration3::DecorationButtonType type, Decoration *decoration, QObject *parent = nullptr);

        //* drive the hover animation from the selected hover source
        void setAnimationHovered(bool hovered);

        //* drive the light of a hovered glass button, which is this button's own
        void setLightHovered(bool hovered);

        //* drive the shade of a pressed glass button
        void setLightPressed(bool pressed);

        //* run one of the light animations toward lit (forward) or back
        void runLightAnimation(QVariantAnimation *animation, bool forward);

        //* a glass button's light, from -1 fully pressed to 1 fully hovered
        qreal glassLight() const;

        //* draw button icon
        void paintButton( QPainter * );
        void drawIconPlasma( QPainter *) const;
        void drawIconGnome( QPainter *) const;
        void drawIconMacSierra( QPainter *) const;
        void drawIconMacDarkAurorae( QPainter *) const;
        void drawIconSBEsierra( QPainter *) const;
        void drawIconSBEdarkAurorae( QPainter *) const;
        void drawIconSierraColorSymbols( QPainter *) const;
        void drawIconDarkAuroraeColorSymbols( QPainter *) const;
        void drawIconSierraMonochromeSymbols( QPainter *) const;
        void drawIconDarkAuroraeMonochromeSymbols( QPainter *) const;
        void drawIconMacMono( QPainter *) const;
        void drawIconZephyr( QPainter *) const;

        //*@name colors
        //@{
        QColor fontColor() const;
        QColor foregroundColor() const;
        QColor backgroundColor() const;
        QColor mixColors(const QColor&, const QColor&, qreal) const;
        QColor autoColor( const bool, const bool, const bool, const QColor, const QColor ) const;
        //@}

        //*@hover buttons
        //@{
        bool hovered() const;
        //@}

        //* whether the window advertises a potentially destructive close
        bool shouldShowCloseConfirmationDot() const;

        //*@button radius
        //@{
        qreal buttonRadius() const;
        //@}

        Flag m_flag = FlagNone;

        //* active state change animation
        QVariantAnimation *m_animation;

        //* hover light of a glass button, which unison hovering leaves alone
        QVariantAnimation *m_lightAnimation;

        //* press shade of a glass button
        QVariantAnimation *m_pressAnimation;

        //* rendering offset inside an extended edge/corner hit target
        QPointF m_iconOffset;

        //* icon size
        QSizeF m_iconSize;

        //* active state change opacity
        qreal m_opacity = 0;

    };

} // namespace

#endif

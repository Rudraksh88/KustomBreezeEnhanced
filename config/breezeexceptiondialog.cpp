//////////////////////////////////////////////////////////////////////////////
// breezeexceptiondialog.cpp
// -------------------
//
// Copyright (c) 2009 Hugo Pereira Da Costa <hugo.pereira@free.fr>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to
// deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
// sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in
// all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
// FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
// IN THE SOFTWARE.
//////////////////////////////////////////////////////////////////////////////

#include "breezeexceptiondialog.h"
#include "breezedetectwidget.h"
#include "config-breeze.h"

#include <KColorButton>

namespace Breeze
{

    /* A boolean override is one combo box: the global setting, then the two
       values, with the option on at index 1. The mask bit says whether the
       exception has a value at all, so an exception saved before the option
       existed keeps the global one. */
    namespace
    {
        enum OverrideIndex { UseGlobal = 0, OverrideOn = 1, OverrideOff = 2 };

        int overrideIndex( bool masked, bool value )
        { return masked ? ( value ? OverrideOn : OverrideOff ) : UseGlobal; }
    }

    //___________________________________________
    ExceptionDialog::ExceptionDialog( QWidget* parent ):
        QDialog( parent )
    {

        m_ui.setupUi( this );

        connect( m_ui.buttonBox->button( QDialogButtonBox::Cancel ), &QAbstractButton::clicked, this, &QWidget::close );

        // store checkboxes from ui into list
        m_checkboxes.insert( BorderSize, m_ui.borderSizeCheckBox );
        m_checkboxes.insert( ButtonSize, m_ui.buttonSizeCheckBox );
        m_checkboxes.insert( ButtonSpacing, m_ui.buttonSpacingCheckBox );
        m_checkboxes.insert( ButtonPadding, m_ui.buttonPaddingCheckBox );
        m_checkboxes.insert( HOffset, m_ui.hOffsetCheckBox );
        m_checkboxes.insert( TitleBarIconSize, m_ui.titleBarIconSizeCheckBox );
        m_checkboxes.insert( TitleBarIconSpacing, m_ui.titleBarIconSpacingCheckBox );
        m_checkboxes.insert( TitleBarColor, m_ui.titleBarColorCheckBox );

        // detect window properties
        connect( m_ui.detectDialogButton, &QAbstractButton::clicked, this, &ExceptionDialog::selectWindowProperties );

        // connections
        connect( m_ui.exceptionType, SIGNAL(currentIndexChanged(int)), SLOT(updateChanged()) );
        connect( m_ui.exceptionEditor, &QLineEdit::textChanged, this, &ExceptionDialog::updateChanged );
        connect( m_ui.borderSizeComboBox, SIGNAL(currentIndexChanged(int)), SLOT(updateChanged()) );
        connect(m_ui.buttonSizeSlider, &QSlider::valueChanged, m_ui.buttonSizeSpinBox, &QSpinBox::setValue);
        connect(m_ui.buttonSizeSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), m_ui.buttonSizeSlider, &QSlider::setValue);
        connect(m_ui.buttonSizeSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), this, &ExceptionDialog::updateChanged);
        connect(m_ui.buttonSpacingSpinBox, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double) { updateChanged(); });
        connect( m_ui.buttonPaddingSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), [this](int){updateChanged();} );
        connect( m_ui.hOffsetSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), [this](int){updateChanged();} );
        connect( m_ui.titleBarIconSizeSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), [this](int){updateChanged();} );
        connect( m_ui.titleBarIconSpacingSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), [this](int){updateChanged();} );

        for( CheckBoxMap::iterator iter = m_checkboxes.begin(); iter != m_checkboxes.end(); ++iter )
        { connect( iter.value(), &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged ); }

        connect( m_ui.hideTitleBar, SIGNAL(currentIndexChanged(int)), SLOT(updateChanged()) );
        connect( m_ui.hideWindowTitle, SIGNAL(currentIndexChanged(int)), SLOT(updateChanged()) );
        connect( m_ui.glassButtonHighlights, SIGNAL(currentIndexChanged(int)), SLOT(updateChanged()) );
        connect( m_ui.matchColorForTitleBar, &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged );
        connect( m_ui.titleBarCustomColor, &KColorButton::changed, this, &ExceptionDialog::updateChanged );
        connect( m_ui.systemForegroundColor, &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged );
        connect( m_ui.drawTitleBarSeparator, &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged );
        connect( m_ui.drawBackgroundGradient, &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged );
        m_ui.gradientOverrideLabelSpinBox->setSpecialValueText(tr("None"));
        connect( m_ui.gradientOverrideLabelSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), [this](int /*i*/){updateChanged();} );
        connect( m_ui.opaqueTitleBar, &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged );
        m_ui.opacityOverrideLabelSpinBox->setSpecialValueText(tr("None"));
        connect( m_ui.opacityOverrideLabelSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), [this](int /*i*/){updateChanged();} );
        connect( m_ui.isDialog, &QAbstractButton::clicked, this, &ExceptionDialog::updateChanged );
    }

    //___________________________________________
    void ExceptionDialog::setException( InternalSettingsPtr exception )
    {

        // store exception internally
        m_exception = exception;

        // type
        m_ui.exceptionType->setCurrentIndex(m_exception->exceptionType() );
        m_ui.exceptionEditor->setText( m_exception->exceptionPattern() );
        m_ui.borderSizeComboBox->setCurrentIndex( m_exception->borderSize() );
        m_ui.buttonSizeSpinBox->setValue( m_exception->buttonSize() );
        m_ui.buttonSpacingSpinBox->setValue( m_exception->buttonSpacing() );
        m_ui.buttonPaddingSpinBox->setValue( m_exception->buttonPadding() );
        m_ui.hOffsetSpinBox->setValue( m_exception->hOffset() );
        m_ui.titleBarIconSizeSpinBox->setValue( m_exception->titleBarIconSize() );
        m_ui.titleBarIconSpacingSpinBox->setValue( m_exception->titleBarIconSpacing() );
        m_ui.hideTitleBar->setCurrentIndex( m_exception->hideTitleBar() );
        m_ui.hideWindowTitle->setCurrentIndex( overrideIndex( m_exception->mask() & HideWindowTitle, m_exception->hideWindowTitle() ) );
        m_ui.glassButtonHighlights->setCurrentIndex( overrideIndex( m_exception->mask() & GlassButtonHighlights, m_exception->glassButtonHighlights() ) );
        m_ui.matchColorForTitleBar->setChecked( m_exception->matchColorForTitleBar() );
        m_ui.titleBarCustomColor->setColor( m_exception->titleBarCustomColor() );
        m_ui.systemForegroundColor->setChecked( m_exception->systemForegroundColor() );
        m_ui.drawTitleBarSeparator->setChecked( m_exception->drawTitleBarSeparator() );
        m_ui.drawBackgroundGradient->setChecked( m_exception->drawBackgroundGradient() );
        m_ui.gradientOverrideLabelSpinBox->setValue( m_exception->gradientOverride() );
        m_ui.opaqueTitleBar->setChecked( m_exception->opaqueTitleBar() );
        m_ui.opacityOverrideLabelSpinBox->setValue( m_exception->opacityOverride() );
        m_ui.isDialog->setChecked( m_exception->isDialog() );

        // mask
        for( CheckBoxMap::iterator iter = m_checkboxes.begin(); iter != m_checkboxes.end(); ++iter )
        { iter.value()->setChecked( m_exception->mask() & iter.key() ); }

        setChanged( false );

    }

    //___________________________________________
    void ExceptionDialog::save()
    {
        m_exception->setExceptionType( m_ui.exceptionType->currentIndex() );
        m_exception->setExceptionPattern( m_ui.exceptionEditor->text() );
        m_exception->setBorderSize( m_ui.borderSizeComboBox->currentIndex() );
        m_exception->setButtonSize( m_ui.buttonSizeSpinBox->value() );
        m_exception->setButtonSpacing( m_ui.buttonSpacingSpinBox->value() );
        m_exception->setButtonPadding( m_ui.buttonPaddingSpinBox->value() );
        m_exception->setHOffset( m_ui.hOffsetSpinBox->value() );
        m_exception->setTitleBarIconSize( m_ui.titleBarIconSizeSpinBox->value() );
        m_exception->setTitleBarIconSpacing( m_ui.titleBarIconSpacingSpinBox->value() );
        m_exception->setHideTitleBar( m_ui.hideTitleBar->currentIndex() );
        m_exception->setMatchColorForTitleBar( m_ui.matchColorForTitleBar->isChecked() );
        m_exception->setTitleBarCustomColor( m_ui.titleBarCustomColor->color() );
        m_exception->setSystemForegroundColor( m_ui.systemForegroundColor->isChecked() );
        m_exception->setDrawTitleBarSeparator( m_ui.drawTitleBarSeparator->isChecked() );
        m_exception->setDrawBackgroundGradient( m_ui.drawBackgroundGradient->isChecked() );
        m_exception->setGradientOverride( m_ui.gradientOverrideLabelSpinBox->value() );
        m_exception->setOpaqueTitleBar( m_ui.opaqueTitleBar->isChecked() );
        m_exception->setOpacityOverride( m_ui.opacityOverrideLabelSpinBox->value() );
        m_exception->setIsDialog( m_ui.isDialog->isChecked() );

        // mask
        unsigned int mask = None;
        for( CheckBoxMap::iterator iter = m_checkboxes.begin(); iter != m_checkboxes.end(); ++iter )
        { if( iter.value()->isChecked() ) mask |= iter.key(); }

        if( m_ui.hideWindowTitle->currentIndex() != UseGlobal ) mask |= HideWindowTitle;
        m_exception->setHideWindowTitle( m_ui.hideWindowTitle->currentIndex() == OverrideOn );
        if( m_ui.glassButtonHighlights->currentIndex() != UseGlobal ) mask |= GlassButtonHighlights;
        m_exception->setGlassButtonHighlights( m_ui.glassButtonHighlights->currentIndex() == OverrideOn );

        m_exception->setMask( mask );

        setChanged( false );

    }

    //___________________________________________
    void ExceptionDialog::updateChanged()
    {
        bool modified( false );
        if( m_exception->exceptionType() != m_ui.exceptionType->currentIndex() ) modified = true;
        else if( m_exception->exceptionPattern() != m_ui.exceptionEditor->text() ) modified = true;
        else if( m_exception->borderSize() != m_ui.borderSizeComboBox->currentIndex() ) modified = true;
        else if( m_exception->buttonSize() != m_ui.buttonSizeSpinBox->value() ) modified = true;
        else if( m_exception->buttonSpacing() != m_ui.buttonSpacingSpinBox->value() ) modified = true;
        else if( m_exception->buttonPadding() != m_ui.buttonPaddingSpinBox->value() ) modified = true;
        else if( m_exception->hOffset() != m_ui.hOffsetSpinBox->value() ) modified = true;
        else if( m_exception->titleBarIconSize() != m_ui.titleBarIconSizeSpinBox->value() ) modified = true;
        else if( m_exception->titleBarIconSpacing() != m_ui.titleBarIconSpacingSpinBox->value() ) modified = true;
        else if( m_exception->hideTitleBar() != m_ui.hideTitleBar->currentIndex() ) modified = true;
        else if( overrideIndex( m_exception->mask() & HideWindowTitle, m_exception->hideWindowTitle() ) != m_ui.hideWindowTitle->currentIndex() ) modified = true;
        else if( overrideIndex( m_exception->mask() & GlassButtonHighlights, m_exception->glassButtonHighlights() ) != m_ui.glassButtonHighlights->currentIndex() ) modified = true;
        else if( m_exception->matchColorForTitleBar() != m_ui.matchColorForTitleBar->isChecked() ) modified = true;
        else if( m_exception->titleBarCustomColor() != m_ui.titleBarCustomColor->color() ) modified = true;
        else if( m_exception->systemForegroundColor() != m_ui.systemForegroundColor->isChecked() ) modified = true;
        else if( m_exception->drawTitleBarSeparator() != m_ui.drawTitleBarSeparator->isChecked() ) modified = true;
        else if( m_exception->drawBackgroundGradient() != m_ui.drawBackgroundGradient->isChecked() ) modified = true;
        else if( m_exception->gradientOverride() != m_ui.gradientOverrideLabelSpinBox->value() ) modified = true;
        else if( m_exception->opaqueTitleBar() != m_ui.opaqueTitleBar->isChecked() ) modified = true;
        else if( m_exception->opacityOverride() != m_ui.opacityOverrideLabelSpinBox->value() ) modified = true;
        else if( m_exception->isDialog() != m_ui.isDialog->isChecked() ) modified = true;
        else
        {
            // check mask
            for( CheckBoxMap::iterator iter = m_checkboxes.begin(); iter != m_checkboxes.end(); ++iter )
            {
                if( iter.value()->isChecked() != (bool)( m_exception->mask() & iter.key() ) )
                {
                    modified = true;
                    break;
                }
            }
        }

        setChanged( modified );

    }

    //___________________________________________
    void ExceptionDialog::selectWindowProperties()
    {

        // create widget
        if( !m_detectDialog )
        {
            m_detectDialog = new DetectDialog( this );
            connect( m_detectDialog, &DetectDialog::detectionDone, this, &ExceptionDialog::readWindowProperties );
        }

        m_detectDialog->detect();

    }

    //___________________________________________
    void ExceptionDialog::readWindowProperties( bool valid )
    {
        Q_CHECK_PTR( m_detectDialog );
        if( valid )
        {

            // window info
            const QVariantMap properties = m_detectDialog->properties();

            switch(m_ui.exceptionType->currentIndex())
            {

                default:
                case InternalSettings::ExceptionWindowClassName:
                m_ui.exceptionEditor->setText(properties.value(QStringLiteral("resourceClass")).toString());
                break;

                case InternalSettings::ExceptionWindowTitle:
                m_ui.exceptionEditor->setText(properties.value(QStringLiteral("caption")).toString());
                break;

            }

        }

        delete m_detectDialog;
        m_detectDialog = nullptr;

    }

}

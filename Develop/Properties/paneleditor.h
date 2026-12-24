#ifndef PANELEDITOR_H
#define PANELEDITOR_H

#include "PropertyEditor/propertyeditor.h"
#include <QString>
#include <QColor>
#include <QPersistentModelIndex>
#include <QPointer>

class QVariantAnimation;

/*
    PanelEditor -- a small, reusable PropertyEditor for a handful of slider/checkbox rows
    INSIDE a dock panel (RawPanel, MaskPanel) so they render with the SAME delegate as the
    Develop property tree (identical look + alignment) rather than hand-built QSliders.

    The owner builds rows with addSlider/addCheckbox, seeds them with setSliderReal/
    setCheckboxValue, aligns the value column with setCaptionWidth, and listens to
    settingChanged for edits. Clicking a slider caption focuses its slider + flashes the
    caption, exactly like the main tree. MaskEditor extends this with per-tool rows + the
    Color Range wheel.
*/
class PanelEditor : public PropertyEditor
{
    Q_OBJECT
public:
    explicit PanelEditor(QWidget *parent = nullptr);

    void clearRows();          // drop all rows (call before rebuilding)
    /* min/max are in SLIDER units: with div > 0 the row shows value/div (e.g. min 1,
       max 1000, div 10 = 0.1 .. 100.0), matching DevelopProperties::addSlider. */
    void addSlider(const QString &key, const QString &caption, const QString &tooltip,
                   int min, int max, int div = 0);
    /* A length: any number from min to max can be typed, to one decimal or none, and the
       slider runs over the part of it setRamp gives, in steps that grow with the number
       (SliderEditor's exact mode). A double click leaves it as it is. */
    void addLength(const QString &key, const QString &caption, const QString &tooltip,
                   double min, double max, bool decimal);
    void setRamp(const QString &key, double least, double most);
    /* A row of the owner's own: the widgets, side by side from the left of the value
       column. One that expands takes what room there is. */
    void addRow(const QString &key, const QString &caption, const QString &tooltip,
                const QList<QWidget*> &widgets);
    void addCheckbox(const QString &key, const QString &caption, const QString &tooltip);
    /* A drop-down of `items`; settingChanged reports the chosen item's TEXT. */
    void addCombo(const QString &key, const QString &caption, const QString &tooltip,
                  const QStringList &items);
    /* A line of text, seeded with `value`; settingChanged reports the text when it is
       committed (Return, or the field losing focus). */
    void addLineEdit(const QString &key, const QString &caption, const QString &tooltip,
                     const QString &value);
    void setSliderReal(const QString &key, double real);
    void setCheckboxValue(const QString &key, bool on);
    /* The row stands for several things that differ: after its value is set. */
    void setMixed(const QString &key, bool on);
    void setComboValue(const QString &key, const QString &item);
    void setLineEditValue(const QString &key, const QString &text);
    /* Grey / enable a row; of addRow's only the caption, the widgets are the owner's. */
    void setRowEnabled(const QString &key, bool on);
    void setRowShown(const QString &key, bool on);      // and fit the view to the rest
    void setRowToolTip(const QString &key, const QString &tooltip);
    void setCaption(const QString &key, const QString &caption);
    void setDefault(const QString &key, double real);       // what a double click sets
    int  sliderInt(const QString &key) const;          // current int value of a row
    class SliderEditor *sliderEditor(const QString &key) const;     // a slider row's, or null
    void setCaptionWidth(int w);   // align the value column to the main tree
    /* Size the view to its rows (call after building), plus `slack` px below the last
       row. 0 when the panel's own spacing sets the gap under it (the MaskPanel's
       mask-level rows, whose bottom margin spaces the Submasks band below them). */
    void fitHeight(int slack = 6);
    void refreshSliderLayout() override;    // + re-fit, if fitHeight sized the view

signals:
    /* A slider/checkbox changed: key is its param key, value the new int/bool. */
    void settingChanged(const QString &key, const QVariant &value);

public slots:
    void itemChange(QModelIndex index) override;   // an editor value changed

protected:
    void mousePressEvent(QMouseEvent *event) override;   // caption click -> focus slider
    void flashCaption(const QModelIndex &capIdx);        // brief white caption flash

    ItemInfo i;                                    // addItem scratch
    bool isPopulating = false;                     // suppress itemChange while seeding
    QPersistentModelIndex flashIdx;                // caption currently flashing
    QPointer<QVariantAnimation> flashAnim;
    int fitSlack = -1;                             // last fitHeight slack, -1 = never fitted
};

#endif // PANELEDITOR_H

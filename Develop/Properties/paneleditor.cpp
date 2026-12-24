#include "Develop/Properties/paneleditor.h"
#include "PropertyEditor/propertywidgets.h"     // SliderEditor
#include "Main/global.h"

#include <QScrollBar>
#include <QMouseEvent>
#include <QVariantAnimation>

PanelEditor::PanelEditor(QWidget *parent) : PropertyEditor(parent)
{
    if (G::isLogger) G::log("PanelEditor::PanelEditor");
    isDevelopTree = true;       // slider layout: the Develop override (before any row)

    /* Same chrome as the Develop tree so the rows render identically. */
    setIndentation(10);
    setAlternatingRowColors(false);
    setMouseTracking(false);
    setHeaderHidden(true);
    setSelectionMode(QAbstractItemView::NoSelection);
    setFocusPolicy(Qt::NoFocus);
    setFrameShape(QFrame::NoFrame);
    /* setFrameShape alone leaves a 1px gray frame once the app QSS styles QTreeView; a
       widget-level rule removes it so the editor blends into the panel. */
    /* Transparent, not the app stylesheet's opaque QTreeView background: these editors
       sit on a Develop subpanel that paints its own content background
       (G::panelContentBg), and an opaque viewport would punch a dark hole in it. */
    setStyleSheet("QTreeView { border: none; background: transparent; }");
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAutoFillBackground(false);
    /* Fill every non-header row with the subpanel content background, as the Develop tree
       does -- these rows ARE that panel's contents (see DevelopProperties::initialize). */
    propertyDelegate->isAlternatingRows = false;
    propertyDelegate->headerColor = G::scopeSubheaderColor;

    /* Column split identical to DevelopProperties (owners align via setCaptionWidth). */
    stringToFitCaptions = "=captions column=";
    stringToFitValues   = "======values column======";
    resizeColumns();
}

void PanelEditor::setCaptionWidth(int w)
{
    if (w > 0) setColumnWidth(CapColumn, w);
}

void PanelEditor::clearRows()
{
    if (model->rowCount() > 0) {
        close(QModelIndex());
        model->removeRows(0, model->rowCount());
    }
    sourceIdx.clear();
}

void PanelEditor::addSlider(const QString &key, const QString &caption,
                            const QString &tooltip, int min, int max, int div)
{
    clearItemInfo(i);
    i.name = key;
    i.parIdx = QModelIndex();
    i.parentName = "";
    i.captionText = caption;
    i.tooltip = tooltip;
    i.isIndent = true;
    i.hasValue = true;
    i.captionIsEditable = false;
    i.key = key;
    i.defaultValue = 0;
    i.path = "";
    i.value = i.defaultValue;
    i.delegateType = DT_Slider;
    i.type = (div == 0) ? "int" : "double";     // div 0 = integer slider, else double
    i.min = min;
    i.max = max;
    i.div = div;
    i.logScale = false;
    i.step = 1;
    i.color = G::darkgray;
    i.color1 = G::lightgray;
    i.fixedWidth = 50;
    addItem(i);
}

void PanelEditor::addCheckbox(const QString &key, const QString &caption, const QString &tooltip)
{
    clearItemInfo(i);
    i.name = key;
    i.parIdx = QModelIndex();
    i.parentName = "";
    i.captionText = caption;
    i.tooltip = tooltip;
    i.isIndent = true;
    i.hasValue = true;
    i.captionIsEditable = false;
    i.key = key;
    i.defaultValue = false;
    i.path = "";
    i.value = i.defaultValue;
    i.delegateType = DT_Checkbox;
    i.type = "bool";
    addItem(i);
}

void PanelEditor::addCombo(const QString &key, const QString &caption, const QString &tooltip,
                           const QStringList &items)
{
    clearItemInfo(i);
    i.name = key;
    i.parIdx = QModelIndex();
    i.parentName = "";
    i.captionText = caption;
    i.tooltip = tooltip;
    i.isIndent = true;
    i.hasValue = true;
    i.captionIsEditable = false;
    i.key = key;
    i.defaultValue = items.value(0);
    i.path = "";
    i.value = i.defaultValue;
    i.delegateType = DT_Combo;
    i.type = "QString";
    i.dropList = items;
    addItem(i);
}

void PanelEditor::addLineEdit(const QString &key, const QString &caption,
                              const QString &tooltip, const QString &value)
{
    clearItemInfo(i);
    i.name = key;
    i.parIdx = QModelIndex();
    i.parentName = "";
    i.captionText = caption;
    i.tooltip = tooltip;
    i.isIndent = true;
    i.hasValue = true;
    i.captionIsEditable = false;
    i.key = key;
    i.defaultValue = QString();
    i.path = "";
    i.value = value;
    i.delegateType = DT_LineEdit;
    i.type = "string";
    addItem(i);
}

void PanelEditor::setSliderReal(const QString &key, double real)
{
    const QModelIndex vIdx = sourceIdx.value(key);
    if (!vIdx.isValid()) return;
    if (vIdx.data(UR_Editor).value<void*>() == nullptr) return;   // editor not realized
    const int div = vIdx.data(UR_Div).toInt();
    const int factor = (div == 0) ? 1 : div;
    /* Programmatic seed -> must not echo back as settingChanged. */
    const bool wasPop = isPopulating;
    isPopulating = true;
    setItemValue(vIdx, static_cast<int>(qRound(real * factor)));
    isPopulating = wasPop;
}

void PanelEditor::setCheckboxValue(const QString &key, bool on)
{
    const QModelIndex vIdx = sourceIdx.value(key);
    if (!vIdx.isValid()) return;
    if (vIdx.data(UR_Editor).value<void*>() == nullptr) return;
    const bool wasPop = isPopulating;
    isPopulating = true;
    setItemValue(vIdx, on);
    isPopulating = wasPop;
}

void PanelEditor::setMixed(const QString &key, bool on)
{
    const QModelIndex vIdx = sourceIdx.value(key);
    if (!vIdx.isValid()) return;
    void *editor = vIdx.data(UR_Editor).value<void*>();
    if (!editor) return;
    const bool wasPop = isPopulating;
    isPopulating = true;
    const int type = vIdx.data(UR_DelegateType).toInt();
    if (type == DT_Slider) static_cast<SliderEditor*>(editor)->setMixed(on);
    else if (type == DT_Checkbox && on) static_cast<CheckBoxEditor*>(editor)->setMixed();
    isPopulating = wasPop;
}

void PanelEditor::setLineEditValue(const QString &key, const QString &text)
{
    const QModelIndex vIdx = sourceIdx.value(key);
    if (!vIdx.isValid()) return;
    if (vIdx.data(UR_Editor).value<void*>() == nullptr) return;
    const bool wasPop = isPopulating;
    isPopulating = true;
    setItemValue(vIdx, text);
    isPopulating = wasPop;
}

void PanelEditor::setComboValue(const QString &key, const QString &item)
{
    const QModelIndex vIdx = sourceIdx.value(key);
    if (!vIdx.isValid()) return;
    if (vIdx.data(UR_Editor).value<void*>() == nullptr) return;
    const bool wasPop = isPopulating;
    isPopulating = true;            // a programmatic seed must not echo as settingChanged
    setItemValue(vIdx, item);
    isPopulating = wasPop;
}

void PanelEditor::setRowEnabled(const QString &key, bool on)
{
    setItemEnabled(key, on);
}

int PanelEditor::sliderInt(const QString &key) const
{
    const QModelIndex vIdx = sourceIdx.value(key);
    return vIdx.isValid() ? vIdx.data(Qt::EditRole).toInt() : 0;
}

SliderEditor *PanelEditor::sliderEditor(const QString &key) const
{
    const QModelIndex vIdx = sourceIdx.value(key);
    if (!vIdx.isValid() || vIdx.data(UR_DelegateType).toInt() != DT_Slider) return nullptr;
    return static_cast<SliderEditor*>(vIdx.data(UR_Editor).value<void*>());
}

void PanelEditor::fitHeight(int slack)
{
    fitSlack = slack;
    int h = slack;
    for (int r = 0; r < model->rowCount(); ++r)
        h += sizeHintForRow(r);
    setFixedHeight(h);
}

void PanelEditor::refreshSliderLayout()
{
    PropertyEditor::refreshSliderLayout();
    if (fitSlack >= 0) fitHeight(fitSlack);     // slider rows changed height
}

void PanelEditor::itemChange(QModelIndex index)
{
    if (isPopulating) return;
    emit settingChanged(index.data(UR_Source).toString(), index.data(Qt::EditRole));
}

void PanelEditor::mousePressEvent(QMouseEvent *event)
{
    /* Click a slider row's caption -> focus its slider (arrow keys nudge) + flash the
       caption, like DevelopProperties::mousePressEvent (the base does not select on
       click). */
    /* Not a branch expand/collapse unless the base says so below: stale state would make
       the following double click (if any) toggle an unrelated branch. */
    pressBranch = QModelIndex();
    if (event->button() == Qt::LeftButton) {
        const QModelIndex idx = indexAt(event->pos());
        if (idx.isValid() && idx.column() == CapColumn) {
            const QModelIndex valIdx = model->index(idx.row(), ValColumn, idx.parent());
            if (valIdx.data(UR_DelegateType).toInt() == DT_Slider) {
                if (auto *se = static_cast<SliderEditor*>(
                        valIdx.data(UR_Editor).value<void*>()))
                    se->focusSlider();
                flashCaption(idx);
                return;
            }
        }
    }
    PropertyEditor::mousePressEvent(event);
}

void PanelEditor::flashCaption(const QModelIndex &capIdx)
{
    if (!capIdx.isValid()) return;
    if (flashAnim) { flashAnim->stop(); flashAnim->deleteLater(); }
    if (flashIdx.isValid() && flashIdx != capIdx)
        model->setData(flashIdx, QVariant(), UR_FlashLevel);
    flashIdx = capIdx;
    auto *anim = new QVariantAnimation(this);
    flashAnim = anim;
    anim->setDuration(450);
    anim->setStartValue(1.0);
    anim->setEndValue(0.0);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(anim, &QVariantAnimation::valueChanged, this, [this](const QVariant &val){
        if (flashIdx.isValid()) model->setData(flashIdx, val.toReal(), UR_FlashLevel);
    });
    connect(anim, &QVariantAnimation::finished, this, [this, anim]{
        if (flashIdx.isValid()) model->setData(flashIdx, QVariant(), UR_FlashLevel);
        flashIdx = QModelIndex();
        anim->deleteLater();
    });
    anim->start();
}

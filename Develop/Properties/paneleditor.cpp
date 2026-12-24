#include "Develop/Properties/paneleditor.h"
#include "PropertyEditor/propertywidgets.h"     // SliderEditor
#include "Main/global.h"

#include <QHBoxLayout>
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
    if (w <= 0 || w == columnWidth(CapColumn)) return;
    setColumnWidth(CapColumn, w);
    if (fitSlack >= 0) fitHeight(fitSlack);     // a caption may wrap now, or no longer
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

void PanelEditor::addLength(const QString &key, const QString &caption,
                            const QString &tooltip, double min, double max, bool decimal)
{
    const int unit = decimal ? 10 : 1;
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
    i.defaultValue = "__Ignore__";
    i.path = "";
    i.value = min;
    i.delegateType = DT_Slider;
    i.type = decimal ? "double" : "int";
    i.min = qRound(min * unit);
    i.max = qRound(max * unit);
    i.div = decimal ? unit : 0;
    i.exact = true;
    i.step = 1;
    i.color = G::darkgray;
    i.color1 = G::lightgray;
    i.fixedWidth = 50;
    addItem(i);
}

void PanelEditor::setRamp(const QString &key, double least, double most)
{
    if (SliderEditor *slider = sliderEditor(key)) slider->setRamp(least, most);
}

void PanelEditor::addRow(const QString &key, const QString &caption, const QString &tooltip,
                         const QList<QWidget*> &widgets)
{
    clearItemInfo(i);
    i.name = key;
    i.parIdx = QModelIndex();
    i.parentName = "";
    i.captionText = caption;
    i.tooltip = tooltip;
    i.isIndent = true;
    i.hasValue = false;
    i.captionIsEditable = false;
    addItem(i);
    sourceIdx[key] = valIdx;            // addItem keeps it only of its own editors

    QWidget *row = new QWidget;
    row->setAttribute(Qt::WA_TranslucentBackground);
    QHBoxLayout *l = new QHBoxLayout(row);
    l->setContentsMargins(G::propertyWidgetMarginLeft, 0, G::propertyWidgetMarginRight, 0);
    l->setSpacing(10);
    int most = 0;
    bool expands = false;
    for (QWidget *w : widgets) {
        /* The style sheet says how large they are, and is not applied until they show. */
        w->ensurePolished();
        for (QWidget *part : w->findChildren<QWidget*>()) part->ensurePolished();
        const bool wide = w->sizePolicy().expandingDirections() & Qt::Horizontal;
        l->addWidget(w, wide ? 1 : 0);
        most = qMax(most, w->sizeHint().height());
        expands |= wide;
    }
    if (!expands) l->addStretch(1);
    /* Taller than the text rows, with room round it. The view asks a row's widget how
       high it is, and an unplaced one is higher than any row. */
    constexpr int kRoom = 10;
    model->setData(capIdx, qMax(0, most + kRoom - G::propertyRowHeight()),
                   UR_ExtraRowHeight);
    row->resize(row->width(), G::propertyRowHeight());
    setIndexWidget(valIdx, row);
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

void PanelEditor::setRowShown(const QString &key, bool on)
{
    const QModelIndex idx = sourceIdx.value(key);
    if (!idx.isValid() || isRowHidden(idx.row(), QModelIndex()) != on) return;
    setRowHidden(idx.row(), QModelIndex(), !on);
    if (fitSlack >= 0) fitHeight(fitSlack);
}

void PanelEditor::setRowToolTip(const QString &key, const QString &tooltip)
{
    const QModelIndex idx = sourceIdx.value(key);
    if (!idx.isValid() || idx.data(Qt::ToolTipRole).toString() == tooltip) return;
    model->setData(idx, tooltip, Qt::ToolTipRole);
    model->setData(idx.siblingAtColumn(CapColumn), tooltip, Qt::ToolTipRole);
}

void PanelEditor::setCaption(const QString &key, const QString &caption)
{
    const QModelIndex idx = sourceIdx.value(key);
    if (!idx.isValid()) return;
    const QModelIndex cap = idx.siblingAtColumn(CapColumn);
    if (cap.data().toString() != caption) model->setData(cap, caption);
}

void PanelEditor::setDefault(const QString &key, double real)
{
    const QModelIndex idx = sourceIdx.value(key);
    if (idx.isValid()) model->setData(idx, real, UR_DefaultValue);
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
        if (!isRowHidden(r, QModelIndex())) {
            /* The view goes by what an addRow widget asks for, sizeHintForRow by what it
               has now. */
            const QWidget *own = indexWidget(model->index(r, ValColumn));
            h += qMax(sizeHintForRow(r), own ? own->sizeHint().height() : 0);
        }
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

#ifndef PROPERTYEDITOR_H
#define PROPERTYEDITOR_H

#include <QtWidgets>
#include "Main/dockwidget.h"  // includes BarBtn
#include "propertydelegate.h"
#include "PropertyEditor/propertywidgets.h"


/* PropertyEditor Notes -----------------------------------------------------------------------


*/

class PropertyModel : public QStandardItemModel
{
    Q_OBJECT
public:
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
};

class PropertyEditor : public QTreeView
{
    Q_OBJECT
public:
    explicit PropertyEditor(QWidget *parent);
    ~PropertyEditor() override;
    QStandardItemModel *model;
    PropertyDelegate *propertyDelegate;
//    SortProperties *proxy;
    const QStyleOptionViewItem *styleOptionViewItem;
    void setSolo(bool isSolo);
    void setExpandRecursively(bool isExpandRecursively);
    void expandBranch(QString text);
    int indentation;
    QString stringToFitCaptions;
    QString stringToFitValues;
    int width;
    int captionColumnWidth;
    int valueColumnWidth;
    bool ignoreFontSizeChangeSignals = false;
    QModelIndex capIdx; // used to get index for added item when subclassing addItem
    QModelIndex valIdx; // used to hide/show rows etc
    QModelIndex ordIdx; // used to order rows etc

    struct ItemInfo {
        QString name;
        int sortOrder;
        QString parentName;
        QString path;                   // the path in settings
        bool isHeader = false;
        bool isIndent = true;
        bool decorateGradient = false;
        bool hasValue;
        QString tooltip;
        QString captionText;
        bool okToCollapseRoot = true;   // force root stay expanded (ie Templates in EmbelProperties)
        bool isDecoration = true;       // show collapse/expand decoration in header
        bool captionIsEditable;
        QVariant defaultValue;          // when created and when double click caption
        QVariant value;
        QString key;
        QString type;
        int delegateType;
        int min;
        int max;
        int div;                        // used to convert slider int amount to double ie / 100
        bool logScale = false;          // DT_Slider: min/max a LOG range (eg Kelvin)
        bool exact = false;             // DT_Slider: SliderEditor's exact mode (lengths)
        int step;                       // amount to adjust slider one pixel
        int fixedWidth;                 // width of control (ie lineedit in slider)
        QString color;                  // slider start, LineEdit/LabelEdit text
        QString color1;                 // slider end
        QStringList dropList;
        QStringList dropIconList;       // file location of icons
        QModelIndex parIdx;             // datamodel parent index for the item
        QModelIndex index;
        int itemIndex;                  // index for item (use when many items ie borders)
        int assocIndex;                 // used for anchorObject
    };
    QWidget* addItem(ItemInfo &i); // abstract addItem
    /* Add a non-interactive divider/spacer row: a full-width band `height` px tall with
       an optional centred horizontal rule `lineHeight` px thick in `lineColor` (a fully
       transparent color or lineHeight 0 draws a plain gap). Drawn by PropertyDelegate;
       the row is spanned, unselectable and has no value editor. Pass parIdx OR parentName
       to nest it (default = a root row). name is optional (for findCaptionIndex). */
    void addDivider(int height, int lineHeight, QColor lineColor,
                    QModelIndex parIdx = QModelIndex(), QString parentName = QString(),
                    QString name = QString());
    void copyTemplate(QString name);
    QVariant getItemValue(QString name, QModelIndex parent);
    bool setItemValue(QString name, QVariant val);
    void setItemValue(QModelIndex idx, QVariant value);
    void getItemInfo(QModelIndex &idx, ItemInfo &copy);
    void clearItemInfo(ItemInfo &i);
    void setItemEnabled(QString name, bool state);
    void getIndexFromNameAndParent(QString name, QString parName, QModelIndex = QModelIndex());
    bool getIndex(QString caption, QModelIndex parent = QModelIndex());
    QModelIndex findCaptionIndex(QString name);
    QModelIndex findValueIndex(QString name);
    int uniqueItemIndex(QModelIndex parentIdx = QModelIndex());
    QModelIndex getItemIndex(int itemIndex, QModelIndex parentIdx = QModelIndex());
    void updateHiddenRows(QModelIndex parent);
    QModelIndex foundIdx;
    void close(QModelIndex parent);
    void diagnosticProperties(QModelIndex parent);

    QMap<QString, QModelIndex> sourceIdx;
    void recolorText(const QColor &from, const QColor &to);
    /* G::sliderAboveBelow changed: re-lay every slider editor and re-measure the rows.
       Subclasses that size themselves to their rows re-fit after the base. */
    virtual void refreshSliderLayout();
    /* refreshSliderLayout on every PropertyEditor in the app, or only the Develop ones. */
    static void refreshAllSliderLayouts(bool developOnly = false);
    /* SLIDER LAYOUT of this tree. A Develop tree (DevelopProperties and the PanelEditors:
       Raw, Mask) uses the Develop-only override ("Above:below sliders" in the Scope
       header and Develop context menus) once it has been set; every other tree, and
       Develop until then, uses the preference G::sliderAboveBelow. Set isDevelopTree in
       the subclass constructor, before any slider row is added. */
    bool isDevelopTree = false;
    static int developSliderLayout;     // -1 follow the preference, 0 single line, 1 above/below
    static bool developSlidersAboveBelow();    // the Develop trees' effective layout
    bool slidersAboveBelow() const;

protected:
    void toggleBranch(const QModelIndex &capIdx);
    bool toggleBranchAt(const QPoint &pos);
    /* The branch row the last mousePressEvent expanded / collapsed, so the double click
       that may follow can toggle it back.  Subclasses that intercept a press without
       calling PropertyEditor::mousePressEvent must clear it. */
    QPersistentModelIndex pressBranch;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void drawBranches(QPainter *painter, const QRect &rect,
                      const QModelIndex &index) const override;

signals:
    void fontSizeChange(int fontSize);

public slots:
    void editorWidgetToDisplay(QModelIndex idx, QWidget *editor);
    virtual void itemChange(QModelIndex);
    void fontSizeChanged(int fontSize);
    void resizeColumns(/*QString stringToFitCaptions, QString stringToFitValues*/);
//    /*virtual*/ void selectionChanged(const QItemSelection &selected, const QItemSelection &deselected) override;

private:
    void collapseAllExcept();
    int itemIndex = -1;
    QLinearGradient categoryBackground;
    bool isSolo;
    bool isExpandRecursively;
};


#endif // PROPERTYEDITOR_H

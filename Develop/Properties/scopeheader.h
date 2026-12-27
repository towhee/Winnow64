#ifndef SCOPEHEADER_H
#define SCOPEHEADER_H

#include <QImage>
#include <QWidget>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

class LayerRowDelegate;
class QAbstractItemView;
class QLabel;
class QListView;
class QMenu;
class QStandardItemModel;
class QVBoxLayout;
class QComboBox;
class QLineEdit;
class BarBtn;

/* Move to New Layer and Merge with Layer Below, for a layer of text or shapes: what they
   would do, or why they cannot now (empty = they can). move is empty on any other layer. */
struct DrawnCommands {
    QString move, moveTip, moveWhyNot;
    QString mergeTip, mergeWhyNot;
};

/*
    ScopeHeader -- the Develop dock's scope control: ONE gradient-headed line naming the
    layer everything below it edits. In code a layer is an EditScope.

        | v Layers: 3 [Base v] [+] [-] [eye] [:] |   <- the whole control
        |   MaskPanel / LayerPanel               |   <- details: a mask's / a pixel layer's
        |   Basic / Color / ...                  |   <- detail, slot EditsDetail (the tree)

    ONE LINE OR A LIST ("Show layers list", setSingleLine; the bar's [:] and the Develop
    context menu).
    On, the combo and the bar's eye give way to a list under the bar that is always
    open, a row a layer, each with its own eye:

        | v Layers: 3                [+] [-] [:] |
        | (o) [thumb] Heron            pixels    |
        | (o) [thumb] Subject          mask      |
        | (o) [thumb] Base             photo     |
        | -------------------------------------- |   <- listRule, over a LayerPanel with
                                                        no header at its top

    The combo's open list and that list are two views of ONE model drawn by one delegate
    (Develop/Layers/layerrowdelegate.h), with one drag to reorder. THE TOP ROW IS THE TOP
    OF THE STACK, as in every layers panel, so a row is not a scope index: rowOf /
    layerOf convert, and Base (index 0, applied first) is always the last row.

    The leading arrow hides/shows everything below the bar -- the MaskPanel and the
    adjustment tree, so the sub-headers it folds away (Mask, Submasks, Basic, Color, ...)
    are offset G::subHeaderIndent right of it, arrow and title, to read as its children.
    The combo carries every layer on the image (index 0 is always Base, "Global" in code
    and in the recipe); [+] adds a layer; the trailing [eye] [:] pair -- eye then menu, the order every band and row in
    this dock uses -- acts on whichever layer is selected. There is NO containment rail:
    the bar and the editor below it are adjacent and alone.

    The detail widgets (setRowDetail), drawn top to bottom in slot order: the LayerNotice,
    the LayerPanel, the MaskPanel, then the adjustment tree (DevelopProperties). They
    belong to the CALLER -- this widget only positions them -- and they are NOT indented,
    so the tree's left edge (and any rule it paints) coincides with this widget's. There
    is only ever ONE editor: DevelopProperties::buildTree repopulates it on every scope
    switch.

    Interaction (emissions that loop back into setScopeRows are DEFERRED a tick, so a
    widget is never deleted inside its own signal handler):
      - Arrow / label click -> editsCollapseToggled(on)  (folds the details away)
      - Combo pick / row click -> scopeSelected(name) (makes it the active layer)
      - Combo typing, or a double click in the list -> renameToRequested(name)
                        (Enter / focus-out renames it, Escape reverts; never Base)
      - Drag a row   -> scopeMoveRequested(from, to) (Base's row does not drag and
                        nothing drops below it)
      - [+]          -> newLayerRequested            (Masks, Pixels or Annotations)
      - [eye]        -> scopeEnabledToggled(i, on)   (EditScope::enabled)
      - [:]          -> the active scope's actions, plus the panel-wide "Reset all edits"
                        and "Edits help" (this bar's menu is the only menu in the panel)

    The whole-mask preview eye and the mask-overlay menu rows of the original dropdown
    header are gone: show/hide is the bar's eye, and the mask-overlay controls live in the
    Mask panel. Their setters are kept as inert state-holders so
    DevelopProperties' existing calls still compile and behave.
*/
class ScopeHeader : public QWidget
{
    Q_OBJECT
public:
    explicit ScopeHeader(QWidget *parent = nullptr);

    /* One layer's display state. isGlobal marks index 0, which applies to the whole
       image and so cannot be renamed or deleted; it is shown as "Base" whatever name it
       carries. type: "photo", "mask", "pixels",
       "paint" or "baked". */
    struct ScopeRowInfo {
        QString name;
        bool    enabled  = true;    // EditScope::enabled -> the eye
        bool    isGlobal = false;   // index 0: applies globally
        bool    isPixels = false;   // a pixel layer (EditScope::isPixelLayer)
        bool    isBaked  = false;   // ...that is a picture of the layers under it
        bool    isPaint  = false;   // ...that is only what was painted
        bool    isText   = false;   // ...that is words, drawn from the recipe
        bool    isShape  = false;   // ...or a shape
        QString type;
        QString source;             // a pixel layer's note of where it came from
        QImage  thumb;
    };
    /* The two commands in the menu of a layer of text or shapes, asked for as it opens. */
    std::function<DrawnCommands()> drawnCommands;
    static QString baseName();      // "Base": what index 0 is called on screen
    /* The menus' two resets: a layer's adjustments, and (pixel layers only) its size,
       eraser and so on. An annotation layer (text, shapes, paint) words them its own way. */
    static QString resetName(const QString &layer, bool annotation);
    static QString resetPlacementName(const QString &layer, bool annotation);

    /* Refill the combo and select currentIndex WITHOUT emitting scopeSelected. */
    void setScopes(const QStringList &names, int currentIndex);
    /* Primary refresh: names + per-scope enabled + which is Global. rows are in stack
       order, Base first. */
    void setScopeRows(const QVector<ScopeRowInfo> &rows, int active);
    /* A thumbnail that was ready later than its row. */
    void setThumb(int layer, const QImage &thumb);
    /* The combo (true) or the always-open list (false). */
    void setSingleLine(bool on);
    bool isSingleLine() const { return singleLine; }
    static QString layersListName() { return tr("Show layers list"); }

    /* The editor widgets, drawn top to bottom in slot order: NoticeDetail is the
       LayerNotice (a line about a baked layer), LayerDetail the LayerPanel, MaskDetail
       the MaskPanel (both are up while painting over a mask, and the color has to be in
       sight), EditsDetail the adjustment tree. Each is owned by the CALLER and
       survives every refresh. Pass nullptr to detach a slot. */
    enum RowDetailSlot { NoticeDetail, LayerDetail, MaskDetail, EditsDetail,
                         RowDetailSlotCount };
    void setRowDetail(QWidget *detail, int slot);
    /* The LayerPanel has a header at its top now, or not: no listRule over one. */
    void setLayerHeaded(bool on) { layerHeaded = on; syncListRule(); }

    /* Inert state-holders: this header has no preview eye, no per-scope group and no
       mask-overlay menu (see the class comment), but DevelopProperties still pushes the
       state and reads it back. */
    void setPreviewShown(bool shown) { previewShown = shown; }
    // Tick of the menu's "Show masked areas only" (EditScope::maskedOnly on Global)
    void setMaskedOnly(bool on) { maskedOnly = on; }
    void setGlobalActive(bool isGlobal) { globalActive = isGlobal; }
    void setMaskOverlayAvailable(bool available) { maskOverlayAvailable = available; }
    void setMaskOverlayShown(bool shown) { maskOverlayShown = shown; }
    void setCollapsed(bool collapsed);      // state only -- the bar never hides
    bool isCollapsed() const { return collapsed; }
    /* The bar's own arrow: hide/show the details below it (the bar itself always stays
       visible). Silent -- editsCollapseToggled is a USER click only. */
    void setEditsCollapsed(bool collapsed);
    bool isEditsCollapsed() const { return editsCollapsed; }
    QString currentScopeName() const;

    /* The narrowest the BAR can be drawn whole -- arrow, "Layers", the combo at
       its own minimum, the gaps, and [+] [-] [eye] [:]. The dock hands this to
       setMinimumWidth so the splitter cannot squeeze the trailing buttons out of sight:
       the scope block scrolls VERTICALLY inside a QScrollArea, which happily clips
       horizontally instead of refusing to shrink, so the floor has to be set on the dock
       itself. Read from the layout (not minimumSizeHint) so it is valid before the
       widget is ever shown. */
    int barMinimumWidth() const;

signals:
    void scopeSelected(const QString &name);    // user picked a different scope
    void renameRequested();                      // menu: rename the selected scope
    void renameToRequested(const QString &name); // combo text edit: rename the active scope
    void duplicateRequested();                   // menu: copy of the scope
    void moveToNewLayerRequested();              // menu, text or shapes: the one in hand
    void mergeDownRequested();                   // menu, text or shapes: with the one below
    void copyToLayerRequested();                 // menu, mask: its pixels as a new layer
    void copyPixelsRequested();                  // menu, mask: its pixels, to the clipboard
    /* menu: the layers up to index (-1 = all) as one picture, or that baked one again. */
    void bakeRequested(int index, bool again);
    void resetScopeRequested();                  // menu: reset the scope to identity
    void resetPlacementRequested();              // menu, pixel layer: size, eraser, ...
    void removeScopeRequested();                 // [-] / menu: remove the selected scope
    void newLayerRequested();                    // [+]: a mask, pixels or an annotation
    void addScopeRequested();                    // menu: add a mask
    void resetAllEditsRequested();               // menu: wipe every edit on this image
    void maskedOnlyToggled(bool hide);      // menu: "Show masked areas only"
    void layersListToggled(bool on);        // menu: "Show layers list"
    void addMaskRequested();                     // menu: add a mask tool to this scope
    void maskOverlayToggled();                   // show/hide the mask overlay
    void previewToggled(bool shown);             // show/ignore the whole scope
    void collapseToggled(bool collapsed);        // hide/show the scope's tree items
    /* The bar's arrow was clicked: the details below are now hidden (true) or shown. */
    void editsCollapseToggled(bool collapsed);
    /* A scope's show/hide eye was toggled (index into the scope stack, 0 = Global). */
    void scopeEnabledToggled(int index, bool on);
    /* A row was dragged to a new place in the list. from and to are scope indices, both
       >= 1 (Base never moves and nothing goes below it); to is the index the scope ends
       up at. */
    void scopeMoveRequested(int from, int to);
    /* Menu: "Layers help" -- the owner opens Docs/developeditshelp.html (this header knows
       nothing about Docs or HtmlWindow). */
    void helpRequested();

protected:
    void paintEvent(QPaintEvent *) override;         // gradient behind the scope bar
    bool eventFilter(QObject *obj, QEvent *event) override;   // "Layers" click -> toggle

private:
    void buildScopeBar(QVBoxLayout *outer);   // the one-line scope selector
    void toggleEditsCollapsed();              // the bar's arrow (emits)
    void updateEditsCollapseIcon();           // arrow glyph <-> editsCollapsed
    void updateScopeBar();                    // refill the combo + eye (emits nothing)
    void showScopeMenu();                     // the bar's [:]
    void addHelpAction(QMenu *menu);          // trailing "Edits help"
    void toggleActiveEnabled();               // the bar's eye: flip EditScope::enabled
    static void setEyeIcon(BarBtn *b, bool shown);      // eye.png / eye_off.png
    void selectScopeDeferred(const QString &name);      // emit scopeSelected next tick
    void hookScopeEdit();                     // wire the editable combo's line edit
    void commitScopeEdit();                   // Enter / focus-out: emit renameToRequested
    /* The stack upside down: the top row is the last layer. Its own inverse. */
    int  rowOf(int layer) const;
    int  layerOf(int row) const { return rowOf(row); }
    void setRowTips(int layer, const ScopeRowInfo &info);
    void fitLayerList();                      // up to kListRows tall, then it scrolls
    /* Drag-to-reorder, in the combo's open list or the layers list (event filters on
       their viewports). Rows and gaps are VIEW rows: gap g is above row g. */
    bool rowDragEvent(QAbstractItemView *v, QEvent *event);     // true = consumed
    bool listEvent(QEvent *event);            // the list's clicks, eyes and renames
    int  dropGapAt(QAbstractItemView *v, const QPoint &pos) const;
    void showDropLine(QAbstractItemView *v, int gap);           // -1 hides it
    void endRowDrag(QAbstractItemView *v);

    /* The whole control on one line -- "Layers: 3 [Base v] [+] [-] [eye] [:]". It stands
       in for a panel header band, so paintEvent draws the property-header gradient
       behind it. */
    QWidget     *scopeBar        = nullptr;
    BarBtn      *barCollapseBtn  = nullptr;   // leading arrow: fold the details away
    QLabel      *barLabel        = nullptr;   // "Layers" -- a click toggles the arrow
    QLabel      *barCountLabel   = nullptr;   // ": n" layer count, Base not counted
    QComboBox   *scopeCombo      = nullptr;
    QWidget     *barFiller       = nullptr;   // the combo's stretch, in list mode
    static constexpr int kListRows = 8;
    bool         singleLine      = true;
    QStandardItemModel *rowModel = nullptr;   // both views' rows, top of the stack first
    QListView   *layerList       = nullptr;   // the always-open list; hidden in one line
    /* A line between that list and the panel under it: both are plain panel surface. Not
       over a header band (Mask attributes, Text Parameters, Basic), which shows where it
       starts. */
    QWidget     *listRule        = nullptr;
    void syncListRule();
    bool         layerHeaded     = false;
    LayerRowDelegate *listDelegate = nullptr;
    /* The combo's line edit while a MASK scope is active (QComboBox owns it and deletes it
       when setEditable(false) runs for Global), and whether the user has typed into it
       since the last refill -- a refill or a popup pick sets the text too, and must not
       read back as a rename. */
    QLineEdit   *hookedEdit      = nullptr;
    bool         scopeEditPending = false;
    /* Row drag state. dragRow is the VIEW row pressed (-1 = none, and never Base's, the
       last: it does not drag); dragging turns on once the mouse has moved
       startDragDistance; dropLine is the insertion marker drawn on the list's viewport. */
    int          dragRow         = -1;
    QPoint       dragPressPos;
    bool         dragging        = false;
    int          dropGap         = -1;
    QWidget     *dropLine        = nullptr;
    int          pressedRow      = -1;        // the list row a click began on
    BarBtn      *barAddBtn       = nullptr;   // [+] new layer
    BarBtn      *barRemoveBtn    = nullptr;   // [-] delete the active layer (not Base)
    BarBtn      *barEyeBtn       = nullptr;
    BarBtn      *barMenuBtn      = nullptr;

    /* Host for the detail widgets. Translucent because under the app stylesheet a plain
       QWidget fills its background opaquely, painting over the dock background. */
    QWidget     *rowsContainer = nullptr;
    QVBoxLayout *rowsLayout    = nullptr;
    /* The detail widgets (setRowDetail) and the wrappers they sit in. The wrappers are
       ours; the details inside them are not, so neither is deleted here. */
    QWidget     *rowDetail[RowDetailSlotCount]  = {};
    QWidget     *detailWrap[RowDetailSlotCount] = {};

    QStringList names;                     // current scope names (for currentScopeName)
    /* Per-scope enabled state from the last setScopeRows, so the eye can report and flip
       the ACTIVE scope without asking the owner. */
    QVector<bool> enabledStates;
    QVector<bool> pixelLayers;             // which are pixel layers (the menu differs)
    QVector<bool> annotationLayers;        // ...which of those are text, shapes or paint
    QVector<bool> bakedLayers;             // ...and which of those are baked ones
    int  activeIndex  = 0;
    bool previewShown = true;
    bool maskedOnly = false;
    bool collapsed    = false;             // setCollapsed state (inert)
    bool editsCollapsed = false;           // the bar's arrow: details below hidden
    bool globalActive = true;
    bool maskOverlayAvailable = false;
    bool maskOverlayShown     = false;     // matches ImageView: the tint starts hidden
};

#endif // SCOPEHEADER_H

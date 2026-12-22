#ifndef SCOPEHEADER_H
#define SCOPEHEADER_H

#include <QWidget>
#include <QString>
#include <QStringList>
#include <QVector>

class QLabel;
class QMenu;
class QVBoxLayout;
class QComboBox;
class QLineEdit;
class BarBtn;

/*
    ScopeHeader -- the Develop dock's scope control: ONE gradient-headed line naming the
    scope everything below it edits.

        | v Masks [Global v] [+] [-] [eye] [:] |   <- the whole scope control
        |   MaskPanel                          |   <- detail, slot MaskDetail
        |   Basic / Color / ...                |   <- detail, slot EditsDetail (the tree)

    The leading arrow hides/shows everything below the bar -- the MaskPanel and the
    adjustment tree, so the sub-headers it folds away (Mask, Submasks, Basic, Color, ...)
    are offset G::subHeaderIndent right of it, arrow and title, to read as its children.
    The combo carries every scope on the image (index 0 is always Global); [+] adds a
    mask; the trailing [eye] [:] pair -- eye then menu, the order every band and row in
    this dock uses -- acts on whichever scope the combo has selected. There is NO scope
    list and NO containment rail: the bar and the editor below it are adjacent and alone,
    so there is nothing for a rail to bracket and no list of candidates to pick the
    editor's owner out of.

    The detail widgets (setRowDetail), drawn top to bottom in slot order: the MaskPanel,
    then the adjustment tree (DevelopProperties). They belong to the CALLER -- this widget
    only positions them -- and they are NOT indented, so the tree's left edge (and any
    rule it paints) coincides with this widget's. There is only ever ONE editor:
    DevelopProperties::buildTree repopulates it on every scope switch.

    Interaction (emissions that loop back into setScopeRows are DEFERRED a tick, so a
    widget is never deleted inside its own signal handler):
      - Arrow / label click -> editsCollapseToggled(on)  (folds the details away)
      - Combo pick   -> scopeSelected(name)          (makes it the active scope)
      - Combo typing -> renameToRequested(name)      (a MASK scope's combo is editable:
                        Enter / focus-out renames it, Escape reverts; Global's is not)
      - Popup drag   -> scopeMoveRequested(from, to) (drag a mask row in the open list
                        to reorder; Global's row does not drag and nothing drops above it)
      - [+]          -> addScopeRequested            (new mask)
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

    /* One scope's display state. isGlobal marks index 0, which applies to the whole
       image and so cannot be renamed or deleted. */
    struct ScopeRowInfo {
        QString name;
        bool    enabled  = true;    // EditScope::enabled -> the bar's eye
        bool    isGlobal = false;   // index 0: applies globally
    };

    /* Refill the combo and select currentIndex WITHOUT emitting scopeSelected. */
    void setScopes(const QStringList &names, int currentIndex);
    /* Primary refresh: names + per-scope enabled + which is Global. */
    void setScopeRows(const QVector<ScopeRowInfo> &rows, int active);

    /* The editor widgets, drawn top to bottom in slot order: MaskDetail is the MaskPanel,
       EditsDetail the adjustment tree. Each is owned by the CALLER and survives every
       refresh. Pass nullptr to detach a slot. */
    enum RowDetailSlot { MaskDetail = 0, EditsDetail = 1, RowDetailSlotCount };
    void setRowDetail(QWidget *detail, int slot);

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

    /* The narrowest the BAR can be drawn whole -- arrow, "Masks", the combo at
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
    void resetScopeRequested();                  // menu: reset the scope to identity
    void removeScopeRequested();                 // [-] / menu: remove the selected scope
    void addScopeRequested();                    // [+] / menu: add a new scope
    void resetAllEditsRequested();               // menu: wipe every edit on this image
    void maskedOnlyToggled(bool hide);      // menu: "Show masked areas only"
    void addMaskRequested();                     // menu: add a mask tool to this scope
    void maskOverlayToggled();                   // show/hide the mask overlay
    void previewToggled(bool shown);             // show/ignore the whole scope
    void collapseToggled(bool collapsed);        // hide/show the scope's tree items
    /* The bar's arrow was clicked: the details below are now hidden (true) or shown. */
    void editsCollapseToggled(bool collapsed);
    /* A scope's show/hide eye was toggled (index into the scope stack, 0 = Global). */
    void scopeEnabledToggled(int index, bool on);
    /* A mask row was dragged to a new place in the combo's open list. from and to are
       scope indices, both >= 1 (Global never moves and nothing goes above it); to is the
       index the scope ends up at. */
    void scopeMoveRequested(int from, int to);
    /* Menu: "Masks help" -- the owner opens Docs/developeditshelp.html (this header knows
       nothing about Docs or HtmlWindow). */
    void helpRequested();

protected:
    void paintEvent(QPaintEvent *) override;         // gradient behind the scope bar
    bool eventFilter(QObject *obj, QEvent *event) override;   // "Masks" click -> toggle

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
    /* Drag-to-reorder in the combo's open list (an event filter on its viewport). */
    bool popupDragEvent(QEvent *event);       // true = consumed
    int  popupDropGap(const QPoint &pos) const;   // insertion gap 1..count under pos
    void showDropLine(int gap);               // -1 hides it
    void endPopupDrag();

    /* The whole scope control on one line -- "Scope [Global v] [+] [-] [eye] [:]". It stands
       in for a panel header band, so paintEvent draws the property-header gradient
       behind it. */
    QWidget     *scopeBar        = nullptr;
    BarBtn      *barCollapseBtn  = nullptr;   // leading arrow: fold the details away
    QLabel      *barLabel        = nullptr;   // "Masks" -- a click toggles the arrow
    QLabel      *barCountLabel   = nullptr;   // ": n" mask count, Global excluded
    QComboBox   *scopeCombo      = nullptr;
    /* The combo's line edit while a MASK scope is active (QComboBox owns it and deletes it
       when setEditable(false) runs for Global), and whether the user has typed into it
       since the last refill -- a refill or a popup pick sets the text too, and must not
       read back as a rename. */
    QLineEdit   *hookedEdit      = nullptr;
    bool         scopeEditPending = false;
    /* Popup drag state. dragRow is the mask row pressed in the open list (-1 = none,
       and never 0: Global does not drag); dragging turns on once the mouse has moved
       startDragDistance; dropLine is the insertion marker drawn on the list's viewport. */
    int          dragRow         = -1;
    QPoint       dragPressPos;
    bool         dragging        = false;
    int          dropGap         = -1;
    QWidget     *dropLine        = nullptr;
    BarBtn      *barAddBtn       = nullptr;   // [+] new mask
    BarBtn      *barRemoveBtn    = nullptr;   // [-] delete the active mask (masks only)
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

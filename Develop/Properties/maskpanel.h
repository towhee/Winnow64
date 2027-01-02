#ifndef MASKPANEL_H
#define MASKPANEL_H

#include <QColor>
#include <QVector>
#include <QWidget>
#include <QString>
#include <QStringList>

#include "Develop/Properties/submasklist.h"

class QHBoxLayout;
class QVBoxLayout;
class QLabel;
class QPushButton;
class QSettings;
class BarBtn;
class FinishRow;
class MaskEditor;

/*
    MaskPanel -- the active mask's editor, directly below the Edits scope bar. It is up
    whenever a mask is the active scope, not only while a submask is being built:

        | Edits  [Mask 2 v] [+] [-] [eye] [:]          |   <- the scope bar (ScopeHeader)
        | |  v Mask attributes            [■] [:]      |   <- MASK level: the whole mask
        | |    Feather   -----o-----                   |
        | |    Edge      -----o-----                   |
        | |  v Submasks: 2       [+][-][n] [eye] [:]   |   <- [+] [-] [n] add a submask
        | |    Submask   [Brush             v]         |   <- SubmaskList drop-down
        | |    Operation (o) Add ( ) Subtract ...      |   <- embedded MaskEditor: the
        | |    Feather   -----o-----                   |      open submask's settings
        | |    Finished  [Done (Return)] [Cancel (Esc)]|   <- FinishRow

    History: until 2026-10-14 a "Mask" band headed the mask-level rows and a separate
    "Submasks" band headed the list; they merged into the "Mask" band. On 2026-12-21 that
    band moved below the mask-level rows, directly above the list, and was renamed
    "Submasks": its arrow folds the submask rows and settings, not the mask-level rows.
    The same day a "Mask attributes" band went above the mask-level rows; it folds them and
    carries the overlay tint swatch. Also that day the submask rows became a drop-down
    (SubmaskList), first on the Submasks band, then as the first row under it, above
    the open submask's settings.

    The overlay's APPEARANCE (color, grayscale background) is NOT here: it describes the
    veil rather than any submask, and is edited from the tint swatch on the Mask
    attributes band (right-click). Only the palette still lives with this class -- overlayColors().

    Terms: the MASK is what the scope applies; each SUBMASK is a building block folded
    into it, in list order. The submask's SETTINGS render in the embedded MaskEditor so
    they look identical to the property tree's other rows.

    There is no commit button, because there was never anything buffered for one to
    flush: every edit -- shape drag, feather, edge, invert, brush settings -- is written
    into the submask and rendered as it is made. The only thing a commit decides is the
    combine op, and that stays changeable on the submask's row afterwards, so it is not
    a decision worth interrupting the user for. Two states remain:
      - PENDING (just picked, still settling): it exists in the model but is discarded by
        Esc or by deleting its row, and it folds itself into the mask a couple of seconds
        after the last edit (DevelopProperties::armMaskAutoCommit). Until then MW
        arbitrates the modifiers (developShortcutIntercept) and calls
        DevelopProperties::setPendingMaskOp, so the veil, the render and the on-canvas op
        chip preview what the submask will do. Return lands it early.
      - EXISTING (settled, or re-opened from the list): its edits are already real, Esc
        and Return just close it, and modifiers are inert -- the op is changed on the
        submask's own row.

    DevelopProperties owns the mask model and drives the panel.
*/
class MaskPanel : public QWidget
{
    Q_OBJECT
public:
    explicit MaskPanel(QWidget *parent = nullptr, QSettings *settings = nullptr);
    /* The settings' caption-column width (DevelopProperties::maskPanelCaptionWidth), so
       the Submask drop-down's caption lines up with Operation and the rows below. */
    void setCaptionWidth(int w);

    /* Open the panel on a NEWLY picked submask. first == true: the mask was empty, so
       there is nothing to combine with and the op modifiers are inert. */
    void beginPending(bool first);
    /* Track the op the veil is previewing (MaskOp Add/Subtract/Intersect). Ignored while
       first, where only Add is possible, and while editing a submask that has already
       landed, whose op is set on its row. */
    void setPendingOp(int op);
    /* Which of the two states above the panel is in: a submask that has already landed
       takes no op from the modifiers. */
    void setEditingExisting(bool existing);
    /* Show or hide the settings block. Hidden when no submask is selected, so
       the panel shows just the list (and the mask's overlay controls). Also hidden while
       the Submasks band is FOLDED: the settings belong to a submask in the list it folds. */
    void showAttributes(bool show);
    /* The selected tool's [?], at the right of that header row, under the submask row's
       [:] (a panel's [?] always sits under its header's rightmost button). tip is the
       button's tooltip, e.g. "Refine Brush help"; empty hides it -- tools without a page
       of their own have none. Clicking it emits toolHelpRequested. */
    void setToolHelp(const QString &tip);
    /* A line under that header in the selected tool's own words: the Segmenter's
       progress while it finds the objects, then how to use them, or why it cannot run.
       Empty text hides the row. */
    void setToolNote(const QString &text);
    /* Sky submask: the [Paint missed sky] button, first thing under the Submask row, and
       the line under it that says what it is for (or how to use it, while on). A reason
       turns the button off and takes that line's place. */
    void setSkyTool(bool on, bool painting = false, const QString &reason = QString());
    /* "Paint refine area" is on: its own Finished row, under the Mask attributes. */
    void setRefinePainting(bool on);
    /* Object submask: while strokes wait, [Build Mask (Return)] [Cancel (Esc)] is the
       Finished row, as the Replace panel's Fill / Inpaint has. The perimeter strokes wait in
       ImageView until Build Mask; the row's note says what the trace needs next. */
    void setObjectTool(bool on);
    void setObjectPending(bool pending, bool canBuild, bool hasStrokes);
    /* The embedded tree that renders the submask's settings (Size/Feather/etc.) --
       populated and wired by DevelopProperties so it edits the mask model. */
    MaskEditor *editor() const { return maskEditor; }
    /* The MASK-level settings (Feather, Edge, Halo, Refine Edge, Paint refine area,
       Opacity, Invert), rendered under the
       "Mask attributes" band, ABOVE the "Submasks" band and the submask rows -- they act on the whole mask, not on anything in the list. A second
       editor rather than rows inside `editor()`, because that one is rebuilt per selected
       submask and hides when none is. */
    MaskEditor *levelEditor() const { return maskLevelEditor; }
    /* Place the mask-overlay tint swatch on the "Mask attributes" band, beside its [:]. MW keeps
       ownership and all the behaviour; the panel only decides where it sits. */
    void setTintButton(QWidget *btn);
    /* Show the mask-level rows. Hidden when the mask has no submasks: there is no mask to
       reshape, so the controls would be no-ops with nothing to explain them. The Submasks
       BAND itself always shows -- its [+] is how the
       first submask gets made. */
    void showMaskLevel(bool show);   // also enables [-] [n]: they need a submask
    /* The mask's submasks. DevelopProperties pushes rows in and binds its signals. */
    SubmaskList *list() const { return submaskList; }
    /* THE overlay-color palette. Static because the Mask attributes band's tint swatch
       context menu offers the same colors: one list, so the two pickers cannot drift. */
    static const QVector<QColor> &overlayColors();
    /* Display names for overlayColors(), same order (a menu needs words, chips do
       not). Kept beside the palette so adding a color cannot leave a menu unlabelled. */
    static const QStringList &overlayColorNames();

signals:
    /* Submasks band [:]: put the folded mask back to Feather 0 / Edge 0 / Halo 0. The panel holds no
       model state, so DevelopProperties does the zeroing and pushes the rows back. */
    void resetMaskLevelRequested();
    /* Any [:] menu in the Develop dock offers the panel-wide "Reset all edits". */
    void resetAllEditsRequested();
    /* Submasks band [:] last item, as on every band in the dock: the submasks help page
       (Edge and Halo are documented there). */
    void helpRequested();
    /* The selected tool's [?] (setToolHelp): DevelopProperties opens that tool's page. */
    void toolHelpRequested();
    /* Submasks band [+] [-] [n] (and its [:] "Add submask"): append a submask that combines
       with the mask by op (MaskOp: Add / Subtract / Intersect). DevelopProperties pops
       the mask tools menu for it. */
    void addSubmaskRequested(int op);
    /* The Submasks band's arrow folded (true) or unfolded the list. A fold hides the
       submask rows, so DevelopProperties closes the open submask with them. */
    void maskFoldedChanged(bool folded);
    /* The cursor entered or left the panel, CHILDREN INCLUDED. DevelopProperties reads
       it as "the mask has the user's attention" and brings the coverage veil up (see
       DevelopProperties::maskVeilEngaged). */
    void hoverChanged(bool hovered);
    /* Object submask: build the traced outline. */
    void buildObjectRequested();
    /* Finished > Cancel, as Esc: drops the Object strokes since the last build, or the
       submask that has not landed. */
    void cancelRequested();
    /* Mask attributes [:] > Mask help, and the [?] while the refine area is painted. */
    void attributesHelpRequested();
    /* Sky submask: start (true) or stop painting missed sky. */
    void paintSkyRequested(bool on);
    /* Finished > Done: with the brush in hand or else the open submask, as Return. */
    void doneRequested();

protected:
    void paintEvent(QPaintEvent *) override;      // gradient behind the "Submasks" band
    bool eventFilter(QObject *watched, QEvent *event) override;   // band click=collapse
    void hideEvent(QHideEvent *e) override;                       // a Leave that never comes

private:
    /* Recompute hovered from the global cursor position and emit on a change. Driven
       from the application-wide Enter/Leave filter rather than this widget's own
       enterEvent/leaveEvent: moving onto a CHILD sends the panel a Leave, and
       SubmaskList rebuilds its rows wholesale, so there is no stable set of children to
       watch. Two comparisons on each enter/leave anywhere in the app is cheaper than
       keeping that bookkeeping correct. */
    void syncHovered();
    bool hovered = false;

    void buildUi();
    void buildMaskLevel(QVBoxLayout *outer);   // both bands + the mask-level rows
    void syncAttrVisible();                // attrShown, mask not folded
    void syncScopeRow();                   // scope line or [?] -> row shown
    void syncLevelVisible();               // levelShown, and the band's own collapse
    void syncOpButtons();                  // [-] [n] enabled + tooltip <- levelShown
    bool maskFolded() const;               // the "Submasks" band's arrow is closed
    void toggleLevelCollapsed();
    void updateLevelCollapseIcon();
    void showLevelMenu();                  // Submasks band [:]: add, show/hide all, help
    void toggleAttrCollapsed();
    void updateAttrCollapseIcon();
    void showAttrMenu();                   // Mask attributes [:]: reset, help
    QWidget *makeBand(QWidget *parent, BarBtn *&collapseBtn, QLabel *&title,
                      const QString &caption, const QString &collapseTip,
                      const QString &titleTip, QHBoxLayout *&hb);
    void syncBandFromList();               // band count + eye <- the drop-down
    static int submaskSettingsIndent();    // caption indent of the submask's settings

    MaskEditor  *maskLevelEditor = nullptr;// mask-level settings (Edge/Halo), above list
    QWidget     *levelWrap   = nullptr;    // the Submasks band's wrapper
    QWidget     *levelBand   = nullptr;    // "Mask" header row (gradient, click=collapse)
    BarBtn      *levelCollapseBtn = nullptr;
    QLabel      *levelTitle  = nullptr;
    BarBtn      *levelAddBtn  = nullptr;   // band [+]: add a submask
    BarBtn      *levelSubtractBtn  = nullptr;   // band [-]: subtract a submask
    BarBtn      *levelIntersectBtn = nullptr;   // band [n]: intersect a submask
    QLabel      *levelCountLabel = nullptr;   // ": n" after "Submasks"
    QWidget     *pickRow     = nullptr;    // "Submask [drop-down]" under the band
    QLabel      *pickLabel   = nullptr;
    QSettings   *setting     = nullptr;    // remembers the Mask attributes fold
    BarBtn      *levelEyeBtn  = nullptr;   // band eye: the selected submask
    BarBtn      *levelMenuBtn = nullptr;   // band [:]: add / show-hide all / reset / help
    QWidget     *attrBandWrap   = nullptr;    // "Mask attributes" band's wrapper
    QWidget     *attrBand    = nullptr;    // "Mask attributes" header row
    BarBtn      *attrCollapseBtn = nullptr;
    QLabel      *attrTitle   = nullptr;
    BarBtn      *attrMenuBtn = nullptr;    // [:]: reset the mask-level rows, help
    QHBoxLayout *attrBandLayout = nullptr; // so setTintButton can insert into it
    int          attrTintSlot   = -1;      // where the tint swatch goes
    bool         attrCollapsed  = false;   // the Mask attributes band is folded
    QWidget     *levelBody   = nullptr;    // maskLevelEditor's wrapper, above the band
    SubmaskList *submaskList = nullptr;    // the mask's contents, above the settings
    QWidget     *scopeRow    = nullptr;    // toolHelpBtn, right-aligned
    BarBtn      *toolHelpBtn = nullptr;    // the selected tool's [?] (setToolHelp)
    QLabel      *toolNote    = nullptr;    // the tool's state (Segmenter progress / help)
    MaskEditor  *maskEditor  = nullptr;    // tree-rendered settings of the selected one
    QWidget     *skyTool     = nullptr;    // Sky: [Paint missed sky] + its note
    QPushButton *skyBtn      = nullptr;
    QLabel      *skyNote     = nullptr;
    QWidget     *objBtns     = nullptr;    // Object: its note
    FinishRow   *buildRow    = nullptr;    // Object strokes wait: [Build Mask] [Cancel]
    QPushButton *buildBtn    = nullptr;    // ...its first button
    FinishRow   *finishRow   = nullptr;    // otherwise: [Done], and [Cancel] until it lands
    FinishRow   *refineRow   = nullptr;    // the refine area is being painted: [Done]
    void syncFinish();
    bool         objTool     = false;
    bool         skyPainting = false;
    QLabel      *objNote     = nullptr;    // what the trace needs next
    bool         objPending  = false;
    QWidget     *attrWrap    = nullptr;    // the maskEditor's wrapper (hidden when none)
    int          pendingOp  = 0;           // MaskOp the veil is currently previewing
    bool         firstMask  = true;        // only Add is possible on an empty mask
    bool         editingExisting = false;  // the open submask has already landed
    bool         attrShown  = false;       // a submask is selected (collapse aside)
    bool         levelShown = false;       // the mask has at least one submask
    /* Open by default: the band folds the submask rows and settings, so a collapsed band
       would hide most of the panel. */
    bool         levelCollapsed = false;
};

#endif // MASKPANEL_H

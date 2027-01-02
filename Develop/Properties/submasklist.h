#ifndef SUBMASKLIST_H
#define SUBMASKLIST_H

#include <QComboBox>
#include <QIcon>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QMenu;
class QTimer;

/*
    One submask as the SubmaskList shows it: everything it needs to draw a submask without
    reaching into the edit stack. Mirrors ScopeHeader::ScopeRowInfo.
*/
struct SubmaskRowInfo
{
    QString toolName;                 // "Linear Gradient", "Brush", ...
    int     op       = 0;             // MaskOp: 0 Add, 1 Subtract, 2 Intersect
    bool    enabled  = true;          // MaskComponent::enabled (show/hide)
    bool    inverted = false;         // MaskComponent::inverted
    bool    pending  = false;         // still being built (not yet committed)
    /* A Refine Brush shows its MODE, not the op: 0 Add (+), 1 Remove (-), 2 Fix Edge (no
       glyph). -1 = not a Refine Brush. Its op is only how Add / Remove are stored
       (Intersect also removes), and Fix Edge overrides the op altogether. */
    int     refineMode = -1;
};

/*
    SubmaskList -- the active mask's submasks, IN FOLD ORDER, as a NON-editable drop-down,
    the first row under MaskPanel's "Submasks" band (2026-12-21; until then a list of
    rows under the band):

        | v Submasks: 2            [+][-][n] [eye] [:] |
        |     Submask   [Brush               v]        |   <- this
        |     Operation (o) Add ( ) Subtract ...       |   <- the open submask's settings

    Picking an item opens that submask for editing (its settings show under the band, its
    handles on the canvas); with none open it shows "Choose submask". The band's arrow
    folds the drop-down and the settings, closing the open submask. Each item wears its
    op glyph (opIcon) and says "(inverted)" / "(hidden)" when it is. While the popup is
    open, the highlighted item's footprint shows on the image (hoveredChanged).

    The band's eye and [:] act on the OPEN submask through this class
    (toggleSelectedEnabled, addSelectedActions / runSelectedAction), so the band's
    buttons need no model knowledge.

    Carries NO model state beyond what setSubmasks() was handed: every control emits an
    index-based signal and DevelopProperties pushes the new list straight back. Every
    emission is DEFERRED a tick -- the handler loops back through setSubmasks().
*/
class SubmaskList : public QWidget
{
    Q_OBJECT
public:
    explicit SubmaskList(QWidget *parent = nullptr);

    /* Refill the drop-down. selected == -1 means no submask is open for editing. */
    void setSubmasks(const QVector<SubmaskRowInfo> &rows, int selected);
    int  count() const { return infos.size(); }
    int  selected() const { return selectedIndex; }   // the OPEN submask, or -1
    /* The submask the drop-down names: the open one, or -1 (the "Choose submask"
       placeholder). The band's eye and [:] act on it. */
    int  current() const { return currentIndex; }
    const SubmaskRowInfo *currentInfo() const;

    /* The band eye: show or hide the current submask. No-op with none. */
    void toggleSelectedEnabled();
    /* The band [:]: append the current submask's own actions (op, invert, move,
       duplicate, delete) to menu. Nothing with none. runSelectedAction takes
       the chosen action's data and returns false when it is not one of these. */
    void addSelectedActions(QMenu *menu);
    bool runSelectedAction(const QVariant &data);

    /* Display name of a MaskOp, shared with the on-canvas op chip's wording. */
    static QString opName(int op);
    /* The one character an op chip shows (+ / - / n). */
    static QString opGlyph(int op);
    static QString refineModeName(int mode);      // "Add" / "Remove" / "Fix Edge"
    /* The op icon: +, -, the intersect arch, or blank (kBlankIcon, a Refine Brush on Fix
       Edge -- it neither adds nor removes area). */
    static constexpr int kBlankIcon = -1;
    /* Drawn like new.png. The Submasks band's [+] [-] [n] wear it too, so the op a
       submask was added with is the glyph its item shows afterwards. */
    static QIcon opIcon(int op);
    /* Tooltip for an op CHANGE (the band menu's Add / Subtract / Intersect and the
       settings' Operation radios): what the op does, and that it changes the existing
       submask rather than adding one. */
    static QString opChangeTip(int op);

signals:
    void submaskSelected(int index);              // picked in the drop-down
    void enabledToggled(int index, bool on);      // band eye
    void opChanged(int index, int op);            // band menu
    void refineModeRequested(int index, int mode);  // Refine Brush: 0 Add 1 Remove 2 Edge
    void invertRequested(int index);
    void deleteRequested(int index);
    void moveRequested(int from, int to);
    void duplicateRequested(int index);
    void cutoutRequested(int index);              // its own shape's, to the clipboard
    /* The highlighted item in the open popup (index), or -1 when the popup closes.
       Entering is debounced (kHoverDelayMs) so sweeping down the list does not build a
       footprint per item passed; leaving is immediate, so the outcome veil comes
       straight back. */
    void hoveredChanged(int index);
    /* setSubmasks refilled the drop-down: the band refreshes its eye and count. Direct,
       not deferred -- it changes no model state. */
    void submasksChanged();

private:
    void refill();
    QString itemText(int index, const SubmaskRowInfo &r) const;
    void emitDeferred(std::function<void()> fn);
    void emitHovered(int index);

    static constexpr int kHoverDelayMs = 80;
    QComboBox *combo        = nullptr;
    QTimer    *hoverTimer     = nullptr;
    int        hoverCandidate = -1;      // item highlighted, waiting on the timer
    int        hoveredEmitted = -1;      // last index sent by hoveredChanged

    QVector<SubmaskRowInfo> infos;
    int  selectedIndex = -1;
    int  currentIndex  = -1;           // current()
};

#endif // SUBMASKLIST_H

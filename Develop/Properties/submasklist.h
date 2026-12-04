#ifndef SUBMASKLIST_H
#define SUBMASKLIST_H

#include <QIcon>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QLabel;
class QTimer;
class QVBoxLayout;
class BarBtn;

/*
    One row of the SubmaskList: everything the list needs to draw a submask without
    reaching into the edit stack. Mirrors ScopeHeader::ScopeRowInfo.
*/
struct SubmaskRowInfo
{
    QString toolName;                 // "Linear Gradient", "Brush", ...
    int     op       = 0;             // MaskOp: 0 Add, 1 Subtract, 2 Intersect
    bool    enabled  = true;          // MaskComponent::enabled (show/hide)
    bool    inverted = false;         // MaskComponent::inverted (row tooltip only)
    bool    pending  = false;         // still being built (not yet committed)
    /* A Refine Brush shows its MODE, not the op: 0 Add (+), 1 Remove (-), 2 Fix Edge (no
       glyph). -1 = not a Refine Brush. Its op is only how Add / Remove are stored
       (Intersect also removes), and Fix Edge overrides the op altogether. */
    int     refineMode = -1;
};

/*
    SubmaskList -- the submask rows inside the MaskPanel. It lists the active mask's
    submasks IN FOLD ORDER and is the one place a committed submask can be reached again:

        | v Mask                     [+] [■] [:] |   <- MaskPanel's band: [+] appends (Opt+M)
        |     Edge / Halo                         |
        |   > Linear Gradient Submask      [eye][:] |   <- first: no op button
        |   > Brush Submask             [-][eye][:] |
        |   v Luminance Range Submask   [n][eye][:] |   <- selected: editing it

    It has NO header of its own (2026-10-14): the "Submasks" band was folded into the
    Mask band, which carries its [+] and whose [:] carries Show / Hide all submasks. The
    rows' arrows sit where that band's arrow sat, in the Mask band's arrow column.

    The op button left of the eye cycles Add -> Subtract -> Intersect on each click,
    because the op used to be settable only by holding a modifier at commit time and was
    then frozen forever. The first submask has none: it has nothing to combine with. The
    eye shows/hides that submask's contribution, and the [:] menu
    carries the rest (edit, op, invert, move, duplicate, delete).

    Carries NO model state beyond what setSubmasks() was handed: every control emits an
    index-based signal and DevelopProperties pushes the new list straight back. Like
    ScopeHeader, every emission is DEFERRED a tick -- the handler loops back through
    setSubmasks(), which deletes the very row widget the click is being handled in.
*/
class SubmaskList : public QWidget
{
    Q_OBJECT
public:
    explicit SubmaskList(QWidget *parent = nullptr);

    /* Rebuild the rows. selected == -1 means no submask is open for editing. */
    void setSubmasks(const QVector<SubmaskRowInfo> &rows, int selected);
    int  count() const { return infos.size(); }
    /* Half the height a submask row lacks against a tree row (G::propertyRowHeight): the
       rows are compact, so a caption sits closer to its row's edges than a tree caption
       does. Added above the first row, and by MaskPanel below the last, so the gaps
       around the list read at the tree's divider spacing. */
    int  rowPad() const { return pad; }

    /* True while ANY submask still contributes (MaskComponent::enabled). */
    bool anyEnabled() const;
    /* Show or hide every submask's contribution: the Mask band menu's Show / Hide all
       submasks. Emitted per row as enabledToggled, deferred like every emission here. */
    void setAllEnabled(bool on);

    /* Display name of a MaskOp, shared with the on-canvas op chip's wording. */
    static QString opName(int op);
    /* The one character a row's op chip shows (+ / - / n). */
    static QString opGlyph(int op);
    static QString refineModeName(int mode);      // "Add" / "Remove" / "Fix Edge"
    /* The op button's icon: +, -, the intersect arch, or blank (kBlankIcon, a Refine
       Brush on Fix Edge -- it neither adds nor removes area). */
    static constexpr int kBlankIcon = -1;
    /* The row's op button icon: +, - or an arch for Intersect, drawn like new.png. The
       Mask band's [+] [-] [n] wear it too, so the op a submask was added with is the
       glyph its row shows afterwards. */
    static QIcon opIcon(int op);

    /* Control-group separator above the rows (G::groupSeparator*), set by MaskPanel
       while the Edge/Halo rows sit above them. Without them the rows follow the Mask
       band directly: no separator. */
    void setTopRule(bool on);

    /* The submask row under the cursor, or -1. A hover is a VIEW request: the veil
       shows that submask's own footprint while the cursor stays on its row (see
       hoveredChanged). */
    int  hoveredRow() const { return hoveredEmitted; }

signals:
    void submaskSelected(int index);              // row click: re-open it for editing
    void enabledToggled(int index, bool on);      // row eye (or setAllEnabled, per row)
    void opChanged(int index, int op);            // op button / menu
    void refineModeRequested(int index, int mode);  // Refine Brush row: 0 Add 1 Remove 2 Edge
    void invertRequested(int index);
    void deleteRequested(int index);
    void moveRequested(int from, int to);
    void duplicateRequested(int index);
    void resetAllEditsRequested();                // the panel-wide reset, every menu
    /* The cursor settled on a submask row (index), or left the rows (-1). Entering is
       debounced (kHoverDelayMs) so sweeping down the list does not build a footprint per
       row passed; leaving is immediate, so the outcome veil comes straight back. */
    void hoveredChanged(int index);

protected:
    void paintEvent(QPaintEvent *) override;      // surface + the top rule
    bool eventFilter(QObject *watched, QEvent *event) override;   // row clicks, hover
    void hideEvent(QHideEvent *e) override;       // a Leave that never arrives

private:
    void buildUi();
    void rebuild();
    QWidget *makeRow(int index, const SubmaskRowInfo &r, bool selected);
    void showRowMenu(int index);
    static void setEyeIcon(BarBtn *b, bool shown);      // eye.png / eye_off.png
    /* Fire on the next tick: the handler rebuilds these rows (see the class comment). */
    void emitDeferred(std::function<void()> fn);

    /* Recompute the hovered row from the global cursor position: rows are rebuilt
       wholesale, so the receiver of an Enter/Leave may already be gone. */
    void syncHovered();
    void emitHovered(int index);
    static constexpr int kHoverDelayMs = 80;
    QTimer *hoverTimer     = nullptr;
    int     hoverCandidate = -1;          // row under the cursor, waiting on the timer
    int     hoveredEmitted = -1;          // last index sent by hoveredChanged

    bool         topRule       = false;
    QWidget     *rowsContainer = nullptr;
    QVBoxLayout *rowsLayout    = nullptr;

    QVector<SubmaskRowInfo> infos;
    int  selectedIndex = -1;
    int  pad           = 0;               // rowPad()
};

#endif // SUBMASKLIST_H

#ifndef REPLACEPANEL_H
#define REPLACEPANEL_H

#include <QWidget>

class QLabel;
class QSlider;
class QPushButton;
class BarBtn;
class FinishRow;
class GradientHeader;

/*
    The Develop dock's replace-tool panel: the controls for the tool chosen from the
    action-row Replace menu (MW::showDevelopReplaceMenu). Sibling of TransformPanel -- a
    strip below the scopes and above the property tree (see MW::createDevelopDock), shown
    while the tool is armed and hidden when it is turned off. Its [X] turns the tool
    off, so it can always be closed. While it is up the rest of the Develop dock is
    greyed (MW::setDevelopPanelEnabled).

    The menu CHOOSES the tool; this panel shows what that tool offers. The header is
    always "Replace"; setMode swaps the body, which reads the same way down for every
    tool: title, explanation, slider(s), buttons.

        Spot / Heal / Clone                     Fill / Inpaint (Object)
        |------------------------------------|  |------------------------------------|
        | Replace                   [?][E][X]|  | Replace                   [?][E][X]|
        |------------------------------------|  |------------------------------------|
        | Spot                               |  | Fill                               |
        | Click a blemish: it is healed ...  |  | Paint over something thin or ...   |
        | Size  ------o-----------    2.4 %  |  | Make as many strokes as you need...|
        | 3 spots on this image              |  | Size  ------o-----------    2.4 %  |
        | [Copy all spots] [Paste all spots] |  | ---------------------------------- |
        | 3 spots copied. Paste adds ...     |  | [Replace (Return)] [Cancel (Esc)]  |
        | --------- [Done (Return)] -------- |  |                                    |
        |------------------------------------|  |------------------------------------|

    Fill and Inpaint accumulate strokes until Replace. Return/Enter and Esc reach the
    tool wherever the focus is (MW::developShortcutIntercept); the buttons do the same
    (replaceRequested / cancelRequested -> ImageView::commitSpotPaint /
    cancelSpotPaint). Replace is greyed until something is painted (setPendingPaint),
    then takes the focus.

    Size is every tool's brush (ImageView::spotBrushSize, diameter % of the long edge),
    on a log scale so the small sizes spots need get most of the track. The wheel and
    [ ] on the image move it too (setBrushSize keeps the slider in step).

    The Spot-only block (count, Copy, Paste once something is copied) shows for the Spot
    tool alone.

    Copy / Paste carry the Spot-tool repairs (kind "spot") from one image to every
    selected image -- sensor dust sits in the same place on every frame. The panel holds
    no spot state: DevelopProperties owns the copied spots and the image's repairs and
    pushes the counts in through setSpotCounts.
*/
class ReplacePanel : public QWidget
{
    Q_OBJECT
public:
    explicit ReplacePanel(QWidget *parent = nullptr);

    /* The tool's name and its one-line instruction (FillSpotGeom::Kind ids). Shared with
       the Replace menu so the menu tooltips and the panel never disagree. */
    static QString modeName(int mode);
    static QString modeHint(int mode);
    /* Fill and Object: the strokes accumulate until Return/Enter (or Esc) -- said in the
       panel, and appended to the Replace menu tooltip. */
    static QString paintAreaKeysHint();

    void setMode(int mode);                // the tool chosen in the Replace menu
    /* The image has repairs: without any the eye is grayed out. */
    void setHasEdits(bool on);
    void setPreviewShown(bool shown);      // sync the eye (no signal emitted)
    /* onImage = Spot-tool repairs on the current image, copied = spots held for Paste. */
    void setSpotCounts(int onImage, int copied);
    void setBrushSize(double size);        // sync the Size slider (no signal emitted)
    /* Fill / Object: a painted area waits (ImageView::spotPendingChanged). Enables
       Replace and gives it the focus. */
    void setPendingPaint(bool hasPending);

signals:
    void tipsRequested();                  // [?]
    void previewToggled(bool shown);       // eye: show (true) or hide (false) the repairs
    void closeRequested();                 // [X]: turn the spot tool off
    void copySpotsRequested();             // Copy all spots
    void pasteSpotsRequested();            // Paste all spots
    void brushSizeChanged(double size);    // Size slider moved by the user
    void replaceRequested();               // Fill / Object: replace the painted area
    void cancelRequested();                // Fill / Object: clear it (or tool off)

protected:
    /* Panel background + separator rule across the bottom edge, so stacked Develop
       panels read as distinct blocks (same as TransformPanel). */
    void paintEvent(QPaintEvent *event) override;

private:
    void buildUi();
    void updatePreviewButton();
    void updateSpotTools();
    void updateSizeLabel();
    static double sizeFromPos(int pos);
    static int    posFromSize(double size);

    GradientHeader *header   = nullptr;
    BarBtn      *tipBtn      = nullptr;
    BarBtn      *previewBtn  = nullptr;
    BarBtn      *closeBtn    = nullptr;
    QLabel      *modeLbl     = nullptr;    // tool name
    QLabel      *hintLbl     = nullptr;    // how to use it
    QSlider     *sizeSlider  = nullptr;    // brush size, log scale (sizeFromPos)
    QLabel      *sizeValLbl  = nullptr;    // "2.4 %"
    QLabel      *strokesLbl  = nullptr;    // Fill / Object: strokes accumulate
    FinishRow   *paintBtns   = nullptr;    // Fill / Object: [Replace] [Cancel]
    FinishRow   *doneRow     = nullptr;    // the others: [Done]
    QPushButton *replaceBtn  = nullptr;
    QWidget     *spotTools   = nullptr;    // Spot tool only: copy / paste block
    QLabel      *countLbl    = nullptr;    // "3 spots on this image" or why Copy is off
    QPushButton *copyBtn     = nullptr;
    QPushButton *pasteBtn    = nullptr;
    QLabel      *copiedLbl   = nullptr;    // what Paste will add

    int  currentMode  = 0;
    bool hasEdits = false;                 // see setHasEdits
    bool previewShown = true;
    int  spotsOnImage = 0;
    int  spotsCopied  = 0;
    double brushSize  = 8.0;
};

#endif // REPLACEPANEL_H

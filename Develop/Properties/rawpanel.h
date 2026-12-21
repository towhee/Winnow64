#ifndef RAWPANEL_H
#define RAWPANEL_H

#include <QWidget>
#include <QString>

class QLabel;
class QRadioButton;
class QComboBox;
class QCheckBox;
class QSettings;
class BarBtn;
class PanelEditor;

/*
    RawPanel -- the Develop dock's raw-decode strip, hoisted OUT of the property tree's
    Global "Core" rows into a self-contained panel that sits ABOVE the scope bar. Shown
    only for raw files (DevelopProperties toggles its visibility via currentIsRaw()).

        | Raw                                   |
        | Edit: (o) Raw  ( ) Embedded Preview [?]|
        | Render using [ Winnow          v ]    |   <- everything below hidden unless Raw
        | Apply Preset: [ No preset      v ]    |   <- preset merged into untouched raws
        | ------------------------------------- |
        | Profile      [ Winnow Standard v ]    |   <- this image's camera profile
        | Tone mapping [ Standard roll-off v ]  |   <- this image's view transform
        | Noise Reduction:                      |   <- Denoise block hidden on Apple
        |   Auto run [ ]   Run on this image [ ] |   <- "Run on..." only while Auto off
        |   <reason>                            |   <- only when denoise cannot run
        |   Lum   ------o------                 |   <- only once this image is
        |   Color -----------o-                 |      denoised (setDenoiseRunState)

    Like TransformPanel it carries NO model state: every control emits a signal and every
    display is pushed back in by DevelopProperties (setEditSource / setEngine /
    setDenoiseRunState / setDenoiseValues). The raw params themselves live on the Global
    scope (scope 0) of the edit stack. Signal/param contract mirrors the old Core rows so
    the existing MW wiring (useRawRequested, demosaicEngineChanged, autoRunDenoiseToggled,
    runRawDenoiseRequested, clearRawDenoiseRequested) is reused unchanged.

    PROFILE AND TONE MAPPING live here, not in Basic, because they are WHOLE-IMAGE
    settings: both are stored on the Global scope only, whichever scope is active, and
    no mask can override them. Above the scope bar that is plain without a label; inside
    Basic they read as belonging to the active mask. Both are raw-only and depend on the
    decoder chosen just above. The panel builds the two combos but does not fill them:
    their lists depend on the camera, the installed profiles and the recipe, so
    DevelopProperties reaches them through profileComboBox() / toneComboBox() to fill,
    select, and arm its hover preview.
*/
class RawPanel : public QWidget
{
    Q_OBJECT
public:
    explicit RawPanel(QWidget *parent = nullptr, QSettings *settings = nullptr);

    void setEditSource(bool raw);                 // radios + show/hide the raw block
    void setEngine(bool apple);                   // combo + show/hide the denoise block
    /* The Apple decoder versions the current image supports (newest first) and the one
       its decode used; empty / 0 before it has been decoded. */
    void setAppleVersions(const QList<int> &newestFirst, int used);
    /* denoised: a PMRID base is ready for this image -> the Lum / Color sliders SHOW
       (they only scale that base, so they are hidden until it exists). */
    void setDenoiseRunState(bool denoised);
    /* "Run on this image" shows the image's SAVED choice (EditParams::denoiseRaw == 1),
       not whether the denoise has finished -- so it does not read unticked while a
       ticked image is still denoising. Silent: no denoiseRunToggled. */
    void setRunOnImage(bool on);
    /* available == false greys the denoise group (checkbox, Auto run), hides the amounts
       and shows `reason` in its place, so a denoise that CANNOT work says so up front
       instead of accepting a click and quietly changing nothing. Sticky:
       setDenoiseRunState will not show the amounts while it is false. */
    void setDenoiseAvailable(bool available, const QString &reason = QString());
    void setAutoRun(bool on);                     // also shows/hides "Run on this image"
    /* The "Apply Preset:" list: "No preset", then `names` in the Presets panel's order, with
       `current` selected ("No preset" when empty or no longer a preset). Silent. */
    void setApplyPresets(const QStringList &names, const QString &current);
    void setDenoiseValues(int luma0to100, int chroma0to100);
    void setCaptionWidth(int w);                  // align denoise sliders to the tree
    /* Collapse state, so the panel can take part in the tree's Solo / Expand-all /
       Collapse-all behaviour: it is a peer of the Basic / Color / Effects sections
       and the Scope row. setCollapsed is programmatic (persists, no signal). */
    void setCollapsed(bool collapsed);
    bool isCollapsed() const { return collapsed; }
    /* The "Decode:" Faster / Better radios (RawRender::Quality) and the Assess checkbox
       under "Render using", shown on the Winnow engine only. Silent. */
    void setDecode(bool better, bool assess);
    /* The Profile and Tone mapping combos, filled and driven by DevelopProperties. */
    QComboBox *profileComboBox() const { return profileCombo; }
    QComboBox *toneComboBox() const { return toneCombo; }
    /* available == false hides the combo and shows `reason` (greyed) in its place, with
       the caption greyed too: a control that cannot apply says why, up front. `tip` is
       the row's tooltip (caption, combo and reason). */
    void setProfileAvailable(bool available, const QString &reason, const QString &tip);
    void setToneAvailable(bool available, const QString &reason, const QString &tip);
    /* Widen the two combos' popup lists to their longest item, so a long profile name
       is read whole in the list while the closed combo keeps to the panel's width. Call
       after refilling a combo. */
    void fitRenderingPopups();

signals:
    void tipsRequested();                         // [?]
    void collapseToggled(bool collapsed);         // USER collapsed / expanded the panel
    void editSourceChanged(bool raw);             // Raw / Embedded Preview
    void demosaicChanged(bool apple);             // Apple (true) / Winnow (false)
    void appleVersionChanged(int pin);            // an Apple entry: 0 = newest, else N
    void denoiseRunToggled(bool on);              // "Run on this image" (run / clear)
    void autoRunToggled(bool on);                 // "Auto run" checkbox
    void applyPresetChanged(const QString &name); // "Apply Preset:" preset; empty = No preset
    void denoiseLumaChanged(int value0to100);
    void denoiseChromaChanged(int value0to100);
    /* Faster (false) or Better (true) was clicked. */
    void decodeQualityChanged(bool better);
    /* The Assess checkbox was clicked. */
    void decodeAssessChanged(bool on);

protected:
    void paintEvent(QPaintEvent *) override;      // gradient behind the header band
    /* Clicking the "Raw" caption toggles collapse like the arrow. */
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildUi();
    void toggleCollapsed();                       // arrow / caption click
    void updateCollapseIcon();
    void updateRunOnImageVisible();               // hidden while Auto run is on
    void updateAmountsVisible();                  // denoiseReady && denoiseAvailable
    void rebuildEngineCombo();                    // from the three members below
    static void setRowAvailable(QLabel *caption, QComboBox *combo, QLabel *reason,
                                bool available, const QString &reasonText,
                                const QString &tip);

    QSettings    *setting      = nullptr;
    QWidget      *headerBand   = nullptr;
    BarBtn       *collapseBtn  = nullptr;
    QLabel       *titleLabel   = nullptr;
    QWidget      *body         = nullptr;         // editRow + rawBlock (collapse hides)
    BarBtn       *tipBtn       = nullptr;
    bool          collapsed    = false;
    QRadioButton *rawRadio     = nullptr;
    QRadioButton *prevRadio    = nullptr;
    QWidget      *rawBlock     = nullptr;         // Demosaic + Denoise (Embedded hides)
    QWidget      *engineBlock  = nullptr;         // the "Render using" row
    QWidget      *decodeBlock  = nullptr;         // the "Decode:" row (Winnow only)
    QRadioButton *fasterRadio  = nullptr;
    QRadioButton *betterRadio  = nullptr;
    QCheckBox    *assessCheck  = nullptr;
    QComboBox    *engineCombo  = nullptr;
    QComboBox    *presetCombo  = nullptr;         // "Apply Preset:"
    QLabel       *profileLbl   = nullptr;         // "Profile" caption
    QComboBox    *profileCombo = nullptr;         // filled by DevelopProperties
    QLabel       *profileWhy   = nullptr;         // greyed reason in place of the combo
    QLabel       *toneLbl      = nullptr;         // "Tone mapping" caption
    QComboBox    *toneCombo    = nullptr;         // filled by DevelopProperties
    QLabel       *toneWhy      = nullptr;         // greyed reason in place of the combo
    QList<int>    appleVersions;                  // this image's, newest first
    int           appleUsed    = 0;               // the version its choice picks
    bool          engineApple  = true;
    QWidget      *denoiseBlock = nullptr;         // Denoise row + sliders (Apple hides)
    QWidget      *appleBlock   = nullptr;         // "View cameras supported" (Apple only)
    QCheckBox    *denoiseCheck = nullptr;         // "Run on this image"
    QCheckBox    *autoRunCheck = nullptr;
    PanelEditor  *denoiseEditor = nullptr;        // tree-styled Lum/Color sliders
    QLabel       *denoiseNote  = nullptr;         // why the group is greyed (hidden when ok)
    bool          denoiseAvailable = true;        // false: PMRID cannot run here
    bool          denoiseReady = false;           // a PMRID base exists for this image
};

#endif // RAWPANEL_H

#ifndef PANOMERGEDLG_H
#define PANOMERGEDLG_H

#include <QAtomicInt>
#include <QDialog>
#include <QStringList>

#include "ImageMerge/panomergejob.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QThread;
class PanoPreviewView;

/*
    Tools > Merge > Panorama...: Lightroom's Panorama Merge dialog. On opening, the frames
    are analyzed on a thread (each decoded, its features found, the cameras solved), the
    stage named in the preview area. Then a preview of the merge, rebuilt on a thread at
    every change: the projection (Auto names its pick and why; one that cannot show these
    frames is disabled with the reason), Boundary Warp (0-100), Auto Crop (the crop
    shown, the outside dimmed), Fill Edges (LaMa; downloaded on first use) and Auto
    Settings (applied to the result, not the preview), the format (DNG, JPEG XL, or a
    rendered TIFF / PNG / JPEG; only the rendered three for JPEG, TIFF or PNG frames,
    whose tone curve a DNG or scene-linear JPEG XL would double -- the two are disabled
    with that reason) and a help button (Docs/panoramamergehelp.html). A
    failure is said in the preview area. Closes on Merge: the merge runs from this
    analysis in the background (MW::panoMergeFromSelection).
*/
class PanoMergeDlg : public QDialog
{
    Q_OBJECT
public:
    PanoMergeDlg(const QStringList &paths, const QString &defaultOut,
                 const PanoMerge::Settings &settings, QWidget *parent = nullptr);
    ~PanoMergeDlg() override;

    PanoMerge::Settings settings() const;
    PanoMerge::ModelPtr model() const { return analysis; }
    QString outPath() const;

private:
    void analyzed(PanoMerge::ModelPtr m, const QString &why);
    void requestPreview();
    void startPreview();
    void validate();
    void stopThreads();
    /* Enables the formats these frames can be written to (sceneData: raws, or
       scene-linear JPEG XL), each disabled one with its reason; off a disabled one, the
       choice moves to the first enabled. */
    void updateFormats(bool sceneData);

    QStringList paths;
    QString folder;
    PanoMerge::ModelPtr analysis;
    QString failure;                    // the analysis's, shown in the preview
    QString planWhy;                    // the current settings' plan's, if not ok
    QThread *analyzer = nullptr;
    QThread *previewer = nullptr;
    bool previewDirty = false;
    QAtomicInt abortFlag;

    PanoPreviewView *view;
    QComboBox *projCombo;
    QSlider *warpSlider;
    QLineEdit *warpValue;
    QCheckBox *cropChk;
    QCheckBox *fillChk;
    QCheckBox *autoChk;
    QLabel *sizeLabel;
    QLabel *framesLabel;
    QComboBox *formatCombo;
    QStringList formatNotes;            // per item: what the format keeps
    QStringList formatUnwritable;       // per item: why this build cannot write it, or ""
    QLabel *formatNote;
    QLineEdit *nameEdit;
    QLabel *reason;
    QPushButton *mergeBtn;
};

#endif // PANOMERGEDLG_H

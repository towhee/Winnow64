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
class QThread;
class PanoPreviewView;

/*
    Tools > Merge > Panorama...: Lightroom's Panorama Merge dialog. On opening, the frames
    are analyzed on a thread (each decoded, its features found, the cameras solved), the
    stage named in the preview area. Then a preview of the merge, rebuilt on a thread at
    every change: the projection (Auto names its pick and why; one that cannot show these
    frames is disabled with the reason), Auto Crop (the crop shown, the outside dimmed),
    Fill Edges (LaMa; downloaded on first use) and Auto Settings (applied to the result,
    not the preview). A failure is said in the preview area. Closes on Merge: the merge
    runs from this analysis in the background (MW::panoMergeFromSelection).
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
    QCheckBox *cropChk;
    QCheckBox *fillChk;
    QCheckBox *autoChk;
    QLabel *sizeLabel;
    QLabel *framesLabel;
    QLineEdit *nameEdit;
    QLabel *reason;
    QPushButton *mergeBtn;
};

#endif // PANOMERGEDLG_H

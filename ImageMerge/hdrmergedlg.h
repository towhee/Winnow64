#ifndef HDRMERGEDLG_H
#define HDRMERGEDLG_H

#include <QDialog>
#include <QStringList>

#include "ImageMerge/hdrmergejob.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

/*
    Tools > Image Merge > HDR...: the frames the merge will read, with what their EXIF
    says of their exposure; which frame the others are put on (Auto = the middle
    exposure); whether to align them; the format (DNG or JPEG XL) and the file to
    write. Closes on Merge: the merge runs in the background and reports in the status
    bar (MW::hdrMergeFromSelection).
*/
class HdrMergeDlg : public QDialog
{
    Q_OBJECT
public:
    struct Frame {
        QString path;
        QString exposure;       // "1/100 s  f/8  ISO 100"
        double ev = 0.0;        // log2 EXIF exposure, for the relative column
        bool hasEv = false;
    };
    HdrMergeDlg(const QList<Frame> &frames, const QString &defaultOut, bool align,
                HdrMergeJob::Format format, QWidget *parent = nullptr);

    int reference() const;          // -1 = Auto
    bool align() const;
    HdrMergeJob::Format format() const;
    QString outPath() const;    // with the format's extension

private:
    void validate();
    QList<Frame> frames;
    QString folder;
    QComboBox *refCombo;
    QCheckBox *alignChk;
    QComboBox *formatCombo;
    QLineEdit *nameEdit;
    QLabel *reason;
    QPushButton *mergeBtn;
};

#endif // HDRMERGEDLG_H

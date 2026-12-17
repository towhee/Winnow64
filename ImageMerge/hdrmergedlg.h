#ifndef HDRMERGEDLG_H
#define HDRMERGEDLG_H

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

/*
    Tools > Image Merge > HDR...: the frames the merge will read, with what their EXIF
    says of their exposure; which frame the others are put on (Auto = the middle
    exposure); whether to align them; the file to write. Closes on Merge: the merge runs
    in the background and reports in the status bar (MW::hdrMergeFromSelection).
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
                QWidget *parent = nullptr);

    int reference() const;          // -1 = Auto
    bool align() const;
    QString outPath() const;

private:
    void validate();
    QList<Frame> frames;
    QString folder;
    QComboBox *refCombo;
    QCheckBox *alignChk;
    QLineEdit *nameEdit;
    QLabel *reason;
    QPushButton *mergeBtn;
};

#endif // HDRMERGEDLG_H

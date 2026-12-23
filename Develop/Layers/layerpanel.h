#ifndef LAYERPANEL_H
#define LAYERPANEL_H

#include <QColor>
#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

class BarBtn;
class ColorSwatch;
class PanelEditor;
class QColorDialog;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

/*
    THE SELECTED PIXEL LAYER'S SETTINGS, under the layers bar, where a mask has its
    submasks:

        Source    [ heron_0412.NEF             ] [?]
        [ Move ] [ Eraser ] [ Paint ] [ Blur ]
        The first stroke makes a new layer above "Base".     (when it will)
        Color     [ color ]              (while Paint is on)
        Recent    [][][][][][][][]
        Amount                           (while Blur is on)
        Size / Feather / Flow            (while the eraser, Paint or Blur is on)
        X      [ 1840 px ]    Y         [ 960 px ]
        Scale  [ 100.0 % ]    Rotation  [ 0.0 deg ]
        Opacity   ------------------o  100
        a picture of everything under it (a baked layer)
        why its pixels cannot be drawn   (when they cannot)

    A paint layer has no Source, and the [?] is then beside the tools. The adjustment
    sections below the panel are the layer's own, as they are a mask's.

    It holds no recipe: DevelopProperties pushes a State and gets every edit back as a
    signal, as MaskPanel and ReplacePanel work.

    WITH PAINT IN HAND it is up whatever layer is selected, because the first stroke makes
    a layer where there is none to paint on. Of a photo or a mask it then has nothing to
    show but the tools (State::isLayer false), above the mask's own panel. X and Y are the
    top left corner of the upright box around the layer, in photo pixels
    (LayerTransform::bounds).
*/
class LayerPanel : public QWidget
{
    Q_OBJECT
public:
    enum Field { X, Y, Scale, Rotation };

    struct State {
        bool    isLayer = true;         // a pixel layer is selected
        bool    isPaint = false;        // ...with nothing but paint on it
        bool    paintsHere = true;      // paint goes on it, not on a new one above
        bool    blursHere = true;       // Blur softens it, not the photo with a mask
        bool    blursMore = false;      // ...a mask that is there: the selected one
        QString name;                   // of what is selected
        QString source;
        double  x = 0, y = 0;           // photo px
        double  scale = 100.0;          // % of the photo's pixels
        double  rotation = 0.0;         // degrees clockwise
        int     opacity = 100;
        bool    shown = true;           // the layer's eye
        int     tool = 0;               // LayerTool::Mode
        QString problem;                // why its pixels cannot be drawn; empty = fine
        QString baked;                  // a baked layer: whether it is up to date
    };

    explicit LayerPanel(QWidget *parent = nullptr);

    void setState(const State &state);
    /* The brush in hand; size is a percentage of the photo's long edge. Silent. */
    void setBrush(double size, double feather, double flow);
    void setBlur(double amount);        // Blur's Amount, 0 to 100. Silent.
    /* The paint, and the colors last painted with, latest first. Silent. */
    void setPaint(const QColor &color, const QVector<QColor> &recent);
    static constexpr int kRecentColors = 8;
    void setCaptionWidth(int w);        // line the sliders up with the tree below

    /* A text button on this dock's panels. min-width 0: the application's 100 px minimum
       would set the dock's width (widgetcss.cpp). */
    static QString buttonCss();

signals:
    void sourceEdited(const QString &source);
    void fieldEdited(int field, double value);
    void opacityEdited(int percent);
    void toolRequested(int mode);       // LayerTool::Mode; Off = put it down
    void brushEdited(double size, double feather, double flow);
    void colorEdited(const QColor &color);
    void blurEdited(double amount);
    void helpRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QDoubleSpinBox *makeField(Field field, double min, double max, int decimals,
                              const QString &suffix, const QString &tip);
    void chooseColor();

    QWidget        *sourceRow   = nullptr;
    QLineEdit      *sourceEdit  = nullptr;
    BarBtn         *toolsHelp   = nullptr;
    QPushButton    *moveBtn     = nullptr;
    QPushButton    *eraserBtn   = nullptr;
    QPushButton    *paintBtn    = nullptr;
    QPushButton    *blurBtn     = nullptr;
    QLabel         *newLayerLbl = nullptr;
    QWidget        *place       = nullptr;      // X, Y, Scale, Rotation
    QWidget        *paintRows   = nullptr;
    ColorSwatch    *colorBtn    = nullptr;
    QLabel         *recentLbl   = nullptr;
    ColorSwatch    *recentBtns[kRecentColors] = {};
    QPointer<QColorDialog> colorDlg;
    QDoubleSpinBox *fields[4]   = {};
    PanelEditor    *opacityRow  = nullptr;
    PanelEditor    *blurRows    = nullptr;
    PanelEditor    *brushRows   = nullptr;
    QLabel         *bakedLbl    = nullptr;
    QLabel         *problemLbl  = nullptr;
    int             tool        = 0;
    bool            populating  = false;
};

#endif // LAYERPANEL_H

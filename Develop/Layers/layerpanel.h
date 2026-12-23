#ifndef LAYERPANEL_H
#define LAYERPANEL_H

#include <QWidget>
#include <QString>

class BarBtn;
class PanelEditor;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

/*
    THE SELECTED PIXEL LAYER'S SETTINGS, under the layers bar, where a mask has its
    submasks:

        Source    [ heron_0412.NEF             ] [?]
        [ Move ] [ Eraser ]               [ Bake ]
        X      [ 1840 px ]    Y         [ 960 px ]
        Scale  [ 100.0 % ]    Rotation  [ 0.0 deg ]
        Opacity   ------------------o  100
        Size / Feather / Flow            (while the eraser is on)
        a picture of everything under it (a baked layer)
        why its pixels cannot be drawn   (when they cannot)

    The adjustment sections below it are the layer's own, as they are a mask's.

    It holds no recipe: DevelopProperties pushes a State and gets every edit back as a
    signal, as MaskPanel and ReplacePanel work. X and Y are the top left corner of the
    upright box around the layer, in photo pixels (LayerTransform::bounds).
*/
class LayerPanel : public QWidget
{
    Q_OBJECT
public:
    enum Field { X, Y, Scale, Rotation };

    struct State {
        QString source;
        double  x = 0, y = 0;           // photo px
        double  scale = 100.0;          // % of the photo's pixels
        double  rotation = 0.0;         // degrees clockwise
        int     opacity = 100;
        bool    shown = true;           // the layer's eye
        int     tool = 0;               // LayerTool::Mode
        int     strokes = 0;            // eraser strokes not baked yet
        bool    baking = false;
        QString problem;                // why its pixels cannot be drawn; empty = fine
        QString baked;                  // a baked layer: whether it is up to date
    };

    explicit LayerPanel(QWidget *parent = nullptr);

    void setState(const State &state);
    /* The eraser's settings; size is a percentage of the photo's long edge. Silent. */
    void setBrush(double size, double feather, double flow);
    void setCaptionWidth(int w);        // line the sliders up with the tree below

    /* A text button on this dock's panels. min-width 0: the application's 100 px minimum
       would set the dock's width (widgetcss.cpp). */
    static QString buttonCss();

signals:
    void sourceEdited(const QString &source);
    void fieldEdited(int field, double value);
    void opacityEdited(int percent);
    void toolRequested(int mode);       // LayerTool::Mode; Off = put it down
    void bakeRequested();
    void brushEdited(double size, double feather, double flow);
    void helpRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QDoubleSpinBox *makeField(Field field, double min, double max, int decimals,
                              const QString &suffix, const QString &tip);

    QLineEdit      *sourceEdit  = nullptr;
    QPushButton    *moveBtn     = nullptr;
    QPushButton    *eraserBtn   = nullptr;
    QPushButton    *bakeBtn     = nullptr;
    QDoubleSpinBox *fields[4]   = {};
    PanelEditor    *opacityRow  = nullptr;
    PanelEditor    *eraserRows  = nullptr;
    QLabel         *bakedLbl    = nullptr;
    QLabel         *problemLbl  = nullptr;
    int             tool        = 0;
    bool            populating  = false;
};

#endif // LAYERPANEL_H

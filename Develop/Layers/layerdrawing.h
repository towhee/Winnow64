#ifndef LAYERDRAWING_H
#define LAYERDRAWING_H

#include <QPointF>
#include <QRectF>
#include <QRgb>
#include <QString>
#include <QTransform>
#include <memory>
#include <utility>
#include <vector>

/*
    TEXT AND SHAPES: what a layer holds that was neither pasted nor painted
    (PixelContent::drawing). "Text and Shapes" under "Layers in Develop" in
    notes/Documentation.md. Qt only, no widgets, so tst_layers can pin it.

    ONE LAYER, ONE DRAWING: a block of text, a rectangle, an ellipse or a line.

    IT IS NEVER PIXELS. The recipe says what it is, and it is drawn afresh for each render
    at that render's own size, so it is as sharp at 400 % as at 100 %.

    THE LETTERS' OUTLINES ARE IN THE RECIPE beside the words (MakeLetters). Rendering then
    needs no font: a photo looks the same on a computer that does not have it, an export
    from the command line needs none, and no font is touched on a render thread. The words
    can only be set again where the font is.

    THE UNIT is the layer's LONG EDGE, for positions and sizes alike, from the layer's top
    left: one scale both ways, so a circle is round and a corner is square. (The strokes
    on a layer use its width and its height.)

    IN THE RECIPE, as JSON, colors being #rrggbb in sRGB, shown as picked:

        {"type": "text", "text", "font", "style", "size": (of the em), "at": [x,y],
         "align": "left" | "center" | "right", "leading": (% of the size, line to line),
         "spacing": (% of the size, added between letters), "fill", "letters": (outlines)}
        {"type": "rect" | "ellipse", "box": [x0,y0,x1,y1], "corner": (0 to 100), "fill"}
        {"type": "line", "from": [x,y], "to": [x,y], "heads": 0 | 1 | 2}

    and on each, when it has one, "outline" (a color) and "width". No "fill" = not filled.
    A shadow is "shadow" (its strength, 0 to 100), "softness" (the sigma of a Gaussian)
    and "distance"; no "shadow" = none.
    A type this build does not know is kept in the recipe, and the panel says why it is
    not drawn.
*/
namespace LayerDrawing {

enum class Kind { None, Text, Rect, Ellipse, Line };
enum class Align { Left, Center, Right };

/* A closed outline, as plain points. NOT a QPainterPath: that works things out on first
   use behind a const face, so two threads may not even draw the same one. */
struct Outline {
    enum Op : quint8 { Move, Line, Curve };     // of 1, 1 and 3 points
    std::vector<quint8>  ops;
    std::vector<QPointF> pts;
    QRectF box;
    bool isEmpty() const { return ops.empty(); }
};

/* A text's letters, in ems from Drawing::at, y down: each different one once, and where
   each goes. */
struct Letters {
    struct At { int shape = 0; QPointF pos; };
    std::vector<Outline> shapes;
    std::vector<At>      places;
    QRectF               box;                   // round all of them
};

struct Drawing {
    Kind   kind = Kind::None;
    bool   filled = true;                       // text always is; a line never
    QRgb   fill = 0xffffffff;
    /* Text has its outline outside the letters, so none is made thinner by it. A shape
       has it centered on its edge, and a line is nothing else: its color and width. */
    bool   outlined = false;
    QRgb   outline = 0xff000000;
    double width = 0.002;

    /* A soft black copy of all that is drawn, under it and down to the right AS THE PHOTO
       IS SHOWN, however the drawing is turned: the light is always the same. */
    bool   shaded = false;
    double strength = 50.0;                     // 0 to 100
    double softness = 0.003, distance = 0.003;

    QRectF box;                                 // Rect, Ellipse
    double corner = 0.0;                        // Rect: 100 = as round as it gets

    QPointF from, to;                           // Line
    int     heads = 0;                          // arrowheads: 1 = at `to`, 2 = both ends

    QString text;                               // Text; lines end with \n
    QString font, style;                        // a family, and its "Medium Italic"
    double  size = 0.05;
    QPointF at;                                 // the first line's baseline, where the
                                                // lines are aligned
    Align   align = Align::Left;
    double  leading = 120.0, spacing = 0.0;
    Letters letters;
};

/* ---- In the recipe ---- */

QString ToJson(const Drawing &d);
/* False with *err, a sentence for the user, when it is not a drawing this build can
   draw. */
bool FromJson(const QString &json, Drawing &d, QString *err = nullptr);
/* The same, remembered: a render, the handles and the panel all ask, over and over. */
std::shared_ptr<const Drawing> Read(const QString &json, QString *err = nullptr);

/* ---- The letters ---- */

bool HasFont(const Drawing &d);
/*
    Set the text: work out its letters from the font. On the GUI thread. False, and the
    letters stay as they were, when the font is not on this computer.

    leftOut counts what has no outline and cannot be drawn: emoji, which most fonts keep
    as small pictures.
*/
bool MakeLetters(Drawing &d, int *leftOut = nullptr);

/* The most a text may hold; MakeLetters also refuses what is too large to draw. */
constexpr qsizetype kMostText = 20000;

/* A family's own name for a style like the one wanted: the same, or its plain one. */
QString StyleFor(const QString &family, const QString &wanted);
/* A family every new text can start in: the first there is of a few plain ones. */
QString FirstFamily();

/*
    WHERE A CARET CAN STAND in a text, laid out as MakeLetters lays it out and in the same
    units (ems from Drawing::at, y down). Positions count the text's own characters, as
    QTextCursor does. Empty without the font. On the GUI thread.
*/
struct Carets {
    struct Row {
        int    first = 0;                       // position of its first character
        double y = 0.0;                         // its baseline
        std::vector<double> x;                  // before each character, and at the end
        std::vector<char>   stop;               // may it stand there? Not inside an e with
                                                // an accent typed as two characters
        std::vector<std::pair<double, double>> cell;    // what each covers, left to right
        int last() const { return first + int(cell.size()); }
        double left() const;                    // of everything on it
        double right() const;
    };
    std::vector<Row> rows;
    double up = 0.0, down = 0.0;                // a row's height above and below baseline
    bool isEmpty() const { return rows.empty(); }

    const Row *rowOf(int position) const;       // null when there is none
    double xOf(int position) const;
    int    nearest(QPointF at) const;           // the position nearest to a point; -1
    QRectF box() const;                         // round the rows, as high as they stand
};
Carets CaretsOf(const Drawing &d);

/* ---- Drawing ---- */

/* Everything it covers, its outline too, but not its shadow: that is only how it looks,
   and the handles go round the thing itself. */
QRectF Bounds(const Drawing &d);

/* Lay it on premultiplied RGBA of 16 bits, w x h, in the layers' own encoding
   (PixelLayer). toRaster takes the drawing's units to those pixels. */
void Draw(quint16 *px, int w, int h, const Drawing &d, const QTransform &toRaster);
/* Only how much of each pixel it covers, one number a pixel: what its shadow is made of
   (PixelLayer). */
void Cover(quint16 *plane, int w, int h, const Drawing &d, const QTransform &toRaster);

} // namespace LayerDrawing

#endif // LAYERDRAWING_H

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

    A LAYER HAS ANY NUMBER OF THEM (Items), each a block of text, a rectangle, an ellipse
    or a line, turned as it likes and laid over those before it.

    IT IS NEVER PIXELS. The recipe says what it is, and it is drawn afresh for each render
    at that render's own size, so it is as sharp at 400 % as at 100 %.

    THE LETTERS' OUTLINES ARE IN THE RECIPE beside the words (MakeLetters). Rendering then
    needs no font: a photo looks the same on a computer that does not have it, an export
    from the command line needs none, and no font is touched on a render thread. The words
    can only be set again where the font is.

    THE UNIT is the layer's LONG EDGE, for positions and sizes alike, from the layer's top
    left: one scale both ways, so a circle is round and a corner is square. (The strokes
    on a layer use its width and its height.)

    IN THE RECIPE, as JSON, the one at the bottom first:

        {"items": [ ... ]}

    and each of those, colors being #rrggbb in sRGB, shown as picked:

        {"type": "text", "text", "font", "style", "size": (of the em), "at": [x,y],
         "align": "left" | "center" | "right", "leading": (% of the size, line to line),
         "spacing": (% of the size, added between letters), "fill", "letters": (outlines)}
        {"type": "rect" | "ellipse", "box": [x0,y0,x1,y1], "corner": (0 to 100), "fill"}
        {"type": "line", "from": [x,y], "to": [x,y], "heads": 0 | 1 | 2,
         "bend": [x,y] (where its middle is; absent = straight)}

    and on each, when it has one, "outline" (a color) and "width". No "fill" = not filled.
    A shadow is "shadow" (its strength, 0 to 100), "softness" (the sigma of a Gaussian)
    and "distance"; no "shadow" = none. "turn" is how far it is turned on the layer, in
    degrees clockwise (PlaceOf); absent = upright.
    One that this build cannot read, its type being unknown or its numbers damaged, is
    kept in the recipe as it is, and the panel says why it is not drawn. The rest are.

    A single one by itself, without the list round it, is a list of one: that is how it
    was written before there could be several.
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
    QPointF bend;                               // see Bow; null = straight

    QString text;                               // Text; lines end with \n
    QString font, style;                        // a family, and its "Medium Italic"
    double  size = 0.05;
    QPointF at;                                 // the first line's baseline, where the
                                                // lines are aligned
    Align   align = Align::Left;
    double  leading = 120.0, spacing = 0.0;
    Letters letters;
};

/*
    THE WAY A BENT LINE RUNS: a curve (a quadratic Bezier) from end to end through its
    middle, the point that is dragged to bend it. That may be anywhere: off to one side
    the curve is even, and nearer to an end it turns more sharply there.

    Drawing::bend is where the middle is, from the point half way between the ends: x
    along the way from `from` to `to` and y to the right of it, in lengths of that way.
    So a line keeps its form when it is scaled or an end is dragged.
*/
struct Bow {
    QPointF from, pull, to;                     // pull = the Bezier's middle point, which
                                                // is not on the curve
    explicit Bow(const Drawing &d);
    QPointF at(double t) const;                 // 0 = from, 0.5 = the middle, 1 = to
    QPointF way(double t) const;                // which way it goes there, of any length
    double  away(QPointF p) const;              // how far a point is from it
    double  length() const;
    double  turn() const;                       // from end to end, in radians, -pi to pi
};
/* As far off as the middle may be, each way. */
constexpr double kMostBend = 8.0;
/* The middle of a line, on it. */
QPointF MiddleOf(const Drawing &d);

/* ---- In the recipe ---- */

/* One of them; turn = Item::turn. */
QString ToJson(const Drawing &d, double turn = 0.0);
/* False with *err, a sentence for the user, when it is not a drawing this build can
   draw. */
bool FromJson(const QString &json, Drawing &d, QString *err = nullptr);
/* The same, remembered: a render, the handles and the panel all ask, over and over. */
std::shared_ptr<const Drawing> Read(const QString &json, QString *err = nullptr);

/* ---- Several on a layer ---- */

struct Item {
    QString json;                               // as the recipe has it
    std::shared_ptr<const Drawing> drawing;     // null = this build cannot read it
    double  turn = 0.0;                         // degrees clockwise, on the layer
};
using Items = std::vector<Item>;                // the one at the bottom first

/* The most a layer may have. ReadItems also refuses more than can be drawn in a time
   anyone would wait. */
constexpr int kMostItems = 200;

/*
    What is on a layer (PixelContent::drawing), remembered as Read's are. Null when
    nothing of it can be drawn. *err says why that is, or that some of it cannot be and
    why; empty when all is well.
*/
std::shared_ptr<const Items> ReadItems(const QString &json, QString *err = nullptr);
/* Is it a layer of text, and not of shapes? By the first one that can be read. */
bool HasText(const QString &json);
/* The recipe's text for them. Each goes in as its own json says, so changing one leaves
   the others exactly as they were, those that could not be read among them. */
QString ToJson(const Items &items);

/* The point of a drawing it is turned about, which stays where it is when it is sized
   about its middle, or typed on. */
QPointF PivotOf(const Drawing &d);
/* From the drawing's own coordinates to its layer's: turned about that point. */
QTransform PlaceOf(const Item &item);

/* ---- The letters ---- */

bool HasFont(const Drawing &d);
/* Are there two lines or more to align with each other? Blank ones do not count: there
   is nothing in them to see move. */
bool HasLines(const Drawing &d);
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
/* The upright box round all of them, on their layer. */
QRectF Bounds(const Items &items);
/* The upright box round what is SEEN of it once it is put somewhere by `to`, which turns
   and scales alike both ways. Of a turned circle or a slanted bow that is less than the
   box round its turned Bounds: the corners of those have nothing in them. */
QRectF BoundsOn(const Drawing &d, const QTransform &to);

/* Lay it on premultiplied RGBA of 16 bits, w x h, in the layers' own encoding
   (PixelLayer). toRaster takes the drawing's units to those pixels. */
void Draw(quint16 *px, int w, int h, const Drawing &d, const QTransform &toRaster);
/* Only how much of each pixel it covers, one number a pixel: what its shadow is made of
   (PixelLayer). */
void Cover(quint16 *plane, int w, int h, const Drawing &d, const QTransform &toRaster);

} // namespace LayerDrawing

#endif // LAYERDRAWING_H

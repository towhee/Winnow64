#ifndef COLORSAMPLES_H
#define COLORSAMPLES_H

#include "Develop/Samples/colorsample.h"
#include <QColor>
#include <QObject>
#include <QPointer>
#include <functional>

/*
    THE LIST OF SAMPLED COLORS. The sampler puts them in; its button's menu, the
    Sample Details window and the color buttons show what is here and never keep a copy.

      points   on the current photo (ColorSample). Saved with the photo, in its sidecar's
               winnow:Samples (Develop/Samples/samplestore.h) -- not in the recipe: a
               point changes no pixel, so it must not make the photo a developed one.
      colors   without a place: read elsewhere on screen, or kept from a point. Shown for
               every photo. A KEPT one is in userdata.db (Datamodel/keptcolors.h); one
               that is not is gone when Winnow quits.
      recent   last used by a color button, latest first (QSettings).

    One signal, changed(), for all of it: the views only repaint. MW owns the object and
    does what needs the photo: reading pixels, and loading and saving the points.
    GUI thread only.
*/
class ColorSamples : public QObject
{
    Q_OBJECT
public:
    struct Color
    {
        int id = 0;
        float rgb[3] = {0.0f, 0.0f, 0.0f};
        qint64 keptId = 0;                      // its row in userdata.db, 0 = not kept
    };
    enum Kind { None, Point, Loose };

    explicit ColorSamples(QObject *parent = nullptr);
    /* MW's, for the color buttons. Null in a test that has no MW. */
    static ColorSamples *instance() { return self; }

    /* ---- Points ---- */
    const QVector<ColorSample> &points() const { return pts; }
    const ColorSample *point(int number) const;
    void setPoints(const QVector<ColorSample> &points);     // another photo's: not an edit
    /* No room for another sample of either kind. A photo saved with more, or one with
       points beside many kept colors, still shows them all. */
    bool isFull() const { return pts.size() + cols.size() >= ColorSampling::kMaxSamples; }
    int  addPoint(QPointF at, const float rgb[3]);          // its number, 0 = no room
    void movePoint(int number, QPointF at, const float rgb[3], bool done);
    void removePoint(int number);
    void clearPoints();
    void restartTrails();
    void turnPoints(int degrees);
    /* The picture changed: what each point shows now. read says false when the point is
       not on the picture. */
    void reread(const std::function<bool(QPointF at, float rgb[3])> &read);
    /* Changed since setPoints / the last save. */
    bool isDirty() const { return dirty; }
    void setSaved() { dirty = false; }

    /* ---- Colors ---- */
    const QVector<Color> &colors() const { return cols; }
    const Color *color(int id) const;
    int  addColor(const float rgb[3], bool keep);           // its id, 0 = no room
    bool keepColor(int id);                                 // false: lastError()
    bool removeColor(int id);
    QString lastError() const { return error; }

    const QVector<QColor> &recent() const { return used; }
    void noteUsed(const QColor &color);
    static constexpr int kRecent = 10;

    /* ---- Which one is lit, everywhere ---- */
    void select(Kind kind, int id);
    Kind selectedKind() const { return selKind; }
    int  selectedId() const { return selId; }
    bool selectedColor(float rgb[3], QString *name = nullptr) const;

    QString tableText() const;                              // every sample, for Copy All
    static QColor toColor(const float rgb[3]);

    /* ---- One color, for a color button ---- */
    /* The next click on the photo, or on a sample in the menu or the window, goes to
       take, and leaves no point. A new request, or cancelPick, drops the one waiting.
       name says what it is for ("Text Color"). */
    void requestPick(QObject *owner, const std::function<void(QColor)> &take,
                     const QString &name = QString());
    QString pickName() const { return pickFor; }
    bool pickWaiting() const { return bool(pickTake); }
    void finishPick(const float rgb[3]);
    void cancelPick();

signals:
    void changed();
    void pickRequested();                                   // MW: take up the sampler
    void pickEnded();                                       // MW: and put it down

private:
    static ColorSamples *self;

    QVector<ColorSample> pts;
    QVector<Color> cols;
    QVector<QColor> used;
    bool dirty = false;
    int nextId = 1;
    Kind selKind = None;
    int selId = 0;
    QString error;
    std::function<void(QColor)> pickTake;
    QPointer<QObject> pickOwner;
    QString pickFor;
};

#endif // COLORSAMPLES_H

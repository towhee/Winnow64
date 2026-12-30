#ifndef ANALYZEWHEEL_H
#define ANALYZEWHEEL_H

#include "Develop/Properties/huesatwheel.h"

/*
    AnalyzeWheel -- the photo's sampled colors on the hue/saturation disc that the Color
    panel's Tone page and the Color Range mask use, so a color sits in the same place on
    all of them. It shows ColorSamples and edits nothing.

      numbered dot   a point on the photo, where its color is NOW. A line runs to it from
                     the ring where it was when it was placed.
      small dot      a color without a place.
      hollow dot     a color so dark that its hue and saturation are mostly noise.

    A click lights the sample, here, in the Samples band and on the photo.
*/
class AnalyzeWheel : public HueSatWheel
{
    Q_OBJECT
public:
    explicit AnalyzeWheel(QWidget *parent = nullptr);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    QPointF placeOf(const float rgb[3]) const;
};

#endif // ANALYZEWHEEL_H

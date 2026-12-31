#ifndef SCREENSAMPLER_H
#define SCREENSAMPLER_H

#include <QColor>
#include <QCursor>
#include <QImage>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRegion>

class QTimer;
class SamplerOverlay;
class SamplerLoupe;

/*
    THE SCREEN HALF OF THE COLOR SAMPLER -- a 5x5 color average from ANYWHERE on screen
    that is not Winnow. (On the photo, ImageView::beginColorSample does the sampling.)

    WHAT IT IS FOR: a color out of another app -- a web page, a brand guide -- and
    comparing renders: sample a spot in Lightroom's window, then the same spot in
    Winnow's, and both are in the Samples list.

    HOW IT AIMS. A click on another app's window would go to that app, so while armed a
    near-invisible overlay (alpha 1/255 -- macOS passes clicks through fully transparent
    pixels) covers every screen and takes the clicks, and a magnifier follows the cursor
    showing the pixels around it with the 5x5 block outlined. The overlay tints what it
    covers by at most one level, so the FINAL sample is taken with overlay and magnifier
    hidden; the live preview tolerates it.

    THE HOLE. The sampler stays armed while the user works, so the overlay is cut away
    over every window of Winnow (setMask: no paint, no mouse there, on all three
    platforms). The photo, the sliders and the menus are as live as ever. On macOS the
    parts of Winnow that another app's window covers are not cut away, so they sample
    too; elsewhere a click there goes to that app.

    WHAT IT READS: the display's own values. sampled() hands them over 0 to 1 as read;
    DisplayColor::FromDisplay makes them sRGB, which is what the list holds.

    macOS NEEDS SCREEN RECORDING PERMISSION to read other apps' windows; without it the
    system returns the wallpaper in their place, so the sampler does not arm rather than
    give wrong numbers, and the sampler button's menu and the Sample
    Details window say why. Granting it takes effect after
    Winnow restarts. Run from Qt Creator, the permission belongs to Qt Creator, which
    launched the process. Winnow's own windows can always be read (readAt). Windows and
    Linux need no permission. All grab through QScreen::grabWindow, which a Wayland
    session refuses: failed() says so.
*/
class ScreenSampler : public QObject
{
    Q_OBJECT
public:
    explicit ScreenSampler(QObject *parent = nullptr);
    ~ScreenSampler() override;

    /* False, and not armed, without permission. The cursor is the photo's own, so the
       pointer looks the same wherever a click takes a sample. */
    bool arm(const QCursor &cursor);
    void disarm();
    bool isArmed() const { return armed; }
    /* Sample one place, armed or not (an Opt/Alt click on the photo). */
    void readAt(QPoint globalPos);

    static bool havePermission();
    /* Has macOS ask, which also puts Winnow on the list in System Settings, and opens
       that list. */
    static void askPermission();

    /* The 5x5 average around globalPos (logical coordinates) as 0..255 floats, and the
       grab it came from. False when there is no screen there or the grab failed. */
    static bool sampleAt(QPoint globalPos, float rgb[3], QImage *patch = nullptr,
                         QPoint *patchCentre = nullptr);

signals:
    void sampled(float r, float g, float b);    // the display's values, 0 to 1
    void failed();
    void exitWanted();                          // Esc, Return or a right-click

private:
    friend class SamplerOverlay;
    void aim(QPoint globalPos);         // overlay: cursor moved
    void aimAtPointer();                // without waiting for the mouse to move
    void aimLeft();                     // overlay: cursor went to a window of Winnow
    void showLoupe();
    void takeSample();                  // after the overlay has gone; then re-shows it
    void cutHoles();
    static QRegion winnowOnTop();       // where Winnow's windows are to be seen

    bool armed = false;
    bool reading = false;               // overlays down for a grab
    QPoint pendingPos;
    QList<QPointer<QWidget>> overlays;  // SamplerOverlay, one per screen
    SamplerLoupe *loupe = nullptr;
    QTimer *aimTimer = nullptr;         // coalesces mouse moves into ~30 grabs/s
    QTimer *holeTimer = nullptr;        // Winnow's windows move, open and close
    QPoint aimPos;
};

#endif // SCREENSAMPLER_H

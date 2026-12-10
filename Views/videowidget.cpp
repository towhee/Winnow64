#include "videowidget.h"
#include <QMediaDevices>
#include <QAudioDevice>

#ifdef Q_OS_WIN
//=============================================================================
//  Windows: native QVideoWidget
//
//  QVideoWidget uses a QWindow to speed up painting; that window is added as a
//  child of the QVideoWidget, so drop events are not propagated to the parent.
//  An event filter listens for the drop event. The backend applies the video
//  display-matrix rotation automatically, so portrait clips play upright.
//=============================================================================

VideoWidget::VideoWidget(QWidget *parent) : QVideoWidget(parent)
{
    isDebug = false;
    if (G::isLogger || isDebug) G::log("VideoWidget::VideoWidget");
    mediaPlayer = new QMediaPlayer(this);
    audioOutput = new QAudioOutput(this);
    attachAudioWhilePlaying();
    mediaPlayer->setVideoOutput(this);
    if (QWidget *child = findChild<QWidget *>()) {
        child->installEventFilter(this);
        child->setMouseTracking(true);      // this does not work
    }
}

void VideoWidget::load(QString fPath)
{
    if (G::isLogger || isDebug) G::log("VideoWidget::load", fPath);
    mediaPlayer->setSource(fPath);
    // force reset if was hidden
    resize(size() - QSize(1,0));
    resize(size() + QSize(1,0));
}

void VideoWidget::setPosition(int ms)
{
    auto status = mediaPlayer->mediaStatus();
    if (status == QMediaPlayer::LoadedMedia    ||
        status == QMediaPlayer::BufferingMedia ||
        status == QMediaPlayer::BufferedMedia  ||
        status == QMediaPlayer::EndOfMedia)
    {
        mediaPlayer->pause();
        mediaPlayer->setPosition(ms);
        mediaPlayer->play();
    }
}

VideoWidget::PlayState VideoWidget::playOrPause()
{
    auto status = mediaPlayer->mediaStatus();
    if (status == QMediaPlayer::LoadedMedia    ||
        status == QMediaPlayer::BufferingMedia ||
        status == QMediaPlayer::BufferedMedia  ||
        status == QMediaPlayer::EndOfMedia)
    {
        return (mediaPlayer->playbackState() == QMediaPlayer::PlayingState)
                   ? Playing : Paused;
    }
    return Unavailable;
}

bool VideoWidget::eventFilter(QObject *obj, QEvent *event)
{
    if (event->type() == QEvent::Drop) {
        QDropEvent *e = static_cast<QDropEvent*>(event);
        if (e->mimeData()->hasUrls()) {
            QString fPath = e->mimeData()->urls().at(0).toLocalFile();
            emit handleDrop(fPath);
        }
    }
    return QVideoWidget::eventFilter(obj, event);
}

#else
//=============================================================================
//  macOS: manual QVideoSink + paintEvent (fixes a macOS QVideoWidget
//  orientation bug). Behaviour unchanged.
//=============================================================================

VideoWidget::VideoWidget(QWidget *parent) : QWidget{parent}
{
    isDebug = false;
    setMouseTracking(true); // This will now work natively
    setAcceptDrops(true);

    mediaPlayer = new QMediaPlayer(this);
    audioOutput = new QAudioOutput(this);
    attachAudioWhilePlaying();

    // Manually create the sink to capture frames
    QVideoSink *sink = new QVideoSink(this);
    mediaPlayer->setVideoOutput(sink);

    connect(sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
        currentFrame = frame;
        update();
    });
}

void VideoWidget::paintEvent(QPaintEvent *)
{
    if (!currentFrame.isValid()) return;

    QPainter painter(this);

    /*  QVideoFrame::toImage() applies the surface format transformation, which is
        where the FFmpeg backend puts a clip's display-matrix rotation, so a portrait
        clip already arrives upright (1080x1920 for a 1920x1080 stream).  Only the
        frame's own presentation rotation is left to apply by hand, and playback
        frames do not carry one.

        Do NOT fall back to QMediaMetaData::Orientation here.  That reports the same
        display-matrix angle toImage() has already applied, so using it rotated an
        upright portrait frame a second time and it played back sideways. */
    QImage img = currentFrame.toImage();

    int angle = 0;
    auto frameRotation = currentFrame.rotation();
    if (frameRotation == QtVideo::Rotation::Clockwise90) angle = 90;
    else if (frameRotation == QtVideo::Rotation::Clockwise180) angle = 180;
    else if (frameRotation == QtVideo::Rotation::Clockwise270) angle = 270;

    if (angle != 0) {
        QTransform tr;
        tr.rotate(angle);
        img = img.transformed(tr);
    }

    // Center and scale to fit
    QImage scaledImg = img.scaled(size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    int x = (width() - scaledImg.width()) / 2;
    int y = (height() - scaledImg.height()) / 2;

    painter.drawImage(x, y, scaledImg);
}

void VideoWidget::load(QString fPath)
{
    mediaPlayer->setSource(fPath);
}

void VideoWidget::setPosition(int ms)
{
    if (playOrPause() != Unavailable) {
        mediaPlayer->setPosition(ms);
    }
}

VideoWidget::PlayState VideoWidget::playOrPause()
{
    auto status = mediaPlayer->mediaStatus();
    if (status == QMediaPlayer::NoMedia || status == QMediaPlayer::LoadingMedia)
        return Unavailable;

    return (mediaPlayer->playbackState() == QMediaPlayer::PlayingState)
               ? Playing : Paused;
}

#endif

//=============================================================================
//  Shared
//=============================================================================

void VideoWidget::attachAudioWhilePlaying()
{
/*
    The QAudioOutput is attached to the player only while it plays.  An attached
    output holds an open audio stream even when paused or stopped, and on macOS (Qt
    6.11) an open stream crashes when its output device disconnects (Bluetooth
    headphones, device switch) in QCoreAudioSinkStream::removeDisconnectListener.
    Detaching on pause/stop/end limits the exposure to actual playback.  This covers
    every route into PlayingState, including the Windows setPosition() replay.
*/
    connect(mediaPlayer, &QMediaPlayer::playbackStateChanged, this,
            [this](QMediaPlayer::PlaybackState state) {
        if (state == QMediaPlayer::PlayingState) {
            if (mediaPlayer->audioOutput() != audioOutput)
                attachAudio();
        }
        else if (mediaPlayer->audioOutput()) {
            mediaPlayer->setAudioOutput(nullptr);
        }
    });
}

void VideoWidget::attachAudio()
{
/*
    A QAudioOutput binds to the system default output device as it was when the
    QAudioOutput was constructed, and does not follow later default changes.  The
    output is built with the widget at startup, so headphones connected afterwards
    (Bluetooth earphones) were ignored and sound kept going to the internal speaker.
    Re-read the current default each time audio is attached, i.e. on every play.
*/
    const QAudioDevice def = QMediaDevices::defaultAudioOutput();
    if (!def.isNull() && audioOutput->device() != def)
        audioOutput->setDevice(def);
    mediaPlayer->setAudioOutput(audioOutput);
}

void VideoWidget::play()
{
    /* Attach before play() so the first frames are not silent.  Attaching an audio
       output to a paused player (Qt 6.11 FFmpeg backend) drops the video frames
       already buffered: the first frame shown on play was ~4 s into the clip and
       the picture then froze until the audio clock caught up, a 3-4 s pause.  A
       seek to the current position flushes the pipeline and resyncs audio and video.
       Measured on a 24 fps MJPEG MOV: first motion 4.2 s without the seek, 45 ms
       with it. */
    if (mediaPlayer->audioOutput() != audioOutput) {
        attachAudio();
        mediaPlayer->setPosition(mediaPlayer->position());
    }
    mediaPlayer->play();
}
void VideoWidget::pause() { mediaPlayer->pause(); }
void VideoWidget::stop() { mediaPlayer->stop(); }

int VideoWidget::duration()
{
    return static_cast<int>(mediaPlayer->duration());
}

void VideoWidget::mousePressEvent(QMouseEvent *event)
{
    // ignore right click
    if (event->button() == Qt::RightButton) return;
    if (event->button() == Qt::LeftButton) emit togglePlayOrPause();
}

void VideoWidget::mouseMoveEvent(QMouseEvent *event)
{
    // You can now use event->pos() directly for your UI overlays
    Q_UNUSED(event)
}

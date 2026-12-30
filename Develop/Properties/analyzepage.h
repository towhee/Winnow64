#ifndef ANALYZEPAGE_H
#define ANALYZEPAGE_H

#include <QContextMenuEvent>
#include <QWidget>

class AnalyzeWheel;
class QPushButton;

/*
    The Color panel's Analyze page: the large wheel (AnalyzeWheel), a row of numbers for
    every sample, and Sample / Copy / Clear. A view of ColorSamples, so it is never
    "edited", and Reset and the eye have nothing to do with it.

    One widget on one row of the tree. Its height follows the number of samples:
    heightWanted says what the row must be.
*/
class AnalyzePage : public QWidget
{
    Q_OBJECT
public:
    explicit AnalyzePage(QWidget *parent = nullptr);
    int  heightFor() const;
    void setArmed(bool on);

signals:
    void heightWanted(int height);
    void samplerClicked();
    void shownChanged();                // the points on the photo follow the page

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override { event->ignore(); }
    void resizeEvent(QResizeEvent *) override { place(); }
    void showEvent(QShowEvent *) override { emit shownChanged(); }
    void hideEvent(QHideEvent *) override { emit shownChanged(); }

private:
    void refresh();
    void place();
    int  rowHeight() const;
    int  rowCount() const;
    int  tableTop() const;

    AnalyzeWheel *wheel = nullptr;
    QPushButton *sampleBtn = nullptr;
    QPushButton *copyBtn = nullptr;
    QPushButton *clearBtn = nullptr;
    int asked = 0;
};

#endif // ANALYZEPAGE_H

#ifndef PREFERENCES_H
#define PREFERENCES_H

#include <QtWidgets>
#include "propertyeditor.h"
#include "propertywidgets.h"
#include "Develop/rawrender.h"

class Preferences : public PropertyEditor
{
    Q_OBJECT
public:
    Preferences(QWidget *parent);

public slots:
    void itemChange(QModelIndex idx) override;
    void rory();

private:
    // "Cache progress bar width" row is set aside; the bar is a fixed 300 px
    static constexpr bool showProgressWidthPref = false;
    ItemInfo i;
    void addItems();
    QWidget *addSlider(ItemInfo &i);    // addItem with the Develop Exposure slider colors
    void addGeneral();
    void addModify();
    void addUserInterface();
    void addCaching();
    void addDevPreviews();
    void addCatalog();

    /* The devPreview size and cache limit are shown as words but stored as numbers. These
       two pairs are the only place the mapping lives, so a label and its value cannot
       drift apart. Quality is not among them -- it is typed in as the number itself. */
    static QString devPreviewSizeLabel(int maxEdge);
    static int devPreviewSizeValue(const QString &label);
    /* How many thumbnails to hold in memory; 0 is no limit. */
    static QString maxIconChunkLabel(int n);
    static int maxIconChunkValue(const QString &label);
    static QString devPreviewCacheLabel(qint64 bytes);
    static qint64 devPreviewCacheValue(const QString &label);
    /* "Default raw renderer"'s choices, in list order; the label is the stored text. */
    static QVector<RawRender::Choice> rawRendererChoices();
    void addSlideShow();
    void addMap();
    void addFullScreen();
    void addMetadataPanel();
    void addTableView();
    void addUtilities();
    void addGreycard();                         // isRory only
    static QStringList greycardStandardColorLabels();
    static QStringList greycardDenoiseLabels();
    static QStringList greycardDemosaicLabels();
    static QStringList greycardRemoveLabels();

    /* items we will want to modify dynamically in itemChange (returned from addItem)
       ie static_cast<LabelEditor*>(availMBMsgWidget)->setValue(availMBMsg);    */
    QWidget *availMBMsgWidget;
};

#endif // PREFERENCES_H

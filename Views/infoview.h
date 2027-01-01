

#ifndef INFOVIEW_H
#define INFOVIEW_H

#include <QtWidgets>
#include "Metadata/metadata.h"
#include "Datamodel/datamodel.h"
#include "Datamodel/buildfilters.h"
#include "Views/iconview.h"
#include "Utilities/utilities.h"
#include "Undo/undocommands.h"

class InfoDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    /*  On a field name (column 0): true when the value has been edited away from the
        image's own, which paints the name's '*' in G::darkRed (Created*). */
    static constexpr int EditedRole = Qt::UserRole + 1;
    explicit InfoDelegate(QObject *parent = nullptr);
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex  &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override;
    void setTextColor(const QColor &color);
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
private:
    QColor textColor = G::textColor;
};

class InfoView : public QTreeView
{
	Q_OBJECT

public:
    InfoView(QWidget *parent, DataModel *dm, Metadata *metadata, IconView *thumbView,
             Filters *filters, BuildFilters *buildFilters);
    void updateInfo(const int &row);
    /* Exposure as the Shutter speed / Aperture / ISO rows show it ("1/50 sec", "f/8",
       "800"); empty when the value is missing. Shared with the History dock title bar
       (MW::updateExposureSubtitle). */
    static QString shutterText(const QVariant &value);
    static QString apertureText(const QVariant &value);
    static QString isoText(const QVariant &value);
    /* The Tags header says where an edit to the current image is saved -- see the
       definition. Called by updateInfo and when the permission is toggled. */
    void updateSaveNote();
    /* updateInfo for the thumbnail view's current image -- see the definition. */
    void refreshCurrent();
    void clearInfo();
    void refreshLayout();
    void enable(bool isEnable);

    // datamodel for metadata to show or hide
    QStandardItemModel *ok;

    // root category indexes
    QModelIndex fileInfoIdx;
    QModelIndex imageInfoIdx;
    QModelIndex tagInfoIdx;
    QModelIndex statusInfoIdx;

    QAction *copyInfoAction;
    bool ignoreDataChange;

    enum categories {
        fileInfoCat,
        imageInfoCat,
        tagInfoCat,
        statusInfoCat,
        categoriesEnd
    };

    enum fileInfoRows {
        FolderRow,
        FileNameRow,
        LocationRow,
        SizeRow,
        CreatedRow,
        ModifiedRow,
        DimensionsRow,
        PreviewDimensionsRow,
        CroppedDimensionsRow,
        MegaPixelsRow,
        fileInfoRowsEnd // insert additional items before this
    };

    enum imageInfoRows {
        ModelRow,
        LensRow,
        ShutterSpeedRow,
        ApertureRow,
        ISORow,
        ExposureCompensationRow,
        FocalLengthRow,
        imageInfoRowsEnd    // insert additional items before this
    };

    enum tagInfoRows {
        TitleRow,
        CreatorRow,
        CopyrightRow,
        EmailRow,
        UrlRow,
        GPSCoordRow,
        KeywordRow,
        tagInfoRowsEnd
    };

    enum statusInfoRows {
        PositionRow,
        ZoomRow,
        SelectedRow,
        PickedRow,
        CacheRow,
        FreeMemRow,
        MonitorRow,
        statusInfoRowsEnd   // insert additional items before this
    };

signals:
    void setValDm(int dmRow, int dmCol, QVariant value, int instance, QString src,
                    int role = Qt::EditRole);
    void dataEdited();
    /* A text field ("Title*", "Creator*", ...) was edited on these files: each file's
       value before and after, for Edit > Undo (MW::applyInfoField). */
    void fieldEdited(const QString &field, const PathValues &before,
                     const PathValues &after);
    /*  A Created* edit changed at least one image's date. oldSpotKey is the image that was
        beside the current one before the edit, for the filter history's Previous when the
        grid is sorted by Created (MW::recordResortHistory). */
    void createdEdited(const QString &oldSpotKey);
    void updateFilter(BuildFilters::Category category, BuildFilters::AfterAction afterAction);
    void filterChange(QString source);
    // void addToImageCache(ImageMetadata m);
    // void setCurrentPosition(QString fPath, QString src);

public slots:
    void showOrHide();
	void showInfoViewMenu(QPoint pt);
	void copyEntry();
    void setColumn0Width();
    void howThisWorks();

private slots:
    void dataChanged(const QModelIndex &idx1, const QModelIndex&, const QVector<int> &roles) override;

protected:
    void mousePressEvent(QMouseEvent *event) override;

private:
    void setupOk();
    void updateTooltips();
    /* Where a metadata edit lands, as bits so a mixed selection can hold several. */
    enum SaveTarget { InFile = 1, WinnowSidecar = 2, SharedSidecar = 4 };
    static int saveTarget(const QString &path, bool inCloud);
    int selectionSaveTargets() const;
    void editCreated(const QString &text, const QList<int> &rows);

    InfoDelegate *infoDelegate;
    QModelIndex selectedEntry;
	QMenu *infoMenu;
	QAction *copyAction;
    DataModel *dm;
    Metadata *metadata;
    IconView *thumbView;
    Filters *filters;
    BuildFilters *buildFilters;
    QTimer *saveNoteTimer;          // coalesces selectionChanged into updateSaveNote
    QString fPath;
    QStringList editFields;

    QString srcFunction;
};

#endif // INFOVIEW_H

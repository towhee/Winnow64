#ifndef LAYERROWDELEGATE_H
#define LAYERROWDELEGATE_H

#include <QPixmap>
#include <QStyledItemDelegate>

/*
    ONE LAYER'S ROW: | thumbnail | name ............ type | eye |
                     |           | source                 |     |

    The same delegate draws the layers bar's drop-down and its always-visible list
    (ScopeHeader, the bar's arrow), so the two ways of showing the stack cannot
    drift apart. The eye is in the column of the headers' [:]. Only the list has it: in
    one-line mode the bar's own eye acts on the selected layer.

    The view's owner handles every click (eyeAt says when one is on the eye). Renaming is
    the one edit, and it goes out as renamed() rather than into the model, which only
    mirrors the recipe.
*/
class LayerRowDelegate : public QStyledItemDelegate
{
    Q_OBJECT
public:
    /* The name is Qt::DisplayRole. */
    enum Role {
        IndexRole = Qt::UserRole + 1,   // the layer's place in the stack, 0 = Base
        TypeRole,                       // "photo", "mask", "pixels"
        SourceRole,                     // where a pixel layer came from; may be empty
        ThumbRole,                      // QImage
        EnabledRole,                    // the layer's eye
        ActiveRole,                     // the layer the panel below is editing
        EyeOffReasonRole                // why the eye is grayed out; empty = it works
    };

    explicit LayerRowDelegate(bool withEye, QObject *parent = nullptr);

    int rowHeight() const;
    QSize sizeHint(const QStyleOptionViewItem &option,
                   const QModelIndex &index) const override;
    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;
    /* pos and row in the viewport's coordinates. */
    bool eyeAt(const QPoint &pos, const QRect &row) const;

    /* Over a grayed-out eye the tooltip is the reason, elsewhere the row's own. */
    bool helpEvent(QHelpEvent *event, QAbstractItemView *view,
                   const QStyleOptionViewItem &option, const QModelIndex &index) override;

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option,
                          const QModelIndex &index) const override;
    void setEditorData(QWidget *editor, const QModelIndex &index) const override;
    void setModelData(QWidget *editor, QAbstractItemModel *model,
                      const QModelIndex &index) const override;
    void updateEditorGeometry(QWidget *editor, const QStyleOptionViewItem &option,
                              const QModelIndex &index) const override;

protected:
    /* Return and Esc end a rename HERE, override and press both: QLineEdit ignores them
       after using them, and an unhandled Return changes Winnow's view. */
    bool eventFilter(QObject *editor, QEvent *event) override;

signals:
    void renamed(int layer, const QString &name) const;

private:
    int textRight(const QRect &row) const;      // where the type and source end
    QRect eyeRect(const QRect &row) const;
    QRect thumbRect(const QRect &row) const;
    QRect nameRect(const QRect &row, const QFontMetrics &fm, const QModelIndex &index) const;

    bool withEye;
    QPixmap eyeOn, eyeOff;
};

#endif // LAYERROWDELEGATE_H

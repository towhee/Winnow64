#include "Develop/Layers/layerrowdelegate.h"
#include "Main/global.h"
#include <QAbstractItemView>
#include <QHelpEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QToolTip>

namespace {
constexpr int kInset  = 8;          // each side of the row
constexpr int kEye    = 16;         // the eye, list mode only
constexpr int kThumbW = 42, kThumbH = 30;
constexpr int kGap    = 10;
}

LayerRowDelegate::LayerRowDelegate(bool withEye, QObject *parent)
    : QStyledItemDelegate(parent), withEye(withEye)
{
    if (!withEye) return;
    eyeOn = QPixmap(":/images/icon16/eye.png");
    eyeOff = QPixmap(":/images/icon16/eye_off.png");
}

int LayerRowDelegate::rowHeight() const
{
    /* Room for two lines (name, source) or the thumbnail, whichever is taller, so rows
       with and without a source are the same height. */
    QFont f;
    f.setPointSize(G::strFontSize.toInt());
    return qMax(kThumbH + 8, 2 * QFontMetrics(f).height() + 8);
}

QSize LayerRowDelegate::sizeHint(const QStyleOptionViewItem &option,
                                 const QModelIndex &index) const
{
    const QFontMetrics fm(option.font);
    const int text = qMax(fm.horizontalAdvance(index.data(Qt::DisplayRole).toString())
                              + 2 * kGap
                              + fm.horizontalAdvance(index.data(TypeRole).toString()),
                          fm.horizontalAdvance(index.data(SourceRole).toString()));
    const int right = withEye ? kGap + kEye + G::headerBtnRightInset : kInset;
    return QSize(kInset + kThumbW + kGap + text + right, rowHeight());
}

QRect LayerRowDelegate::eyeRect(const QRect &row) const
{
    return QRect(row.right() + 1 - G::headerBtnRightInset - kEye, row.center().y() - 7,
                 kEye, kEye);
}

int LayerRowDelegate::textRight(const QRect &row) const
{
    return withEye ? eyeRect(row).left() - kGap : row.right() - kInset;
}

QRect LayerRowDelegate::thumbRect(const QRect &row) const
{
    return QRect(row.left() + kInset, row.top() + (row.height() - kThumbH) / 2, kThumbW, kThumbH);
}

QRect LayerRowDelegate::nameRect(const QRect &row, const QFontMetrics &fm,
                                 const QModelIndex &index) const
{
    const int x = thumbRect(row).right() + 1 + kGap;
    const int typeW = fm.horizontalAdvance(index.data(TypeRole).toString());
    const bool twoLines = !index.data(SourceRole).toString().isEmpty();
    const int h = fm.height();
    const int y = twoLines ? row.center().y() - h + 1 : row.center().y() - h / 2;
    return QRect(x, y, textRight(row) - typeW - kGap - x, h);
}

bool LayerRowDelegate::eyeAt(const QPoint &pos, const QRect &row) const
{
    return withEye && row.contains(pos) && pos.x() >= eyeRect(row).left() - kGap / 2;
}

void LayerRowDelegate::paint(QPainter *p, const QStyleOptionViewItem &option,
                             const QModelIndex &index) const
{
    const QRect r = option.rect;
    const bool active = index.data(ActiveRole).toBool();
    const bool shown = index.data(EnabledRole).toBool();
    const bool usable = option.state & QStyle::State_Enabled;
    p->save();
    /* The list shows the layer being edited in the selection blue and the row under the
       pointer in gray, as the Folders panel does. The drop-down has only the latter, its
       popup's current row. */
    const bool selected = withEye && active;
    const bool hovered = withEye ? usable && (option.state & QStyle::State_MouseOver)
                                 : bool(option.state & QStyle::State_Selected);
    const bool lit = selected || hovered;
    if (lit) p->fillRect(r, selected && usable ? G::selectionColor
                                               : G::groupSeparatorColor);

    if (withEye) {
        const bool works = usable && index.data(EyeOffReasonRole).toString().isEmpty();
        p->setOpacity(works ? G::iconOpacity : G::iconOpacity * 0.5);
        p->drawPixmap(eyeRect(r), shown ? eyeOn : eyeOff);
    }

    /* The thumbnail, fitted, on a checkerboard where it is transparent. A hidden layer's
       is dimmed with its name. */
    p->setOpacity(shown && usable ? 1.0 : 0.4);
    const QRect box = thumbRect(r);
    const QImage thumb = index.data(ThumbRole).value<QImage>();
    p->fillRect(box, QColor(52, 52, 52));
    if (!thumb.isNull()) {
        const QSize s = thumb.size().scaled(box.size(), Qt::KeepAspectRatio);
        const QRect at(box.left() + (box.width() - s.width()) / 2,
                       box.top() + (box.height() - s.height()) / 2, s.width(), s.height());
        if (thumb.hasAlphaChannel()) {
            constexpr int c = 5;
            for (int y = 0; y < at.height(); y += c)
                for (int x = 0; x < at.width(); x += c)
                    p->fillRect(QRect(at.left() + x, at.top() + y, c, c) & at,
                                ((x + y) / c) & 1 ? QColor(150, 150, 150)
                                                  : QColor(105, 105, 105));
        }
        p->setRenderHint(QPainter::SmoothPixmapTransform, true);
        p->drawImage(at, thumb);
    }
    p->setPen(QColor(90, 90, 90));
    p->setBrush(Qt::NoBrush);
    p->drawRect(box.adjusted(0, 0, -1, -1));

    /* Name (yellow for the layer being edited, as in the closed bar), type, source. */
    p->setFont(option.font);
    const QFontMetrics fm(option.font);
    const QRect nr = nameRect(r, fm, index);
    p->setPen(!usable ? G::disabledColor : active ? G::attentionColor : G::textColor);
    p->drawText(nr, Qt::AlignLeft | Qt::AlignVCenter,
                fm.elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                              nr.width()));
    /* G::disabledColor is only 10 shades from the gray fill, too close to read. */
    p->setPen(lit && usable ? G::textColor : G::disabledColor);
    p->drawText(QRect(nr.right(), nr.top(), textRight(r) - nr.right(), nr.height()),
                Qt::AlignRight | Qt::AlignVCenter, index.data(TypeRole).toString());
    const QString source = index.data(SourceRole).toString();
    if (!source.isEmpty()) {
        const QRect sr(nr.left(), nr.bottom() + 1, textRight(r) - nr.left(),
                       nr.height());
        p->drawText(sr, Qt::AlignLeft | Qt::AlignVCenter,
                    fm.elidedText(source, Qt::ElideMiddle, sr.width()));
    }
    p->restore();
}

bool LayerRowDelegate::helpEvent(QHelpEvent *event, QAbstractItemView *view,
                                 const QStyleOptionViewItem &option,
                                 const QModelIndex &index)
{
    const QString why = index.data(EyeOffReasonRole).toString();
    if (event && view && event->type() == QEvent::ToolTip && !why.isEmpty()
        && eyeAt(event->pos(), option.rect)) {
        QToolTip::showText(event->globalPos(), why, view->viewport(), eyeRect(option.rect));
        return true;
    }
    return QStyledItemDelegate::helpEvent(event, view, option, index);
}

QWidget *LayerRowDelegate::createEditor(QWidget *parent, const QStyleOptionViewItem &,
                                        const QModelIndex &) const
{
    QLineEdit *e = new QLineEdit(parent);
    e->setStyleSheet("QLineEdit { padding: 0px 3px; }");
    return e;
}

bool LayerRowDelegate::eventFilter(QObject *object, QEvent *event)
{
    QWidget *editor = qobject_cast<QWidget *>(object);
    if (editor && (event->type() == QEvent::ShortcutOverride ||
                   event->type() == QEvent::KeyPress)) {
        const int k = static_cast<QKeyEvent *>(event)->key();
        if (G::isEnterKey(k) || k == Qt::Key_Escape) {
            event->accept();
            if (event->type() == QEvent::KeyPress) {
                if (k != Qt::Key_Escape) emit commitData(editor);
                emit closeEditor(editor, k == Qt::Key_Escape ? RevertModelCache : NoHint);
            }
            return true;
        }
    }
    return QStyledItemDelegate::eventFilter(object, event);
}

void LayerRowDelegate::setEditorData(QWidget *editor, const QModelIndex &index) const
{
    if (QLineEdit *e = qobject_cast<QLineEdit *>(editor)) {
        e->setText(index.data(Qt::DisplayRole).toString());
        e->selectAll();
    }
}

void LayerRowDelegate::setModelData(QWidget *editor, QAbstractItemModel *,
                                    const QModelIndex &index) const
{
    const QLineEdit *e = qobject_cast<QLineEdit *>(editor);
    if (!e) return;
    const QString name = e->text().trimmed();
    if (!name.isEmpty() && name != index.data(Qt::DisplayRole).toString())
        emit renamed(index.data(IndexRole).toInt(), name);
}

void LayerRowDelegate::updateEditorGeometry(QWidget *editor,
                                            const QStyleOptionViewItem &option,
                                            const QModelIndex &index) const
{
    editor->setGeometry(nameRect(option.rect, QFontMetrics(option.font), index)
                            .adjusted(-4, -3, 0, 3));
}

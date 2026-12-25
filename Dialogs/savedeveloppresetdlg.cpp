#include "savedeveloppresetdlg.h"
#ifdef Q_OS_WIN
#include "Utilities/win.h"
#endif
#include "Utilities/msgbox.h"

/*
    See savedeveloppresetdlg.h. Builds a QTreeWidget from the supplied groups: each group
    is a top-level row; adjustment groups carry an auto-tristate parent checkbox (so
    toggling the group toggles all its leaves and the parent reflects the children) plus
    an [All] / [None] pair in column 1, while the Global settings group is a plain
    container header whose leaves are individually checkable.

    Group rows tagged ScopeRole follow the Scope combo: changing it re-checks their
    leaves from PresetScope::changed, and greys those the scope has none of. Global
    settings is per image and does not.
*/

namespace {

/* A group's check state, by the leaves that can be checked. By all of them, as Qt has it,
   a greyed one would keep the group half checked, and no click on it could clear it. */
class GroupItem : public QTreeWidgetItem
{
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    QVariant data(int column, int role) const override
    {
        if (role != Qt::CheckStateRole || column != 0 ||
            !(flags() & Qt::ItemIsUserCheckable))
            return QTreeWidgetItem::data(column, role);
        int of = 0, on = 0;
        for (int i = 0; i < childCount(); ++i) {
            if (child(i)->isDisabled()) continue;
            ++of;
            if (child(i)->checkState(0) == Qt::Checked) ++on;
        }
        return int(on == 0 ? Qt::Unchecked : on == of ? Qt::Checked
                                                      : Qt::PartiallyChecked);
    }
};

}   // namespace

SaveDevelopPresetDlg::SaveDevelopPresetDlg(const QVector<PresetGroup> &groups,
                                           const QVector<PresetScope> &scopes,
                                           int activeScope,
                                           const QStringList &existingNames,
                                           Mode mode,
                                           QWidget *parent)
    : QDialog(parent), existingNames(existingNames), scopes(scopes)
{
    const bool isCopy = (mode == Mode::CopySettings);
    setWindowTitle(isCopy ? tr("Copy Develop Settings") : tr("Create Develop Preset"));
    setModal(true);

    QVBoxLayout *lay = new QVBoxLayout(this);

    /* Preset name (none when copying) + the scope the values are captured from. */
    form = new QFormLayout;
    if (!isCopy) {
        nameEdit = new QLineEdit(this);
        nameEdit->setPlaceholderText(tr("Untitled preset"));
        form->addRow(tr("Preset name:"), nameEdit);
    }
    scopeCombo = new QComboBox(this);
    for (const PresetScope &s : scopes) scopeCombo->addItem(s.name);
    if (activeScope >= 0 && activeScope < scopes.size())
        scopeCombo->setCurrentIndex(activeScope);
    scopeCombo->setEnabled(scopes.size() > 1);
    scopeCombo->setToolTip(isCopy
        ? tr("Which scope's adjustments to copy. Pasting writes them to whatever scope "
             "is active then.")
        : tr("Which scope's adjustments to capture. Applying the preset "
             "writes them to whatever scope is active then."));
    form->addRow(tr("Scope:"), scopeCombo);
    lay->addLayout(form);

    /* Checklist. Column 1 holds each group's [All] / [None] buttons. */
    tree = new QTreeWidget(this);
    tree->setHeaderHidden(true);
    tree->setColumnCount(2);
    tree->setUniformRowHeights(true);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    lay->addWidget(tree, 1);

    /* Right-click the checklist: Expand all / Collapse all the groups. */
    connect(tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QMenu menu(this);
        QAction *expandAll   = menu.addAction(tr("Expand all"));
        QAction *collapseAll = menu.addAction(tr("Collapse all"));
        QAction *chosen = menu.exec(tree->mapToGlobal(pos));
        if      (chosen == expandAll)   tree->expandAll();
        else if (chosen == collapseAll) tree->collapseAll();
    });

    for (const PresetGroup &g : groups) {
        QTreeWidgetItem *gi = new GroupItem(tree);
        gi->setText(0, g.title);
        gi->setData(0, ScopeRole, g.checkable);   // scope groups follow the combo
        bool anyChanged = false;
        if (g.checkable) {
            gi->setFlags(gi->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
            gi->setCheckState(0, Qt::Unchecked);  // required for auto-tristate to engage
        }
        else {
            gi->setFlags(gi->flags() & ~Qt::ItemIsUserCheckable);
        }

        for (const PresetLeaf &leaf : g.leaves) {
            QTreeWidgetItem *li = new QTreeWidgetItem(gi);
            li->setText(0, leaf.label);
            if (!leaf.tip.isEmpty()) li->setToolTip(0, leaf.tip);
            li->setFlags((li->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsAutoTristate);
            li->setCheckState(0, leaf.changed ? Qt::Checked : Qt::Unchecked);
            li->setData(0, KeyRole, leaf.key);
            li->setData(0, TipRole, leaf.tip);
            li->setData(0, GroupRole, g.title);
            anyChanged = anyChanged || leaf.changed;
        }
        /* Expand Global always (a container) and any group with a changed leaf. */
        gi->setExpanded(!g.checkable || anyChanged);

        if (!g.showAllNone) continue;
        /* Per-group All / None. The global stylesheet sets QPushButton min-width to
           100px, which would force the dialog absurdly wide, so clear it here (the same
           override MaskPanel needs for its tool buttons). */
        QWidget *w = new QWidget(tree);
        w->setAttribute(Qt::WA_TranslucentBackground);
        QHBoxLayout *hb = new QHBoxLayout(w);
        hb->setContentsMargins(0, 0, 4, 0);
        hb->setSpacing(4);
        QPushButton *all  = new QPushButton(tr("All"), w);
        QPushButton *none = new QPushButton(tr("None"), w);
        for (QPushButton *b : {all, none}) {
            b->setStyleSheet("QPushButton { min-width: 0; padding: 0px 6px; }");
            b->setFocusPolicy(Qt::NoFocus);
            hb->addWidget(b);
        }
        all->setToolTip(tr("Check every %1 setting").arg(g.title));
        none->setToolTip(tr("Uncheck every %1 setting").arg(g.title));
        connect(all,  &QPushButton::clicked, this,
                [this, gi]{ setGroupChecked(gi, true); });
        connect(none, &QPushButton::clicked, this,
                [this, gi]{ setGroupChecked(gi, false); });
        tree->setItemWidget(gi, 1, w);
    }

    /* Button row: Select all / Select none left, Cancel / Save (Copy) right. */
    QHBoxLayout *btnLay = new QHBoxLayout;
    QPushButton *selAll  = new QPushButton(tr("Select all"), this);
    QPushButton *selNone = new QPushButton(tr("Select none"), this);
    QPushButton *cancel  = new QPushButton(tr("Cancel"), this);
    saveBtn = new QPushButton(isCopy ? tr("Copy") : tr("Save"), this);
    saveBtn->setDefault(true);
    btnLay->addWidget(selAll);
    btnLay->addWidget(selNone);
    btnLay->addStretch(1);
    btnLay->addWidget(cancel);
    btnLay->addWidget(saveBtn);
    lay->addLayout(btnLay);

    connect(selAll,  &QPushButton::clicked, this, [this]{ setAllChecked(true); });
    connect(selNone, &QPushButton::clicked, this, [this]{ setAllChecked(false); });
    connect(cancel,  &QPushButton::clicked, this, &QDialog::reject);
    connect(saveBtn, &QPushButton::clicked, this, &SaveDevelopPresetDlg::onAccept);
    if (nameEdit)
        connect(nameEdit, &QLineEdit::textChanged, this,
                &SaveDevelopPresetDlg::updateSaveEnabled);
    connect(scopeCombo, &QComboBox::currentIndexChanged, this,
            &SaveDevelopPresetDlg::applyScopeChanged);

    /* Checking a group checks all its leaves, those that are greyed too: not those. */
    connect(tree, &QTreeWidget::itemChanged, this, [](QTreeWidgetItem *item, int) {
        if (item->isDisabled() && item->parent() &&
            item->checkState(0) == Qt::Checked)
            item->setCheckState(0, Qt::Unchecked);
    });

    applyScopeChanged(scopeCombo->currentIndex());
    updateSaveEnabled();
    resize(460, 580);
#ifdef Q_OS_WIN
    Win::setTitleBarColor(winId(), G::backgroundColor);
#endif
}

void SaveDevelopPresetDlg::setCategories(const QStringList &categories,
                                         const QString &current)
{
    if (!nameEdit || categoryCombo) return;     // SavePreset only, once
    categoryCombo = new QComboBox(this);
    categoryCombo->addItems(categories);
    categoryCombo->insertSeparator(categoryCombo->count());
    categoryCombo->addItem(tr("New Category..."));
    const int i = categoryCombo->findText(current, Qt::MatchFixedString);
    categoryCombo->setCurrentIndex(i >= 0 ? i : 0);
    categoryPrev = categoryCombo->currentIndex();
    categoryCombo->setToolTip(tr("The Presets panel heading this preset is filed under. "
                                 "Drag presets in the panel to move them later."));
    form->insertRow(1, tr("Category:"), categoryCombo);
    connect(categoryCombo, &QComboBox::activated, this,
            &SaveDevelopPresetDlg::onCategoryActivated);
}

void SaveDevelopPresetDlg::onCategoryActivated(int index)
{
/*
    The last item is "New Category...": prompt, then insert the name above the separator
    and select it. A name that already exists just selects that category; cancelling
    puts the previous choice back.
*/
    const int newItem = categoryCombo->count() - 1;
    if (index != newItem) {
        categoryPrev = index;
        return;
    }
    bool ok = false;
    const QString name = InputBox::getText(this, tr("New category"),
        tr("Category name:"), QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) {
        categoryCombo->setCurrentIndex(categoryPrev);
        return;
    }
    int i = categoryCombo->findText(name, Qt::MatchFixedString);
    if (i < 0 || i >= newItem - 1) {
        i = newItem - 1;                        // the separator's slot
        categoryCombo->insertItem(i, name);
    }
    categoryCombo->setCurrentIndex(i);
    categoryPrev = i;
}

QString SaveDevelopPresetDlg::category() const
{
    return categoryCombo ? categoryCombo->currentText() : QString();
}

void SaveDevelopPresetDlg::setReservedNames(const QStringList &names, const QString &reason)
{
    if (!nameEdit) return;                      // SavePreset only
    reservedNames = names;
    if (!reservedLabel) {
        reservedLabel = new QLabel(this);
        reservedLabel->setWordWrap(true);
        reservedLabel->setVisible(false);
        form->insertRow(1, QString(), reservedLabel);
    }
    reservedLabel->setText(reason);
    updateSaveEnabled();
}

QString SaveDevelopPresetDlg::presetName() const
{
    return nameEdit ? nameEdit->text().trimmed() : QString();
}

int SaveDevelopPresetDlg::scopeIndex() const
{
    return scopeCombo->currentIndex();
}

QHash<QString, QSet<QString>> SaveDevelopPresetDlg::selected() const
{
    QHash<QString, QSet<QString>> out;
    for (int g = 0; g < tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *gi = tree->topLevelItem(g);
        for (int i = 0; i < gi->childCount(); ++i) {
            QTreeWidgetItem *li = gi->child(i);
            if (!li->isDisabled() && li->checkState(0) == Qt::Checked)
                out[li->data(0, GroupRole).toString()].insert(li->data(0, KeyRole).toString());
        }
    }
    return out;
}

void SaveDevelopPresetDlg::setGroupChecked(QTreeWidgetItem *group, bool on)
{
    if (!group || group->isDisabled()) return;
    const Qt::CheckState st = on ? Qt::Checked : Qt::Unchecked;
    for (int i = 0; i < group->childCount(); ++i)
        if (!group->child(i)->isDisabled()) group->child(i)->setCheckState(0, st);
    if (on) group->setExpanded(true);
}

void SaveDevelopPresetDlg::setAllChecked(bool on)
{
    for (int g = 0; g < tree->topLevelItemCount(); ++g)
        setGroupChecked(tree->topLevelItem(g), on);
}

void SaveDevelopPresetDlg::applyScopeChanged(int scope)
{
/*
    The Scope combo moved: re-check every scope group from that scope's changed set and
    re-expand the groups that have something in them. The leaf keys are identical in
    every scope, so the tree itself never has to be rebuilt: what this one has none of is
    greyed. Global settings is per image and keeps whatever the user has done to it.
*/
    if (scope < 0 || scope >= scopes.size()) return;
    const PresetScope &now = scopes.at(scope);
    for (int g = 0; g < tree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *gi = tree->topLevelItem(g);
        if (!gi->data(0, ScopeRole).toBool()) continue;
        QString whyNone;                        // the whole group, when it has nothing
        int none = 0;
        for (int i = 0; i < gi->childCount(); ++i) {
            const QString key = gi->child(i)->data(0, KeyRole).toString();
            if (!now.missing.contains(key)) continue;
            whyNone = now.missing.value(key);
            ++none;
        }
        const bool any = none < gi->childCount();
        gi->setDisabled(!any);                  // first: it takes its leaves along
        gi->setToolTip(0, any ? QString() : whyNone);
        if (QWidget *buttons = tree->itemWidget(gi, 1)) buttons->setEnabled(any);
        bool anyChanged = false;
        for (int i = 0; i < gi->childCount(); ++i) {
            QTreeWidgetItem *li = gi->child(i);
            const QString key = li->data(0, KeyRole).toString();
            const bool has = !now.missing.contains(key);
            const bool on = has && now.changed.contains(key);
            li->setDisabled(!has);
            li->setToolTip(0, has ? now.tips.value(key, li->data(0, TipRole).toString())
                                  : now.missing.value(key));
            li->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
            anyChanged = anyChanged || on;
        }
        gi->setExpanded(anyChanged);
    }
}

void SaveDevelopPresetDlg::updateSaveEnabled()
{
    /* Copying has no name to validate, so Copy is always available -- copying nothing is
       harmless and clears the buffer, which is a legitimate thing to want. */
    const bool reserved = nameEdit && reservedNames.contains(presetName(), Qt::CaseInsensitive);
    if (reservedLabel) reservedLabel->setVisible(reserved);
    saveBtn->setEnabled(!nameEdit || (!presetName().isEmpty() && !reserved));
}

void SaveDevelopPresetDlg::onAccept()
{
    if (!nameEdit) { accept(); return; }        // CopySettings: no name, no overwrite
    const QString name = presetName();
    if (name.isEmpty() || reservedNames.contains(name, Qt::CaseInsensitive)) return;
    if (existingNames.contains(name, Qt::CaseInsensitive)) {
        const auto ret = MsgBox::question(this, tr("Overwrite preset"),
            tr("A preset named \"%1\" already exists. Overwrite it?").arg(name),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ret != QMessageBox::Yes) return;
    }
    accept();
}

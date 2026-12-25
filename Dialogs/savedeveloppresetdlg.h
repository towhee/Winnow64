#ifndef SAVEDEVELOPPRESETDLG_H
#define SAVEDEVELOPPRESETDLG_H

#include <QtWidgets>

/*
    Save Develop Preset dialog (Lightroom-style "New Develop Preset"). Presents a
    collapsible, scrollable checklist of every settable Develop item, grouped exactly
    like the Develop panel's Scope tree -- Global settings, then Basic / Color /
    Color Grade / Effects -- plus a Scope combo choosing WHICH scope's values are
    captured. Items that differ from their default in the selected scope are pre-checked
    (and their group pre-expanded), so the user can Save immediately or fine-tune.

    TWO MODES, one dialog. "Pick a set of develop settings, from a scope" is the whole
    job, and Copy Develop Settings (Lightroom's Copy Settings, Cmd+Opt+C) asks exactly
    that question -- it just has nowhere to put a name, since the copy buffer is a single
    unnamed slot. Mode::CopySettings therefore drops the name field (and its overwrite
    check) and relabels the dialog; everything else -- the groups, the Scope combo, the
    pre-checked "what differs from default", the All / None buttons -- is identical.

    Each adjustment group carries its own [All] / [None] buttons, and the button row
    carries Select all / Select none for the whole checklist.

    The dialog is UI-only: it renders a model handed to it and reports the preset name,
    the chosen scope and the checked leaf keys per group back to the caller
    (DevelopProperties), which owns the QSettings write. This keeps the checklist
    reusable and free of any knowledge of the develop data model or settings layout.

    Because the adjustment leaves are the same keys in every scope, switching the Scope
    combo does not rebuild the tree -- it just re-applies that scope's "changed" set
    (PresetScope::changed) to the check states. The Global settings group is PER IMAGE and
    is not affected by the combo.

    NOT EVERY SCOPE HAS EVERY LEAF: only a layer of text has a font. What the chosen one
    has none of (PresetScope::missing) is greyed, its tooltip saying why, and is never
    reported as checked.
*/

/* One entry of the Scope combo. */
struct PresetScope {
    QString name;
    QSet<QString> changed;              // the leaves pre-checked for it
    QHash<QString, QString> missing;    // leaf key -> why this scope cannot give it
    QHash<QString, QString> tips;       // leaf key -> a tooltip in place of its own
};

struct PresetLeaf {
    QString key;                // stable id; also the caller's QSettings write key
    QString label;              // UI text
    bool    changed = false;    // pre-check: only used by the non-scope groups
    QString tip;                // tooltip; empty = none
};

struct PresetGroup {
    QString title;              // "Global settings" / "Basic" / "Color" / ...
    bool    checkable = true;   // false => a non-checkable container header (Global)
    bool    showAllNone = true; // an [All] / [None] pair on the group row
    QVector<PresetLeaf> leaves;
};

class SaveDevelopPresetDlg : public QDialog
{
    Q_OBJECT
public:
    /* SavePreset: name the selection and store it. CopySettings: no name -- the selection
       goes to the single-slot develop clipboard. */
    enum class Mode { SavePreset, CopySettings };

    /* scopes drive the pre-checked state of every checkable group as the Scope combo
       changes. existingNames is the overwrite check, and is unused (pass {}) in
       CopySettings. */
    SaveDevelopPresetDlg(const QVector<PresetGroup> &groups,
                         const QVector<PresetScope> &scopes,
                         int activeScope,
                         const QStringList &existingNames,
                         Mode mode = Mode::SavePreset,
                         QWidget *parent = nullptr);

    /* SavePreset only: adds a Category combo under the name -- the existing categories
       in panel order, then "New Category...", which prompts for a name and adds it to
       the combo. A new category is NOT created here; the caller creates it on Save, so
       cancelling leaves no empty category behind. */
    void    setCategories(const QStringList &categories, const QString &current);
    QString category() const;       // empty when setCategories was never called

    /* SavePreset only: names the user may not save over (the reserved Winnow presets
       when !G::isRory). Typing one greys Save and says why under the name, instead of
       offering an overwrite the store would refuse. */
    void    setReservedNames(const QStringList &names, const QString &reason);

    QString presetName() const;     // always empty in CopySettings (there is no name)
    int     scopeIndex() const;     // index into the scopes handed in
    /* Checked leaf keys per group title (only the leaves the user left checked). */
    QHash<QString, QSet<QString>> selected() const;

private slots:
    void onAccept();            // validate name (+ overwrite confirm) then accept

private:
    void setAllChecked(bool on);
    void setGroupChecked(QTreeWidgetItem *group, bool on);
    void applyScopeChanged(int scope);   // re-check the scope groups for that scope
    void updateSaveEnabled();

    void onCategoryActivated(int index);

    QFormLayout *form      = nullptr;
    QLineEdit   *nameEdit  = nullptr;   // null in CopySettings
    QComboBox   *categoryCombo = nullptr;   // null until setCategories
    int          categoryPrev  = 0;         // restored when "New Category..." is cancelled
    QComboBox   *scopeCombo = nullptr;
    QTreeWidget *tree      = nullptr;
    QPushButton *saveBtn   = nullptr;   // "Save" / "Copy"
    QStringList  existingNames;
    QStringList  reservedNames;
    QLabel      *reservedLabel = nullptr;   // the reason, shown while the name is reserved
    QVector<PresetScope> scopes;

    static constexpr int KeyRole   = Qt::UserRole + 1;   // leaf: its key
    static constexpr int GroupRole = Qt::UserRole + 2;   // leaf: its group title
    static constexpr int ScopeRole = Qt::UserRole + 3;   // group: follows the combo
    static constexpr int TipRole   = Qt::UserRole + 4;   // leaf: its own tooltip
};

#endif // SAVEDEVELOPPRESETDLG_H

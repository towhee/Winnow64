#ifndef FILTERSNAPSHOT_H
#define FILTERSNAPSHOT_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

/*
    A PLAIN-DATA COPY of the datamodel columns BuildFilters counts.

    WHY IT EXISTS. BuildFilters is a QThread, and its counting passes used to
    read dm and dm->sf directly -- around seventy calls of the shape
    dm->index(row, G::PickColumn).data(). QStandardItemModel and
    QSortFilterProxyModel are not thread-safe, and the GUI thread is writing
    into that same model throughout a folder load (addMetadataForItem, setIcon1),
    so those reads were a genuine data race that happened to be quiet. The
    snapshot is taken ON THE GUI THREAD before the worker starts, and the worker
    then reads nothing but this.

    IT IS ALSO WHY THE THREE PASS GROUPS COLLAPSED into one table. The same
    fifteen categories were written out three times -- once to build the item
    lists, once for the unfiltered counts and once for the filtered counts --
    and the copies had to be kept in step by hand. Here a category is one row of
    kFilterCatColumn plus one entry in the sink table, so a category added to
    the panel cannot reach two of the three and miss the third.

    THE STRINGS ARE CHEAP. QString is implicitly shared and QVariant::toString()
    hands back a reference to the same buffer, so a row of fourteen values is
    fourteen pointer copies, not fourteen allocations.

    inProxy IS CAPTURED, NOT RECOMPUTED. The filtered counts need "which rows
    survive the current filter", which is a proxy question; asking the proxy per
    row from the worker is the race this class removes. It is filled by walking
    the proxy once on the GUI thread while the snapshot is taken, so the
    filtered and unfiltered counts describe the SAME instant -- which reading
    the two models separately never guaranteed.
*/

namespace FilterCat {
    /*  The countable categories, in the order the Filters panel shows them.
        Keywords are not here: a row carries a LIST of them, so they are counted
        from FilterSnapshotRow::keywords rather than from v[]. */
    /*  Availability holds the LABEL ("Present"/"Offline"/"Missing"), not the int the
        model holds. Every other slot is the column's own string; this one is
        translated when the snapshot is taken, because a category item shows a word
        and the compare value is put back to the code by Filters::filterValueFor. */
    /*  FolderPath is the folder's FULL PATH, counted per folder like any single-valued
        slot. Filters rolls the counts up to the ancestors (FolderTree::expandCounts)
        when they arrive, because a row has exactly one folder -- so, unlike keywords,
        the roll-up is an exact sum and the snapshot does not need a list per row. */
    /*  Month and Iso are the columns' own strings like the rest, with one wrinkle
        each: Month holds the NAME the model was written with (Catalog::monthLabel),
        and Iso -- an int in the model -- is right-justified when the snapshot is
        taken, the way FocalLength is, so it counts and sorts as a number. */
    /*  Gps is G::HasGPSColumn, "True" or "False", derived from the coordinate by the
        row store -- so it is the column's own string like the rest. */
    /*  Burst is G::InBurstColumn, a bool, held as the item's LABEL (Filters::burstLabel)
        the way Availability is; Filters::filterValueFor puts it back to the bool. */
    enum Slot {
        Search, Pick, Rating, Label, Type, FolderPath, Year, Month, Day,
        CameraModel, Lens, FocalLength, Iso, Title, Creator, Gps, Availability, Compare,
        Burst,
        SlotCount
    };
}

class QTreeWidgetItem;

struct FilterSnapshotRow {
    QString v[FilterCat::SlotCount];    // already trimmed, ready to count
    /*  One value per SESSION category ("Filter on..."), in FilterSnapshot::extraItems
        order. Trimmed, and a number is left-padded so the category sorts numerically.
        Counted as slot FilterCat::SlotCount + i -- see BuildFilters::countSlot. */
    QVector<QString> extra;
    QStringList keywords;               // G::KeywordsAllColumn, trimmed
    bool hiddenRaw = false;             // raw+jpg raw half, or a version under Masters
};

/*  THE VALUES ARE SHARED, THE PROXY MEMBERSHIP IS NOT. A filter change alters which
    rows the proxy admits and nothing else, yet every one used to re-copy nineteen cells
    of every row (and free the previous copy) on the GUI thread: the larger half of a
    filter change at 148,567 rows, sampled. So the row values are an immutable table
    that BuildFilters::makeSnapshot REUSES, and each snapshot carries only its own
    inProxy. Shared read-only across threads, which is what shared_ptr<const> is for.

    CHUNKED, SO AN EDIT PATCHES RATHER THAN REBUILDS. A rating edit changes one row; a
    table that could only be rebuilt whole re-read all of them (~110 ms). The table is
    chunks of kChunk rows, each an immutable shared vector: a patch copies the chunk
    POINTERS (a hundred and fifty of them) plus only the chunks holding edited rows, so a
    snapshot a worker still holds keeps seeing its own, unmodified chunks. */
struct FilterValues {
    static constexpr int kChunk = 1024;
    QVector<std::shared_ptr<const QVector<FilterSnapshotRow>>> chunks;
    int rows = 0;
    const FilterSnapshotRow &row(int i) const
    {
        return chunks.at(i / kChunk)->at(i % kChunk);
    }
};
typedef std::shared_ptr<const FilterValues> FilterValuesPtr;

struct FilterSnapshot {
    int instance = -1;                  // dm->instance when taken
    FilterValuesPtr values;             // by DATAMODEL row; may be shared
    QVector<char> inProxy;              // by DATAMODEL row: survives the current filter
    int proxyRows = 0;                  // rows with inProxy set
    /*  THE SESSION CATEGORIES THIS SNAPSHOT WAS TAKEN FOR, captured on the GUI thread
        with the values, so the worker never reads Filters::sessionCats (which the GUI
        thread changes). extraItems[i] is the category header whose values are
        FilterSnapshotRow::extra[i]. A removed category is RETIRED, never deleted (see
        Filters::removeSessionCategory), so a pointer held here cannot dangle. */
    QVector<int> extraColumns;
    QVector<QTreeWidgetItem *> extraItems;

    /*  FACETED FILTERED COUNTS. rescue[row] is the column of the ONE category that keeps
        this row out of the proxy (FilterPredicate::soleRejectorColumn), or -1; empty when
        nothing is filtered or a load is running. facetColumn maps each category header to
        the column its checks compare -- taken from the header's ColumnRole on the GUI
        thread, because it is not always the snapshot slot's column (Folders compares
        G::FolderPathsAllColumn, counts G::FolderPathColumn). A category's filtered count
        is then over countsFor(row, its facetColumn): the rows every OTHER category
        admits. */
    QVector<int> rescue;
    /*  excluded[row] is the column of the one category that keeps this row out BY AN
        EXCLUSION, or -1. Such a row is never in rescue: an exclusion wins over anything
        else checked in the category, so the row is not available to any item there. It
        is counted separately, for the panel to show on the excluded item alone in the
        disabled color (Filters::updateFilteredCountPerItem). */
    QVector<int> excluded;
    /*  A version hidden in a collapsed group, and the category columns it counts for
        (FilterPredicate::collapsedVersionCountsFor). Unlike rescue it can be several:
        "would checking my value here show me" is asked per category. Sparse -- only
        collapsed versions are in it. */
    QHash<int, QSet<int>> versionFacets;
    QHash<const QTreeWidgetItem *, int> facetColumn;

    int rowCount() const { return values ? values->rows : 0; }
    bool isEmpty() const { return rowCount() == 0; }
    const FilterSnapshotRow &row(int i) const { return values->row(i); }
    bool admitted(int i) const { return i < inProxy.size() && inProxy.at(i); }
    bool countsFor(int i, int column) const
    {
        if (admitted(i)) return true;
        if (column < 0) return false;
        if (rescue.value(i, -1) == column) return true;
        const auto v = versionFacets.constFind(i);
        return v != versionFacets.cend() && v->contains(column);
    }
    bool excludedFor(int i, int column) const
    {
        return column >= 0 && excluded.value(i, -1) == column;
    }
};

#endif // FILTERSNAPSHOT_H

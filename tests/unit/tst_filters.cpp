#include "Utilities/cloudroots.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QSettings>

#include "Datamodel/filters.h"
#include "Main/global.h"
#include "Main/widgetcss.h"

/*
    THE NESTED KEYWORD CATEGORY, and the trap it set.

    Every Filters category was one level deep until keyword identity went back to the full
    path, and that assumption was written into a dozen loops as
    "for i < category->childCount()" and into Filters::save as
    "{parent->text(0), item->text(0)}". Both are wrong for a tree, and both are wrong
    QUIETLY: a childCount loop sees the roots and misses the leaves, and a save keyed on
    the parent looks for "Heron" under "Bird" and finds nothing, so restore() simply
    restores less than it saved and reports nothing.

    A dropped filter is not a crash and not a wrong picture -- it is the user's filter
    silently coming back empty after a folder change, which is exactly the class of defect
    that gets blamed on something else for a week. Hence this file.
*/
class tst_filters : public QObject
{
    Q_OBJECT

private slots:
    /*  The colors are G:: globals the app sets at startup (WidgetCSS::styleGlobals);
        unset, every one is black and a color check cannot tell states apart. */
    void initTestCase() { WidgetCSS().styleGlobals(); }
    void keywordsBuildAsATree();
    void savedNestedStateSurvivesARebuild();
    void persistedStateSurvivesSettingsAndARebuild();
    void twoKeywordsSharingALeafRestoreIndependently();
    void everyDepthReachesTheQuery();
    void foldersBuildAsATreeUnderTheirAnchors();
    void folderCountsRollUpAndStateSurvivesARebuild();
    void foldersReachTheQueryByPath();
    void libraryFoldersGroupUnderTheirDrive();
    void cloudFoldersGroupUnderTheirProvider();
    void anExcludedFolderShowsWhatItRemoves();
    void foreignColorClassesAreNotOffered();
    void beneathAnExclusionIsDrawnExcluded();
    void aNestedCategoryIsCountedAtEveryDepth();
    void keywordMatchModeTravelsAndResets();
    void flatOrderIsTheGroupOrder();
    void burstItemsCompareAsTheBool();
    void mostRecentWindowsEndOnTheNewestDate();
    void groupsHoldTheirCategories();
    void checksSurviveRegroupingAndSaveRestore();
    void filteringLightsTheGroupAndSignals();

private:
    /*  The vocabulary the catalog hands over: PATHS, prefix-expanded, so every ancestor
        already carries its own count. Two branches that share a root, and two keywords
        that share a leaf. */
    static QMap<QString, int> vocabulary()
    {
        return {
            {"Location", 9},
            {"Location|Canada", 5},
            {"Location|Canada|BC", 5},
            {"Location|Canada|BC|Vancouver", 3},
            {"Location|USA", 4},
            {"Location|USA|WA", 4},
            {"Location|USA|WA|Vancouver", 2},
            {"Fauna", 7},
            {"Fauna|Bird", 7},
        };
    }

    static QTreeWidgetItem *findByValue(QTreeWidgetItem *category, const QString &value)
    {
        for (int i = 0; i < category->childCount(); ++i) {
            QTreeWidgetItem *child = category->child(i);
            if (child->data(1, Qt::EditRole).toString() == value) return child;
            if (QTreeWidgetItem *deeper = findByValue(child, value)) return deeper;
        }
        return nullptr;
    }

    /*  A file type by its label. Types sit under an Images or a Videos node
        (Filters::addTypeItems), so a type is never a direct child of the category. */
    static QTreeWidgetItem *findType(QTreeWidgetItem *category, const QString &label)
    {
        for (int i = 0; i < category->childCount(); ++i) {
            QTreeWidgetItem *child = category->child(i);
            if (child->text(0) == label) return child;
            if (QTreeWidgetItem *deeper = findType(child, label)) return deeper;
        }
        return nullptr;
    }
};

void tst_filters::keywordsBuildAsATree()
{
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);

    /*  Two roots, not nine flat rows, after "No keywords", which is always first. */
    QCOMPARE(f.keywords->childCount(), 3);
    QVERIFY(f.keywords->child(0)->data(0, Filters::NoKeywordsRole).toBool());

    QTreeWidgetItem *location = findByValue(f.keywords, "Location");
    QVERIFY(location);
    QCOMPARE(location->parent(), f.keywords);
    QCOMPARE(location->text(0), QString("Location"));       // labelled by LEAF

    QTreeWidgetItem *bc = findByValue(f.keywords, "Location|Canada|BC");
    QVERIFY(bc);
    QCOMPARE(bc->text(0), QString("BC"));
    QCOMPARE(bc->parent()->data(1, Qt::EditRole).toString(), QString("Location|Canada"));

    /*  COUNTS NEED NO SUMMING. Every image is linked to every ancestor prefix, so the
        count BuildFilters produced for a branch is already its subtree total and each
        node reads its own straight out of the map. If this ever had to add up its
        children, the expansion would have stopped working. */
    QCOMPARE(location->data(2, Qt::EditRole).toInt(), 9);
    QCOMPARE(bc->data(2, Qt::EditRole).toInt(), 5);
}

void tst_filters::savedNestedStateSurvivesARebuild()
{
/*
    THE REGRESSION THIS FILE EXISTS FOR. Check a keyword four levels down, save, rebuild
    the category from scratch, restore. Keyed on the item's PARENT this restored nothing,
    because the parent of "Vancouver" is "BC" and the saved state looked under "Keywords".
*/
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);

    QTreeWidgetItem *van = findByValue(f.keywords, "Location|Canada|BC|Vancouver");
    QVERIFY(van);
    van->setCheckState(0, Qt::Checked);

    f.save();

    /*  A rebuild is what a folder change does: the items are destroyed and made again. */
    f.keywords->takeChildren();
    QCOMPARE(f.keywords->childCount(), 0);
    f.addCategoryItems(vocabulary(), f.keywords);

    f.restore();

    QTreeWidgetItem *again = findByValue(f.keywords, "Location|Canada|BC|Vancouver");
    QVERIFY(again);
    QCOMPARE(again->checkState(0), Qt::Checked);
}

void tst_filters::persistedStateSurvivesSettingsAndARebuild()
{
/*
    MW::saveLibraryState / queueLibraryStateRestore: the checked state goes into QSettings
    as persistableState()'s map and comes back through setStateToRestore() + restore()
    after the categories have been rebuilt from scratch at the next start. Include AND
    exclude must both survive -- an exclusion restored as an inclusion inverts the filter
    silently -- and so must a nested keyword keyed on its path, not its leaf.
*/
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);
    QTreeWidgetItem *bc  = findByValue(f.keywords, "Location|Canada|BC|Vancouver");
    QTreeWidgetItem *usa = findByValue(f.keywords, "Location|USA|WA|Vancouver");
    QVERIFY(bc && usa);
    bc->setCheckState(0, Qt::Checked);
    usa->setCheckState(0, Qt::PartiallyChecked);

    /*  Through a real QSettings file, because the map crosses one in the app. */
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        QSettings st(dir.filePath("s.ini"), QSettings::IniFormat);
        st.setValue("LibraryState/filters", f.persistableState());
    }
    QVariantMap back;
    {
        QSettings st(dir.filePath("s.ini"), QSettings::IniFormat);
        back = st.value("LibraryState/filters").toMap();
    }

    Filters g(nullptr);                                     // the next start
    g.addCategoryItems(vocabulary(), g.keywords);
    g.setStateToRestore(back);
    g.restore();

    QTreeWidgetItem *bc2  = findByValue(g.keywords, "Location|Canada|BC|Vancouver");
    QTreeWidgetItem *usa2 = findByValue(g.keywords, "Location|USA|WA|Vancouver");
    QVERIFY(bc2 && usa2);
    QCOMPARE(bc2->checkState(0), Qt::Checked);
    QCOMPARE(usa2->checkState(0), Qt::PartiallyChecked);

    /*  And nothing else changed: the restored tree's checked set is EXACTLY the
        original's -- which includes the Search category's own "true" item, checked by
        default in any fresh Filters, so the count is not simply the two set above. */
    auto checkedIn = [](Filters &t) {
        QStringList out;
        QTreeWidgetItemIterator it(&t);
        for (; *it; ++it)
            if ((*it)->parent() && (*it)->checkState(0) != Qt::Unchecked)
                out << (*it)->data(1, Qt::EditRole).toString() + "=" +
                           QString::number(int((*it)->checkState(0)));
        return out;
    };
    QCOMPARE(checkedIn(g), checkedIn(f));
}

void tst_filters::twoKeywordsSharingALeafRestoreIndependently()
{
/*
    The label is only the leaf, so a state keyed on the label could not tell these apart
    and would restore whichever it met first -- silently filtering on the wrong place.
    This is the case flat identity could not express at all.
*/
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);

    QTreeWidgetItem *usa = findByValue(f.keywords, "Location|USA|WA|Vancouver");
    QTreeWidgetItem *bc  = findByValue(f.keywords, "Location|Canada|BC|Vancouver");
    QVERIFY(usa && bc);
    QCOMPARE(usa->text(0), QString("Vancouver"));
    QCOMPARE(bc->text(0), QString("Vancouver"));    // the same label, deliberately

    /*  DIFFERENT STATES ON THE SAME LABEL, which is what makes this case impossible to
        satisfy with a label-keyed save however the lookup happens to be ordered: one key
        cannot carry both an include and an exclude. Checking only one of them would let a
        first-match-wins or last-match-wins lookup pass by luck. */
    bc->setCheckState(0, Qt::Checked);
    // an EXCLUSION keeps its own state too
    usa->setCheckState(0, Qt::PartiallyChecked);

    f.save();
    f.keywords->takeChildren();
    f.addCategoryItems(vocabulary(), f.keywords);
    f.restore();

    QTreeWidgetItem *usaAgain = findByValue(f.keywords, "Location|USA|WA|Vancouver");
    QTreeWidgetItem *bcAgain  = findByValue(f.keywords, "Location|Canada|BC|Vancouver");
    QVERIFY(usaAgain && bcAgain);
    QCOMPARE(bcAgain->checkState(0), Qt::Checked);
    QCOMPARE(usaAgain->checkState(0), Qt::PartiallyChecked);
}

void tst_filters::everyDepthReachesTheQuery()
{
/*
    fillQuery walked children rather than descendants, so a nested keyword never reached
    the catalog query -- the user checked a leaf and the query filtered on nothing. It
    must also bind the PATH rather than the label.
*/
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);

    findByValue(f.keywords, "Fauna")->setCheckState(0, Qt::Checked);        // depth 1
    findByValue(f.keywords, "Location|Canada|BC|Vancouver")
        ->setCheckState(0, Qt::Checked);
    findByValue(f.keywords, "Location|USA")->setCheckState(0, Qt::PartiallyChecked);

    CatalogQuery q;
    f.fillQuery(q);

    QCOMPARE(q.keywords.size(), 2);
    QVERIFY(q.keywords.contains("Fauna"));
    QVERIFY(q.keywords.contains("Location|Canada|BC|Vancouver"));
    QVERIFY2(!q.keywords.contains("Vancouver"), "the LABEL must never reach the query");
    QCOMPARE(q.excludeKeywords, QStringList{"Location|USA"});
}

/*  PER-FOLDER counts, the shape BuildFilters and Catalog::categoryItems hand over. Two
    folders share the NAME "DxO"; "2020-2029" and "2020" hold no images of their own. */
static QMap<QString, int> folderCounts()
{
    return {
        {"/U/Photos/2020-2029/2020/DxO", 3},
        {"/U/Photos/2020-2029/2021/DxO", 4},
        {"/U/Photos/Zen", 5},
    };
}

void tst_filters::foldersBuildAsATreeUnderTheirAnchors()
{
    Filters f(nullptr);
    f.setFolderAnchors({"/U/Photos"});
    f.addCategoryItems(folderCounts(), f.folders);

    QVERIFY(f.isNestedCategory(f.folders));
    QCOMPARE(f.folders->childCount(), 1);                   // the anchor, not "/"
    QTreeWidgetItem *photos = findByValue(f.folders, "/U/Photos");
    QVERIFY(photos);
    QCOMPARE(photos->text(0), QString("Photos"));

    // synthesised parents, labelled by name, valued by path
    QTreeWidgetItem *decade = findByValue(f.folders, "/U/Photos/2020-2029");
    QVERIFY(decade);
    QCOMPARE(decade->parent(), photos);
    QTreeWidgetItem *dxo20 = findByValue(f.folders, "/U/Photos/2020-2029/2020/DxO");
    QTreeWidgetItem *dxo21 = findByValue(f.folders, "/U/Photos/2020-2029/2021/DxO");
    QVERIFY(dxo20 && dxo21 && dxo20 != dxo21);
    QCOMPARE(dxo20->text(0), QString("DxO"));
    QCOMPARE(f.itemMapKey(f.folders, dxo20), QString("/U/Photos/2020-2029/2020/DxO"));
}

void tst_filters::folderCountsRollUpAndStateSurvivesARebuild()
{
    Filters f(nullptr);
    f.setFolderAnchors({"/U/Photos"});
    f.addCategoryItems(folderCounts(), f.folders);

    // a node counts everything beneath it
    QCOMPARE(findByValue(f.folders, "/U/Photos")->data(3, Qt::EditRole).toInt(), 12);
    QCOMPARE(findByValue(f.folders, "/U/Photos/2020-2029")->data(3, Qt::EditRole).toInt(),
             7);

    // filtered counts arrive per folder too, and roll up the same way
    f.updateFilteredCountPerItem({{"/U/Photos/2020-2029/2020/DxO", 3}}, f.folders);
    QCOMPARE(findByValue(f.folders, "/U/Photos/2020-2029")->data(2, Qt::EditRole).toInt(),
             3);
    QCOMPARE(findByValue(f.folders, "/U/Photos/Zen")->data(2, Qt::EditRole).toInt(), 0);

    // an edit-driven rebuild keeps the check and the expansion, keyed on the path
    QTreeWidgetItem *decade = findByValue(f.folders, "/U/Photos/2020-2029");
    decade->setCheckState(0, Qt::Checked);
    decade->setExpanded(true);
    f.updateCategoryItems(folderCounts(), f.folders);
    QTreeWidgetItem *again = findByValue(f.folders, "/U/Photos/2020-2029");
    QVERIFY(again);
    QCOMPARE(again->checkState(0), Qt::Checked);
    QVERIFY(again->isExpanded());

    // and save/restore across a folder-change rebuild
    f.save();
    f.folders->takeChildren();
    f.addCategoryItems(folderCounts(), f.folders);
    f.restore();
    QCOMPARE(findByValue(f.folders, "/U/Photos/2020-2029")->checkState(0), Qt::Checked);
}

void tst_filters::foldersReachTheQueryByPath()
{
    Filters f(nullptr);
    f.setFolderAnchors({"/U/Photos"});
    f.addCategoryItems(folderCounts(), f.folders);
    findByValue(f.folders, "/U/Photos/2020-2029")->setCheckState(0, Qt::Checked);
    findByValue(f.folders, "/U/Photos/2020-2029/2021/DxO")
        ->setCheckState(0, Qt::PartiallyChecked);

    CatalogQuery q;
    f.fillQuery(q);
    QCOMPARE(q.include.value(G::FolderPathsAllColumn),
             QStringList{"/U/Photos/2020-2029"});
    QCOMPARE(q.exclude.value(G::FolderPathsAllColumn),
             QStringList{"/U/Photos/2020-2029/2021/DxO"});
    QVERIFY2(!q.include.contains(G::FolderNameColumn), "a folder NAME must not reach it");
}

void tst_filters::libraryFoldersGroupUnderTheirDrive()
{
/*
    Library scope puts each catalogued folder under its drive. The drive row is not a
    filter item -- the boot drive's root "/" is an ancestor of every path -- so a click
    on it includes exactly its folders, and nothing on another drive.
*/
#if defined(Q_OS_WIN)
    const QString a = "C:/Photos", b = "D:/Archive";
#elif defined(Q_OS_LINUX)
    const QString a = "/home/r/Photos", b = "/media/r/Yukon/Archive";
#else
    const QString a = "/Users/r/Photos", b = "/Volumes/Yukon/Archive";
#endif
    Filters f(nullptr);
    f.setFolderAnchors({a, b});
    f.setFolderDrives(true);
    f.addCategoryItems({{a + "/2024", 3}, {a + "/2025", 4}, {b + "/Old", 5}}, f.folders);

    QCOMPARE(f.folders->childCount(), 2);                   // two drives
    QTreeWidgetItem *photos = findByValue(f.folders, a);
    QTreeWidgetItem *archive = findByValue(f.folders, b);
    QVERIFY(photos && archive);
    QTreeWidgetItem *driveA = photos->parent();
    QTreeWidgetItem *driveB = archive->parent();
    QVERIFY(f.isDriveItem(driveA) && f.isDriveItem(driveB) && driveA != driveB);
    QCOMPARE(driveA->data(3, Qt::EditRole).toInt(), 7);
    QCOMPARE(driveB->data(3, Qt::EditRole).toInt(), 5);
    QVERIFY(!f.isFilterItem(driveA));
    QVERIFY(!f.itemsInCategory(f.folders).contains(driveA));

    // a drive click includes its folders, and only them
    f.filtersBuilt = true;
    f.toggleDriveFilter(driveA, false);
    QStringList inc, exc;
    f.folderFilterState(inc, exc);
    QCOMPARE(inc, QStringList{a});
    QVERIFY(exc.isEmpty());
    CatalogQuery q;
    f.fillQuery(q);
    QVERIFY2(!q.include.value(G::FolderPathsAllColumn).contains("/"),
             "the drive's root must never reach the query");

    // again clears; Opt excludes
    f.toggleDriveFilter(driveA, false);
    f.folderFilterState(inc, exc);
    QVERIFY(inc.isEmpty());
    f.toggleDriveFilter(driveB, true);
    f.folderFilterState(inc, exc);
    QCOMPARE(exc, QStringList{b});
}

void tst_filters::cloudFoldersGroupUnderTheirProvider()
{
/*
    A folder in a cloud drive is filed under a row named for the provider ("OneDrive"),
    not under the boot drive it physically sits on. Needs a cloud drive on this machine
    (Utilities/cloudroots.h): skipped where there is none.
*/
    const QList<CloudRoots::Root> roots = CloudRoots::roots();
    if (roots.isEmpty()) QSKIP("no cloud drive on this machine");
    const CloudRoots::Root cloud = roots.first();
#if defined(Q_OS_WIN)
    const QString a = "C:/Photos";
#else
    const QString a = "/Users/r/Photos";
#endif
    const QString c = cloud.path + "/Pictures";
    Filters f(nullptr);
    f.setFolderAnchors({a, c});
    f.setFolderDrives(true);
    f.addCategoryItems({{a + "/2024", 3}, {c + "/2025", 4}}, f.folders);

    QCOMPARE(f.folders->childCount(), 2);           // the boot drive and the cloud drive
    QTreeWidgetItem *pics = findByValue(f.folders, c);
    QVERIFY(pics);
    QTreeWidgetItem *drive = pics->parent();
    QVERIFY(f.isDriveItem(drive));
    QCOMPARE(drive->data(0, Filters::DriveRole).toString(), cloud.path);
    QCOMPARE(drive->text(0), cloud.name);
    QCOMPARE(drive->data(3, Qt::EditRole).toInt(), 4);
    QVERIFY2(findByValue(f.folders, a)->parent() != drive,
             "a boot-drive folder must not land in the cloud drive's row");
}

void tst_filters::anExcludedFolderShowsWhatItRemoves()
{
/*
    Avail on an excluded item is what the exclusion removes, greyed; those rows are
    available to nothing else, so neither the parent folder nor the drive counts them.
    A drive row gets no count update of its own: it is re-summed from its folders.
*/
#if defined(Q_OS_WIN)
    const QString a = "C:/Photos", b = "D:/Archive";
#elif defined(Q_OS_LINUX)
    const QString a = "/home/r/Photos", b = "/media/r/Yukon/Archive";
#else
    const QString a = "/Users/r/Photos", b = "/Volumes/Yukon/Archive";
#endif
    Filters f(nullptr);
    f.setFolderAnchors({a, b});
    f.setFolderDrives(true);
    f.addCategoryItems({{a + "/2024", 3}, {a + "/2025", 4}, {b + "/Old", 5}}, f.folders);
    QTreeWidgetItem *photos = findByValue(f.folders, a);
    QTreeWidgetItem *y2024 = findByValue(f.folders, a + "/2024");
    QTreeWidgetItem *y2025 = findByValue(f.folders, a + "/2025");
    QTreeWidgetItem *driveA = photos->parent();
    QTreeWidgetItem *driveB = findByValue(f.folders, b)->parent();
    auto avail = [](QTreeWidgetItem *i) { return i->data(2, Qt::EditRole).toInt(); };
    auto greyed = [](QTreeWidgetItem *i) {
        return i->data(2, Filters::AvailExcludedRole).toBool();
    };

    // a filtered count reaches the drive (it used to keep its build-time total)
    f.updateFilteredCountPerItem({{a + "/2024", 2}, {a + "/2025", 1}}, f.folders);
    QCOMPARE(avail(driveA), 3);
    QCOMPARE(avail(driveB), 0);

    // one folder excluded: it shows what it removes, nothing above counts it
    y2025->setCheckState(0, Qt::PartiallyChecked);
    f.updateFilteredCountPerItem({{a + "/2024", 2}}, f.folders, {{a + "/2025", 4}});
    QCOMPARE(avail(y2025), 4);
    QVERIFY(greyed(y2025));
    QCOMPARE(y2025->foreground(2).color(), G::disabledColor);
    QCOMPARE(avail(y2024), 2);
    QVERIFY(!greyed(y2024));
    QCOMPARE(avail(photos), 2);
    QCOMPARE(avail(driveA), 2);
    QVERIFY(!greyed(driveA));

    // the anchor excluded: everything beneath it is excluded, and so is the drive
    y2025->setCheckState(0, Qt::Unchecked);
    photos->setCheckState(0, Qt::PartiallyChecked);
    f.updateFilteredCountPerItem({}, f.folders, {{a + "/2024", 3}, {a + "/2025", 4}});
    QCOMPARE(avail(photos), 7);
    QVERIFY(greyed(photos));
    QCOMPARE(avail(y2024), 3);
    QVERIFY(greyed(y2024));
    QCOMPARE(avail(driveA), 7);
    QVERIFY(greyed(driveA));

    // excluded no more: the grey goes
    photos->setCheckState(0, Qt::Unchecked);
    f.updateFilteredCountPerItem({{a + "/2024", 3}, {a + "/2025", 4}}, f.folders);
    QVERIFY(!greyed(photos) && !greyed(driveA));
    QCOMPARE(avail(driveA), 7);
    QVERIFY(!photos->data(2, Qt::ForegroundRole).isValid());
}

void tst_filters::beneathAnExclusionIsDrawnExcluded()
{
    /*  An exclusion matches every descendant, so the folders beneath an excluded one are
        drawn excluded too -- struck through -- without their own check state changing. */
    Filters f(nullptr);
    f.setFolderAnchors({"/U/Photos"});
    f.addCategoryItems(folderCounts(), f.folders);
    QTreeWidgetItem *decade = findByValue(f.folders, "/U/Photos/2020-2029");
    QTreeWidgetItem *dxo20 = findByValue(f.folders, "/U/Photos/2020-2029/2020/DxO");
    QTreeWidgetItem *zen = findByValue(f.folders, "/U/Photos/Zen");

    /*  setItemFilterState, as Opt+click does: it styles the item itself. A bare
        setCheckState styles nothing, and setEachCatTextColor restyles only the
        descendants whose inherited mark changes. */
    f.setItemFilterState(decade, Qt::PartiallyChecked);
    f.setEachCatTextColor();
    QVERIFY(decade->font(0).strikeOut());
    QVERIFY(dxo20->font(0).strikeOut());
    QVERIFY(dxo20->data(0, Filters::InheritedExclusionRole).toBool());
    QCOMPARE(dxo20->checkState(0), Qt::Unchecked);
    QVERIFY(!zen->font(0).strikeOut());

    // and back when the exclusion goes
    f.setItemFilterState(decade, Qt::Unchecked);
    f.setEachCatTextColor();
    QVERIFY(!decade->font(0).strikeOut());
    QVERIFY(!dxo20->font(0).strikeOut());
}

void tst_filters::foreignColorClassesAreNotOffered()
{
    /* another application's xmp:Label ("Winner") is not a Winnow color class: it is
       not an item, and its images count under the blank one */
    Filters f(nullptr);
    f.addCategoryItems({{"", 10}, {"Red", 3}, {"Winner", 2}}, f.labels);
    QStringList names;
    QTreeWidgetItem *blank = nullptr;
    for (int i = 0; i < f.labels->childCount(); ++i) {
        names << f.labels->child(i)->text(0);
        if (f.labels->child(i)->text(0).isEmpty()) blank = f.labels->child(i);
    }
    QVERIFY(names.contains("Red"));
    QVERIFY(blank);
    QVERIFY(!names.contains("Winner"));
    QCOMPARE(blank->data(3, Qt::EditRole).toInt(), 12);

    // nor does an edit bring it in
    f.updateCategoryItems({{"", 10}, {"Red", 3}, {"Winner", 2}, {"Blue", 1}}, f.labels);
    names.clear();
    for (int i = 0; i < f.labels->childCount(); ++i) names << f.labels->child(i)->text(0);
    QVERIFY(names.contains("Blue"));
    QVERIFY(!names.contains("Winner"));
}

void tst_filters::aNestedCategoryIsCountedAtEveryDepth()
{
/*
    One catalogued root is ONE top-level folder with everything beneath it. Counting the
    category's CHILDREN called that "a single item, nothing to filter", and never saw a
    check below the top level -- the header stayed unlit while the category filtered.
*/
    Filters f(nullptr);
    f.setFolderAnchors({"/U/Photos"});
    f.addCategoryItems(folderCounts(), f.folders);
    QCOMPARE(f.folders->childCount(), 1);
    QVERIFY(!f.isCatFiltering(f.folders));

    findByValue(f.folders, "/U/Photos/2020-2029/2021/DxO")->setCheckState(0, Qt::Checked);
    QVERIFY2(f.isCatFiltering(f.folders), "a check four levels down is still filtering");

    f.addCategoryItems(vocabulary(), f.keywords);
    findByValue(f.keywords, "Location|Canada|BC")->setCheckState(0, Qt::Checked);
    QVERIFY(f.isCatFiltering(f.keywords));
}

void tst_filters::keywordMatchModeTravelsAndResets()
{
/*
    Any/all for Keywords lives on the category header (compiled into the predicate), is
    shown as its label, reaches the catalog query, survives the save/restore around a
    folder add, and goes back to "any" when the filters are reset for a new set.
*/
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);
    QVERIFY(!f.keywordsMatchAll());
    QCOMPARE(f.keywords->text(2), QString("any"));

    findByValue(f.keywords, "Fauna")->setCheckState(0, Qt::Checked);
    findByValue(f.keywords, "Location|USA")->setCheckState(0, Qt::Checked);

    QSignalSpy spy(&f, &Filters::filterChange);
    f.setKeywordsMatchAll(true);
    QCOMPARE(spy.count(), 1);                       // two included: it changes the result
    QVERIFY(f.keywords->data(0, Filters::MatchAllRole).toBool());
    QCOMPARE(f.keywords->text(2), QString("all"));

    CatalogQuery q;
    f.fillQuery(q);
    QVERIFY(q.keywordsMatchAll);

    f.save();
    f.keywords->setData(0, Filters::MatchAllRole, false);
    f.restore();
    QVERIFY2(f.keywordsMatchAll(), "restore() must bring the mode back with the checks");

    f.reset();
    QVERIFY2(!f.keywordsMatchAll(), "a new set starts at any");
    QCOMPARE(f.keywords->text(2), QString("any"));

    // with fewer than two included the mode changes nothing, so nothing is refiltered
    f.addCategoryItems(vocabulary(), f.keywords);
    findByValue(f.keywords, "Fauna")->setCheckState(0, Qt::Checked);
    spy.clear();
    f.setKeywordsMatchAll(true);
    QCOMPARE(spy.count(), 0);
}

/*
    GROUPS. With groups on, a category is no longer top-level, so every "parent() ==
    nullptr means category" and every walk to the root would silently treat a category
    as a filter item and key a saved keyword on "Metadata". These pin the arrangement
    and the helpers that replaced those tests.
*/
static QStringList headerNames(QTreeWidgetItem *parent, Filters &f)
{
    QStringList out;
    const int n = parent ? parent->childCount() : f.topLevelItemCount();
    for (int i = 0; i < n; ++i) {
        QTreeWidgetItem *c = parent ? parent->child(i) : f.topLevelItem(i);
        if (c == f.search) { out << "Search"; continue; }
        const QVariant g = c->data(0, Filters::GroupRole);
        out << (g.isValid() ? g.toString() : c->data(0, Filters::CategoryNameRole).toString());
    }
    return out;
}

static const QStringList kFlatOrder {
    "Search", "Folders", "Collections", "Queries", "File types",
    "Most recent", "Years", "Months of year", "Days of month",
    "Picks", "Ratings", "Color classes",
    "Camera models", "Lenses", "Focal lengths", "ISO",
    "Titles", "Creators", "GPS", "Places", "Map pin", "Keywords",
    "Availability", "Duplicates found", "Duplicates of", "Bursts"
};

void tst_filters::burstItemsCompareAsTheBool()
{
/*
    Filters > Bursts shows words and G::InBurstColumn holds a bool: the checked item must
    carry the bool, or "In a burst" would never match a row (FilterPredicate compares the
    item's value with the column's).
*/
    Filters f(nullptr);
    QCOMPARE(f.filterValueFor(f.bursts, Filters::burstLabel(true)), QVariant(true));
    QCOMPARE(f.filterValueFor(f.bursts, Filters::burstLabel(false)), QVariant(false));
    QVERIFY(Filters::burstLabel(true) != Filters::burstLabel(false));
    QCOMPARE(f.filterCategoryToDmColumn.value(f.catBursts), int(G::InBurstColumn));
}

void tst_filters::mostRecentWindowsEndOnTheNewestDate()
{
/*
    Time > Most recent: Day, Week and Month are date-range queries ending on the newest
    capture date, so Week crosses a month boundary that Years / Months / Days cannot.
    Day is what Filter > Most recent day (Shift+D) checks.
*/
    Filters f(nullptr);
    QVERIFY2(f.recents->isHidden(), "nothing to offer before a build finds a date");
    QVERIFY2(!f.setRecentChecked(Filters::recentDay, true), "no date, no check");

    const QDate last(2026, 12, 3);
    QCOMPARE(Filters::recentStart(last, Filters::recentDay), last);
    QCOMPARE(Filters::recentStart(last, Filters::recentWeek), QDate(2026, 11, 27));
    QCOMPARE(Filters::recentStart(last, Filters::recentMonth), QDate(2026, 11, 4));

    f.setRecentItems(last, {{"Day", 2}, {"Week", 5}, {"Month", 9}});
    QVERIFY(!f.recents->isHidden());
    QCOMPARE(f.recents->childCount(), 3);
    QTreeWidgetItem *day = f.recents->child(0);
    QTreeWidgetItem *week = f.recents->child(1);
    QCOMPARE(f.queryTextFor(day), QString("captured:2026-12-03"));
    QCOMPARE(f.queryTextFor(week), QString("captured:2026-11-27..2026-12-03"));
    QCOMPARE(week->data(3, Qt::EditRole).toInt(), 5);

    QVERIFY(f.setRecentChecked(Filters::recentDay, true));
    QVERIFY(f.isRecentChecked(Filters::recentDay));
    QVERIFY(!f.isRecentChecked(Filters::recentWeek));

    // a newer date moves a checked window: the check now admits other rows
    QSignalSpy spy(&f, &Filters::filterChange);
    f.setRecentItems(QDate(2026, 12, 5), {});
    QCOMPARE(spy.count(), 1);
    QCOMPARE(f.queryTextFor(day), QString("captured:2026-12-05"));

    // no date at all: hidden, and the check (which would match nothing) cleared
    f.setRecentItems(QDate(), {});
    QVERIFY(f.recents->isHidden());
    QVERIFY(!f.isRecentChecked(Filters::recentDay));
}

void tst_filters::flatOrderIsTheGroupOrder()
{
    Filters f(nullptr);
    QVERIFY(!f.isGrouped());
    QCOMPARE(headerNames(nullptr, f), kFlatOrder);
    QCOMPARE(f.search->text(0), QString("Adhoc search"));

    f.setGrouped(true);
    f.setGrouped(false);
    QCOMPARE(headerNames(nullptr, f), kFlatOrder);
}

void tst_filters::groupsHoldTheirCategories()
{
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);
    f.keywords->setExpanded(true);
    f.setGrouped(true);

    QCOMPARE(headerNames(nullptr, f),
             QStringList({"Search", "Folders and files", "Time", "Selection", "Camera",
                          "Metadata", "Status"}));
    QTreeWidgetItem *metadata = f.topLevelItem(5);
    QVERIFY(f.isGroupHeader(metadata));
    QVERIFY(!f.isCategoryHeader(metadata));
    QCOMPARE(headerNames(metadata, f),
             QStringList({"Titles", "Creators", "GPS", "Places", "Map pin", "Keywords"}));
    QVERIFY2(metadata->isExpanded(), "a group holding an expanded category opens");
    QVERIFY(f.keywords->isExpanded());
    for (int i = 1; i < f.topLevelItemCount(); ++i)
        if (f.topLevelItem(i) != metadata)
            QVERIFY2(!f.topLevelItem(i)->isExpanded(),
                     "a group with no expanded category collapses");
    /*  EXPANDABLE, as the view sees it. isExpanded() alone passed while the view
        refused to open any header: DontShowIndicator made hasChildren() false. */
    QVERIFY(f.model()->hasChildren(f.model()->index(5, 0)));
    const QModelIndex kwIdx = f.model()->index(5, 0, f.model()->index(5, 0));
    QCOMPARE(kwIdx.data(Filters::CategoryNameRole).toString(), QString("Keywords"));
    QVERIFY(f.model()->hasChildren(kwIdx));

    // the categories are headers still, though no longer top-level
    QCOMPARE(f.keywords->parent(), metadata);
    QVERIFY(f.isCategoryHeader(f.keywords));
    QVERIFY(!f.isFilterItem(f.keywords));
    QVERIFY(f.isCategoryHeader(f.search));

    QTreeWidgetItem *van = findByValue(f.keywords, "Location|Canada|BC|Vancouver");
    QVERIFY(van);
    QVERIFY(f.isFilterItem(van));
    QCOMPARE(f.categoryOf(van), f.keywords);
    QCOMPARE(f.categoryOf(metadata), nullptr);

    // concatenated, the groups are the flat order
    QStringList all {"Search"};
    for (int i = 1; i < f.topLevelItemCount(); ++i)
        all << headerNames(f.topLevelItem(i), f);
    QCOMPARE(all, kFlatOrder);
}

void tst_filters::checksSurviveRegroupingAndSaveRestore()
{
    Filters f(nullptr);
    f.addCategoryItems(vocabulary(), f.keywords);
    f.addCategoryItems({{"JPG", 2}, {"NEF", 3}}, f.types);
    QTreeWidgetItem *van = findByValue(f.keywords, "Location|USA|WA|Vancouver");
    QVERIFY(van);
    van->setCheckState(0, Qt::PartiallyChecked);
    findType(f.types, "NEF")->setCheckState(0, Qt::Checked);
    const QVariantMap flatState = f.persistableState();

    f.setGrouped(true);
    QCOMPARE(van->checkState(0), Qt::PartiallyChecked);
    QVERIFY(f.isAnyFilter());
    QVERIFY(f.isCatFiltering(f.keywords));
    /*  THE KEY IS THE CATEGORY, not the root: grouped, the root of a keyword is
        "Metadata", and a state saved under it would never restore flat. */
    QCOMPARE(f.persistableState(), flatState);

    f.save();
    f.keywords->takeChildren();
    f.addCategoryItems(vocabulary(), f.keywords);
    f.restore();
    QTreeWidgetItem *again = findByValue(f.keywords, "Location|USA|WA|Vancouver");
    QVERIFY(again);
    QCOMPARE(again->checkState(0), Qt::PartiallyChecked);
    QCOMPARE(findType(f.types, "NEF")->checkState(0), Qt::Checked);

    // and a grouped save restores into a flat tree
    Filters g(nullptr);
    g.addCategoryItems(vocabulary(), g.keywords);
    g.addCategoryItems({{"JPG", 2}, {"NEF", 3}}, g.types);
    g.setStateToRestore(f.persistableState());
    g.restore();
    QCOMPARE(findByValue(g.keywords, "Location|USA|WA|Vancouver")->checkState(0),
             Qt::PartiallyChecked);

    // the view state goes with the items: an open nested keyword stays open
    QTreeWidgetItem *location = findByValue(f.keywords, "Location");
    f.keywords->setExpanded(true);
    location->setExpanded(true);
    f.setGrouped(false);
    QVERIFY(f.keywords->isExpanded());
    QVERIFY(location->isExpanded());
}

void tst_filters::filteringLightsTheGroupAndSignals()
{
    Filters f(nullptr);
    f.addCategoryItems({{"JPG", 2}, {"NEF", 3}}, f.types);
    f.setGrouped(true);
    QSignalSpy spy(&f, &Filters::filteringChanged);

    findType(f.types, "JPG")->setCheckState(0, Qt::Checked);
    f.setEachCatTextColor();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.last().at(0).toBool(), true);
    QTreeWidgetItem *files = f.types->parent();
    QVERIFY(f.isGroupHeader(files));
    QCOMPARE(files->foreground(0).color(), G::attentionColor);
    QCOMPARE(f.types->foreground(0).color(), G::attentionColor);

    f.setEachCatTextColor();
    QCOMPARE(spy.count(), 1);                       // only when it changes

    f.uncheckAllFilters();
    QCOMPARE(spy.count(), 2);
    QCOMPARE(spy.last().at(0).toBool(), false);
    f.setEachCatTextColor();
    QVERIFY(files->foreground(0).color() != G::attentionColor);
}

QTEST_MAIN(tst_filters)
#include "tst_filters.moc"

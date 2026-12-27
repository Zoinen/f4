#include "ExtUiSceneReducer.h"

#include <QTest>

class ExtUiSceneReducerTests final : public QObject
{
    Q_OBJECT

private slots:
    void catalogAcceptsKnownSizes_data();
    void catalogAcceptsKnownSizes();
    void pathBarVisibilitySurvivesStatePatch();
    void galleryPageLabelsCanBeSetAndCleared();
    void dropCapabilitySurvivesStatePatch();
    void panelStatusSurvivesStatePatch();
    void fileFieldStateSurvivesStatePatch();
    void presentationProjectionDropsNativeCatalogRows();
    void snapshotMutatesOnlyItsOwnedStream();
    void snapshotPayloadTypeMustMatchStream();
    void selectionPatchUsesLogicalCatalogRows_data();
    void selectionPatchUsesLogicalCatalogRows();
};

void ExtUiSceneReducerTests::catalogAcceptsKnownSizes_data()
{
    QTest::addColumn<QVariantMap>("sizeFields");
    QTest::addColumn<bool>("accepted");
    QTest::newRow("unknown") << QVariantMap{} << true;
    QTest::newRow("empty-file") << QVariantMap{{"size", 0}, {"sizeText", "0"}} << true;
    QTest::newRow("text-page") << QVariantMap{{"name", "readme.md"}, {"thumbnailKind", "text"}} << true;
    QTest::newRow("office-page") << QVariantMap{{"name", "report.doc"}, {"thumbnailKind", "office"}} << true;
    QTest::newRow("unknown-thumbnail") << QVariantMap{{"thumbnailKind", "other"}} << false;
    QTest::newRow("known-file") << QVariantMap{{"size", 1234}, {"sizeText", "1 234"}, {"sizeCalculated", false}} << true;
    QTest::newRow("cached-directory") << QVariantMap{{"size", 9876}, {"sizeText", "~9 876"}, {"sizeCalculated", true}} << true;
    QTest::newRow("large-file") << QVariantMap{{"size", QVariant::fromValue<qlonglong>(1LL << 40)}, {"sizeText", "1 073 741 K"}} << true;
    QTest::newRow("parent-directory") << QVariantMap{{"size", -1}, {"sizeText", "Up"}} << true;
    QTest::newRow("negative-size") << QVariantMap{{"size", -2}} << false;
    QTest::newRow("string-size") << QVariantMap{{"size", "1234"}} << false;
    QTest::newRow("numeric-text") << QVariantMap{{"sizeText", 1234}} << false;
    QTest::newRow("details-labels") << QVariantMap{{"mtime", "2026-08-17 12:00"}, {"mode", "A"}} << true;
    QTest::newRow("numeric-time") << QVariantMap{{"mtime", 1234}} << false;
    QTest::newRow("numeric-mode") << QVariantMap{{"mode", 1234}} << false;
    QTest::newRow("raw-time-still-deferred") << QVariantMap{{"mtimeNanos", 1234}} << false;
    QTest::newRow("string-calculated") << QVariantMap{{"sizeCalculated", "true"}} << false;
    QTest::newRow("resolved-path-still-deferred") << QVariantMap{{"localPath", "/tmp/file"}} << false;
}

void ExtUiSceneReducerTests::catalogAcceptsKnownSizes()
{
    QFETCH(QVariantMap, sizeFields);
    QFETCH(bool, accepted);
    QVariantMap entry{{"index", 0}, {"entryId", "file"}, {"name", "file"},
        {"isDir", false}, {"isUp", false}, {"isImage", false}, {"selected", false}};
    entry.insert(sizeFields);
    const QVariantMap panel{{"id", "left"}, {"side", 0}, {"kind", "filePanel"},
        {"active", true}, {"path", "/tmp"}, {"catalogRevision", 2},
        {"selectionRevision", 1}, {"metadataRevision", 2}, {"metadataDeferred", true},
        {"totalCount", 1}, {"entries", QVariantList{entry}}};
    const QVariantMap message{{"type", "panel_catalog"}, {"side", 0},
        {"activePanel", 0}, {"panel", panel}};
    const QVariantMap scene{{"shell", QVariantMap{{"activePanel", 0},
        {"panels", QVariantList{panel}}}}};
    int side = -1;
    QVariantMap decoded;
    QCOMPARE(ExtUiSceneReducer::validPanelCatalogEnvelope(message, scene, &side, &decoded), accepted);
    if (accepted) {
        QCOMPARE(side, 0);
        QCOMPARE(decoded.value("entries").toList().first().toMap(), entry);
    }
}

void ExtUiSceneReducerTests::pathBarVisibilitySurvivesStatePatch()
{
    const QVariantMap scene{{"schema","app"},{"version",4},
        {"shell",QVariantMap{{"panels",QVariantList{}}}}};
    for (bool hidden : {true, false}) {
        const QVariantMap patch{{"type","scene_patch"},{"schema","app"},{"version",4},
            {"baseRevision",1},{"revision",2},
            {"shell",QVariantMap{{"set",QVariantMap{{"hidePanelPathBar",hidden}}}}}};
        ExtUiSceneReducer::AppliedScenePatch result;
        QString error;
        QVERIFY2(ExtUiSceneReducer::applyScenePatch(patch,scene,
            ExtUiSceneReducer::makePresentationScene(scene),1,&result,&error),qPrintable(error));
        QCOMPARE(result.scene.value("shell").toMap().value("hidePanelPathBar"), QVariant(hidden));
    }
}

void ExtUiSceneReducerTests::galleryPageLabelsCanBeSetAndCleared()
{
    const QString key = QStringLiteral("galleryPageLabels");
    const QVariantMap labels{{QStringLiteral("password"), QStringLiteral("Требуется пароль")}};
    const QVariantMap scene{{"schema", "app"}, {"version", 4},
        {"shell", QVariantMap{{"panels", QVariantList{}}, {key, labels}}}};
    const QVariantMap clear{{"type", "scene_patch"}, {"schema", "app"}, {"version", 4},
        {"baseRevision", 1}, {"revision", 2},
        {"shell", QVariantMap{{"clear", QVariantList{key}}}}};
    ExtUiSceneReducer::AppliedScenePatch result;
    QString error;
    QVERIFY2(ExtUiSceneReducer::applyScenePatch(clear, scene,
        ExtUiSceneReducer::makePresentationScene(scene), 1, &result, &error), qPrintable(error));
    QVERIFY(!result.scene.value("shell").toMap().contains(key));

    const QVariantMap clearedScene = result.scene;
    const QVariantMap set{{"type", "scene_patch"}, {"schema", "app"}, {"version", 4},
        {"baseRevision", 2}, {"revision", 3},
        {"shell", QVariantMap{{"set", QVariantMap{{key, labels}}}}}};
    QVERIFY2(ExtUiSceneReducer::applyScenePatch(set, clearedScene,
        ExtUiSceneReducer::makePresentationScene(clearedScene), 2, &result, &error), qPrintable(error));
    QCOMPARE(result.scene.value("shell").toMap().value(key).toMap(), labels);
}

void ExtUiSceneReducerTests::dropCapabilitySurvivesStatePatch()
{
    const QVariantMap panel{{"id","left"},{"side",0},{"catalogRevision",10},
        {"dropAllowed",true}};
    const QVariantMap scene{{"schema","app"},{"version",4},
        {"shell",QVariantMap{{"panels",QVariantList{panel}}}}};
    const QVariantMap operation{{"op","state_update"},{"side",0},
        {"panelId","left"},{"catalogRevision",10},
        {"state",QVariantMap{{"dropAllowed",false},{"side",0},{"id","left"},
            {"kind","filePanel"},{"catalogRevision",10},{"metadataDeferred",true},
            {"metadataRevision",1}}}};
    const QVariantMap patch{{"type","scene_patch"},{"schema","app"},{"version",4},
        {"baseRevision",1},{"revision",2},
        {"shell",QVariantMap{{"panels",QVariantList{operation}}}}};
    ExtUiSceneReducer::AppliedScenePatch result;
    QString error;
    QVERIFY2(ExtUiSceneReducer::applyScenePatch(patch,scene,
        ExtUiSceneReducer::makePresentationScene(scene),1,&result,&error),qPrintable(error));
    const auto updated = result.scene.value("shell").toMap().value("panels").toList().first().toMap();
    QCOMPARE(updated.value("dropAllowed"),QVariant(false));
}

void ExtUiSceneReducerTests::panelStatusSurvivesStatePatch()
{
    const QVariantMap panel{{"id","left"},{"side",0},{"catalogRevision",10}};
    const QVariantMap scene{{"schema","app"},{"version",4},
        {"shell",QVariantMap{{"panels",QVariantList{panel}}}}};
    const QVariantMap state{{"totalFiles",12},{"totalDirectories",3},
        {"id","left"},{"side",0},{"kind","filePanel"},{"catalogRevision",10},
        {"metadataDeferred",true},{"metadataRevision",1},
        {"diskTotalSpace",QVariant::fromValue<qlonglong>(1LL<<40)},
        {"freeSpace",QVariant::fromValue<qlonglong>(1LL<<38)},{"freeSpaceKnown",true}};
    const QVariantMap operation{{"op","state_update"},{"side",0},
        {"panelId","left"},{"catalogRevision",10},{"state",state}};
    const QVariantMap patch{{"type","scene_patch"},{"schema","app"},{"version",4},
        {"baseRevision",1},{"revision",2},
        {"shell",QVariantMap{{"panels",QVariantList{operation}}}}};
    ExtUiSceneReducer::AppliedScenePatch result;
    QString error;
    QVERIFY2(ExtUiSceneReducer::applyScenePatch(patch,scene,
        ExtUiSceneReducer::makePresentationScene(scene),1,&result,&error),qPrintable(error));
    const auto updated = result.scene.value("shell").toMap().value("panels").toList().first().toMap();
    for (auto it = state.begin(); it != state.end(); ++it) QCOMPARE(updated.value(it.key()),it.value());
}

void ExtUiSceneReducerTests::fileFieldStateSurvivesStatePatch()
{
    const QVariantMap panel{{"id", "left"}, {"side", 0},
        {"catalogRevision", 10}};
    const QVariantMap scene{{"schema", "app"}, {"version", 4},
        {"shell", QVariantMap{{"panels", QVariantList{panel}}}}};
    const QVariantList groups{QVariantMap{
        {"key", "exif.iso:800"}, {"title", "ISO 800"},
        {"startIndex", 0}, {"count", 2}}};
    const QVariantMap state{
        {"id", "left"}, {"side", 0}, {"kind", "filePanel"},
        {"catalogRevision", 10}, {"metadataDeferred", true},
        {"metadataRevision", 1}, {"groupBy", "FileField"},
        {"groupReverse", true}, {"groupFileField", "exif.iso"},
        {"groups", groups}, {"fileFieldSort", "exif.iso"},
        {"fileFieldFilterAny", false}, {"fileFieldPendingCount", 3},
        {"fileFieldDescriptors", QVariantList{QVariantMap{
            {"id", "exif.iso"}, {"title", "ISO"}, {"kind", "integer"}}}},
        {"fileFieldFilters", QVariantList{QVariantMap{
            {"fieldId", "exif.iso"}, {"operation", "gte"},
            {"value", "800"}}}},
    };
    const QVariantMap operation{{"op", "state_update"}, {"side", 0},
        {"panelId", "left"}, {"catalogRevision", 10}, {"state", state}};
    const QVariantMap patch{{"type", "scene_patch"}, {"schema", "app"},
        {"version", 4}, {"baseRevision", 1}, {"revision", 2},
        {"shell", QVariantMap{{"panels", QVariantList{operation}}}}};
    ExtUiSceneReducer::AppliedScenePatch result;
    QString error;
    QVERIFY2(ExtUiSceneReducer::applyScenePatch(
        patch, scene, ExtUiSceneReducer::makePresentationScene(scene),
        1, &result, &error), qPrintable(error));
    const QVariantMap updated = result.scene.value("shell").toMap()
        .value("panels").toList().first().toMap();
    for (auto it = state.cbegin(); it != state.cend(); ++it) {
        QCOMPARE(updated.value(it.key()), it.value());
    }
}

void ExtUiSceneReducerTests::presentationProjectionDropsNativeCatalogRows()
{
    const QVariantMap panel{
        {QStringLiteral("id"), QStringLiteral("left")},
        {QStringLiteral("totalCount"), 30000},
        {QStringLiteral("entries"), QVariantList{
             QVariantMap{{QStringLiteral("name"), QStringLiteral("a")}}}},
        {QStringLiteral("highlightStyles"), QVariantMap{
             {QStringLiteral("hidden"), QVariantMap{}}}},
    };
    const QVariantMap scene{
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("panels"), QVariantList{panel}}}},
    };

    const QVariantMap presentation =
        ExtUiSceneReducer::makePresentationScene(scene);
    const QVariantMap projectedPanel = presentation
        .value(QStringLiteral("shell")).toMap()
        .value(QStringLiteral("panels")).toList().at(0).toMap();
    QCOMPARE(projectedPanel.value(QStringLiteral("id")).toString(),
             QStringLiteral("left"));
    QCOMPARE(projectedPanel.value(QStringLiteral("totalCount")).toInt(),
             30000);
    QVERIFY(!projectedPanel.contains(QStringLiteral("entries")));
    QVERIFY(!projectedPanel.contains(QStringLiteral("highlightStyles")));
}

void ExtUiSceneReducerTests::snapshotMutatesOnlyItsOwnedStream()
{
    QVariantMap scene{
        {QStringLiteral("menus"), QVariantList{
             QVariantMap{{QStringLiteral("id"), QStringLiteral("keep")}}}},
        {QStringLiteral("dialogs"), QVariantList{
             QVariantMap{{QStringLiteral("id"), QStringLiteral("dialog")}}}},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("activePanel"), 1},
             {QStringLiteral("panels"), QVariantList{
                  QVariantMap{{QStringLiteral("side"), 0},
                              {QStringLiteral("id"), QStringLiteral("old")}}}}}},
    };
    const QVariantMap panel{
        {QStringLiteral("side"), 0},
        {QStringLiteral("id"), QStringLiteral("new")},
        {QStringLiteral("entries"), QVariantList{}},
    };
    const QVariantMap snapshot{
        {QStringLiteral("type"), QStringLiteral("panel_catalog_snapshot")},
        {QStringLiteral("state"), QVariantMap{
             {QStringLiteral("side"), 0},
             {QStringLiteral("panel"), panel}}},
    };
    QVariantMap emittedPanel;
    QString error;
    QVERIFY(ExtUiSceneReducer::applyStreamSnapshotPayload(
        QStringLiteral("panel/0"), snapshot, &scene, &emittedPanel, &error));
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(emittedPanel, panel);
    QCOMPARE(scene.value(QStringLiteral("menus")).toList().at(0).toMap()
                 .value(QStringLiteral("id")).toString(),
             QStringLiteral("keep"));
    QCOMPARE(scene.value(QStringLiteral("dialogs")).toList().at(0).toMap()
                 .value(QStringLiteral("id")).toString(),
             QStringLiteral("dialog"));
}

void ExtUiSceneReducerTests::snapshotPayloadTypeMustMatchStream()
{
    QVariantMap scene;
    QVariantMap panel;
    QString error;
    const QVariantMap wrongPayload{
        {QStringLiteral("type"), QStringLiteral("menus_snapshot")},
        {QStringLiteral("state"), QVariantMap{}},
    };
    QVERIFY(!ExtUiSceneReducer::applyStreamSnapshotPayload(
        QStringLiteral("panel/0"), wrongPayload, &scene, &panel, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(scene.isEmpty());
}

void ExtUiSceneReducerTests::selectionPatchUsesLogicalCatalogRows_data()
{
    QTest::addColumn<bool>("paged");
    QTest::addColumn<int>("row");
    QTest::addColumn<QString>("entryId");
    QTest::addColumn<bool>("replace");
    QTest::addColumn<bool>("accepted");

    QTest::newRow("dense-known") << false << 0 << "entry-0" << false << true;
    QTest::newRow("dense-mismatch") << false << 0 << "wrong" << false << false;
    QTest::newRow("dense-out-of-range") << false << 2 << "entry-2" << false << false;
    QTest::newRow("paged-known-logical-row") << true << 500 << "entry-500" << false << true;
    QTest::newRow("paged-before-window") << true << 0 << "entry-0" << false << true;
    QTest::newRow("paged-after-window") << true << 29999 << "entry-29999" << false << true;
    QTest::newRow("paged-known-mismatch") << true << 500 << "wrong" << false << false;
    QTest::newRow("paged-wrong-row-for-known-id") << true << 0 << "entry-500" << false << false;
    QTest::newRow("paged-out-of-range") << true << 30000 << "entry-30000" << false << false;
    QTest::newRow("paged-negative") << true << -1 << "entry-0" << false << false;
    QTest::newRow("paged-empty-id") << true << 500 << "" << false << false;
    QTest::newRow("dense-replace-known") << false << 0 << "entry-0" << true << true;
    QTest::newRow("dense-replace-unknown") << false << 2 << "entry-2" << true << false;
    QTest::newRow("paged-replace-unloaded") << true << 29999 << "entry-29999" << true << true;
}

void ExtUiSceneReducerTests::selectionPatchUsesLogicalCatalogRows()
{
    QFETCH(bool, paged);
    QFETCH(int, row);
    QFETCH(QString, entryId);
    QFETCH(bool, replace);
    QFETCH(bool, accepted);

    QVariantList entries;
    for (int index = paged ? 500 : 0; entries.size() < 2; ++index) {
        entries.push_back(QVariantMap{{"index", index},
            {"entryId", QStringLiteral("entry-%1").arg(index)}, {"selected", false}});
    }
    const QVariantMap panel{{"id", "left"}, {"side", 0},
        {"catalogRevision", 10}, {"selectionRevision", 4},
        {"catalogRowsDeferred", paged}, {"totalCount", paged ? 30000 : 2},
        {"entries", entries}};
    const QVariantMap scene{{"schema", "app"}, {"version", 4},
        {"shell", QVariantMap{{"panels", QVariantList{panel}}}}};
    QVariantMap operation{{"op", replace ? "selection_replace" : "selection_delta"},
        {"side", 0}, {"panelId", "left"}, {"catalogRevision", 10},
        {"baseSelectionRevision", 4}, {"selectionRevision", 5}};
    if (replace) {
        operation.insert("selectedEntryIds", QVariantList{entryId});
    } else {
        operation.insert("changes", QVariantList{QVariantMap{
            {"index", row}, {"entryId", entryId}, {"selected", true}}});
    }
    const QVariantMap patch{{"type", "scene_patch"}, {"schema", "app"},
        {"version", 4}, {"baseRevision", 1}, {"revision", 2},
        {"shell", QVariantMap{{"panels", QVariantList{operation}}}}};
    ExtUiSceneReducer::AppliedScenePatch result;
    QString error;
    const bool applied = ExtUiSceneReducer::applyScenePatch(patch, scene,
        ExtUiSceneReducer::makePresentationScene(scene), 1, &result, &error);
    QVERIFY2(applied == accepted, qPrintable(error));
    if (!accepted) {
        QVERIFY(!error.isEmpty());
        QVERIFY(result.panelPatches.isEmpty());
        return;
    }
    QCOMPARE(result.panelPatches.size(), 1);
    const QVariantMap updated = result.scene.value("shell").toMap()
        .value("panels").toList().first().toMap();
    QCOMPARE(updated.value("selectionRevision").toInt(), 5);
    QCOMPARE(updated.value("entries").toList(), entries);
    QVERIFY(!result.panelPatches.first().value("panel").toMap().contains("entries"));
}

QTEST_GUILESS_MAIN(ExtUiSceneReducerTests)

#include "ExtUiSceneReducerTests.moc"

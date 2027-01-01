#include "ShellStateStore.h"
#include "ExtUiStateStores.h"

#include <QMetaProperty>
#include <QSignalSpy>
#include <QTest>

class ShellStateStoreTests final : public QObject
{
    Q_OBJECT

private slots:
    void equivalentWorkspaceMenuBarKeepsDelegates();
    void extractsOnlyFixedShellRoles();
    void unchangedStateDoesNotInvalidateBindings();
    void surfaceRegistryRejectsCatalogPayloads();
    void compactShellUpdatesPreserveProjection();
    void terminalTogglePreservesPanelProjection();
    void terminalScrollUpdatesOnlyTheWindow();
    void overlayUpdatesDoNotInvalidateSurfaces();
    void dialogUpdatesRetainMenuCursor();
    void staleDialogRevisionDoesNotRestoreOlderGeometry();
    void overlayRevisionIsPublishedAfterDialogPayload();
};

void ShellStateStoreTests::extractsOnlyFixedShellRoles()
{
    ShellStateStore store;
    QSignalSpy commandLineChanged(&store,
                                  &ShellStateStore::commandLineChanged);

    QVariantList catalog;
    catalog.reserve(30000);
    for (int row = 0; row < 30000; ++row) {
        catalog.push_back(QVariantMap{
            {QStringLiteral("name"), QString::number(row)},
            {QStringLiteral("size"), row},
        });
    }
    const QVariantMap commandLine{
        {QStringLiteral("text"), QStringLiteral("dir")},
        {QStringLiteral("visible"), true},
    };
    const QVariantMap shell{
        {QStringLiteral("id"), QStringLiteral("workspace-7")},
        {QStringLiteral("title"), QStringLiteral("Commander")},
        {QStringLiteral("mode"), QStringLiteral("panels")},
        {QStringLiteral("activePanel"), 1},
        {QStringLiteral("showPanels"), true},
        {QStringLiteral("showLeftPanel"), false},
        {QStringLiteral("showRightPanel"), true},
        {QStringLiteral("wide"), true},
        {QStringLiteral("widePanel"), 1},
        {QStringLiteral("terminalActive"), true},
        {QStringLiteral("terminalBusy"), true},
        {QStringLiteral("fallback"), true},
        {QStringLiteral("reason"), QStringLiteral("unsupported")},
        {QStringLiteral("commandLine"), commandLine},
        {QStringLiteral("panels"), QVariantList{
             QVariantMap{{QStringLiteral("side"), 0},
                         {QStringLiteral("entries"), catalog}}}},
    };

    store.applyShell(shell, 42);

    QCOMPARE(store.revision(), 42ULL);
    QCOMPARE(store.id(), QStringLiteral("workspace-7"));
    QCOMPARE(store.title(), QStringLiteral("Commander"));
    QCOMPARE(store.mode(), QStringLiteral("panels"));
    QCOMPARE(store.activePanel(), 1);
    QCOMPARE(store.showPanels(), true);
    QCOMPARE(store.showLeftPanel(), false);
    QCOMPARE(store.showRightPanel(), true);
    QCOMPARE(store.wide(), true);
    QCOMPARE(store.widePanel(), 1);
    QCOMPARE(store.terminalActive(), true);
    QCOMPARE(store.terminalBusy(), true);
    QCOMPARE(store.fallback(), true);
    QCOMPARE(store.fallbackReason(), QStringLiteral("unsupported"));
    QCOMPARE(store.commandLine(), commandLine);
    QCOMPARE(commandLineChanged.count(), 1);

    // Catalogs are intentionally absent from the store's static and dynamic
    // property surfaces, so QML bindings cannot accidentally retain them.
    QCOMPARE(store.metaObject()->indexOfProperty("panels"), -1);
    QCOMPARE(store.dynamicPropertyNames().size(), 0);
}

void ShellStateStoreTests::unchangedStateDoesNotInvalidateBindings()
{
    ShellStateStore store;
    const QVariantMap shell{
        {QStringLiteral("id"), QStringLiteral("same")},
        {QStringLiteral("activePanel"), 0},
        {QStringLiteral("commandLine"),
         QVariantMap{{QStringLiteral("text"), QStringLiteral("x")}}},
    };
    store.applyShell(shell, 1);

    QSignalSpy identityChanged(&store, &ShellStateStore::identityChanged);
    QSignalSpy activePanelChanged(&store,
                                  &ShellStateStore::activePanelChanged);
    QSignalSpy commandLineChanged(&store,
                                  &ShellStateStore::commandLineChanged);
    QSignalSpy revisionChanged(&store, &ShellStateStore::revisionChanged);

    store.applyShell(shell, 1);
    QCOMPARE(identityChanged.count(), 0);
    QCOMPARE(activePanelChanged.count(), 0);
    QCOMPARE(commandLineChanged.count(), 0);
    QCOMPARE(revisionChanged.count(), 0);

    QVariantMap next = shell;
    next.insert(QStringLiteral("commandLine"),
                QVariantMap{{QStringLiteral("text"), QStringLiteral("xy")}});
    store.applyShell(next, 2);
    QCOMPARE(identityChanged.count(), 0);
    QCOMPARE(activePanelChanged.count(), 0);
    QCOMPARE(commandLineChanged.count(), 1);
    QCOMPARE(revisionChanged.count(), 1);
}

void ShellStateStoreTests::surfaceRegistryRejectsCatalogPayloads()
{
    QVariantList entries;
    entries.reserve(30000);
    for (int row = 0; row < 30000; ++row) {
        entries.push_back(QVariantMap{
            {QStringLiteral("name"), QString::number(row)},
        });
    }
    const QVariantMap panel{
        {QStringLiteral("id"), QStringLiteral("left")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("entries"), entries},
        {QStringLiteral("highlightStyles"), QVariantMap{
             {QStringLiteral("hidden"), QVariantMap{}}}},
    };
    SurfaceRegistry registry;
    registry.applyShell(QVariantMap{
        {QStringLiteral("kind"), QStringLiteral("shell")},
        {QStringLiteral("panels"), QVariantList{panel}},
    }, 7);

    const QVariantMap storedPanel = registry.shell().value(
        QStringLiteral("panels")).toList().constFirst().toMap();
    QCOMPARE(storedPanel.value(QStringLiteral("id")).toString(),
             QStringLiteral("left"));
    QVERIFY(!storedPanel.contains(QStringLiteral("entries")));
    QVERIFY(!storedPanel.contains(QStringLiteral("highlightStyles")));
    QCOMPARE(registry.dynamicPropertyNames().size(), 0);
}

void ShellStateStoreTests::compactShellUpdatesPreserveProjection()
{
    SurfaceRegistry registry;
    QVariantMap shell{{"id", "shell"}, {"activePanel", 0}, {"title", "left"}};
    registry.applyShell(shell, 1);
    QSignalSpy changes(&registry, &SurfaceRegistry::shellChanged);
    shell["activePanel"] = 1;
    shell["title"] = "right";

    registry.applyCompactShell(shell, 2);
    QCOMPARE(changes.size(), 0);
    QCOMPARE(registry.shell(), shell);
    QCOMPARE(registry.shellRevision(), quint64(2));

    shell["wide"] = true;
    registry.applyCompactShell(shell, 3);
    QCOMPARE(changes.size(), 1);
    QCOMPARE(registry.shell(), shell);
}

void ShellStateStoreTests::terminalTogglePreservesPanelProjection()
{
    SurfaceRegistry registry;
    QVariantMap shell{{"id", "workspace"}, {"terminalActive", false},
                      {"showPanels", true}, {"mode", "panels"}};
    registry.applyShell(shell, 1);
    QSignalSpy shellChanges(&registry, &SurfaceRegistry::shellChanged);
    QSignalSpy terminalChanges(&registry, &SurfaceRegistry::terminalPresentationChanged);
    shell["terminalActive"] = true;
    shell["showPanels"] = false;
    shell["mode"] = "terminal";
    shell["terminal"] = QVariantMap{{"id", "log"}};
    registry.applyShell(shell, 2, true);
    QCOMPARE(shellChanges.size(), 0);
    QCOMPARE(terminalChanges.size(), 1);
    QCOMPARE(registry.shell(), shell);

    shell["wide"] = true;
    registry.applyShell(shell, 3, true);
    QCOMPARE(shellChanges.size(), 1);
    QCOMPARE(terminalChanges.size(), 1);
}

void ShellStateStoreTests::terminalScrollUpdatesOnlyTheWindow()
{
    SurfaceRegistry registry;
    const QVariantMap row{{"visualRow", 4}, {"text", "command output"}};
    QVariantMap terminal{{"id", "log"}, {"altScreen", false}, {"windowGeneration", 1},
                         {"scrollUnit", "rows"}, {"windowRows", QVariantList{row}}};
    QVariantMap shell{{"id", "workspace"}, {"terminalActive", true}, {"terminal", terminal}};
    registry.applyShell(shell, 1);
    const auto previousPublication = registry.terminalMetadata().value("nativeWindowRevision").toULongLong();
    QSignalSpy shellChanges(&registry, &SurfaceRegistry::shellChanged);
    QSignalSpy presentationChanges(&registry, &SurfaceRegistry::terminalPresentationChanged);
    QSignalSpy windowChanges(&registry, &SurfaceRegistry::terminalWindowChanged);

    terminal["windowGeneration"] = 2;
    shell["terminal"] = terminal;
    registry.applyShell(shell, 2);
    QCOMPARE(shellChanges.size(), 0);
    QCOMPARE(presentationChanges.size(), 0);
    QCOMPARE(windowChanges.size(), 1);
    const auto metadata = windowChanges.constFirst().constFirst().toMap();
    QCOMPARE(metadata.value("windowGeneration"), 2);
    QVERIFY(!metadata.contains("windowRows"));
    QVERIFY(metadata.value("nativeWindowRows").toBool());
    const auto publication = metadata.value("nativeWindowRevision").toULongLong();
    QVERIFY(!registry.documentWindowCoordinates("log", previousPublication, true).isValid());
    QCOMPARE(registry.documentWindowCoordinates("log", publication, true).toList(), QVariantList{4});
    DocumentRowsModel rows;
    rows.ensureCapacity(8, true);
    QCOMPARE(registry.replaceDocumentWindow(&rows, "log", publication, 4, 0, 0,
                                            false, true, true), 1);
    QCOMPARE(rows.get(4).value("rowData").toMap(), row);
    QCOMPARE(registry.shell(), shell);

    terminal["altScreen"] = true;
    shell["terminal"] = terminal;
    registry.applyShell(shell, 3);
    QCOMPARE(shellChanges.size(), 1);
    QCOMPARE(windowChanges.size(), 1);
}

void ShellStateStoreTests::overlayUpdatesDoNotInvalidateSurfaces()
{
    SurfaceRegistry surfaces;
    surfaces.applyShell(QVariantMap{
        {QStringLiteral("id"), QStringLiteral("shell")},
    }, 1);
    QSignalSpy shellChanged(&surfaces, &SurfaceRegistry::shellChanged);

    OverlayStateStore overlays;
    overlays.applyMenuState(QVariantMap{
        {QStringLiteral("menuBar"), QVariantMap{
             {QStringLiteral("visible"), true}}},
        {QStringLiteral("menus"), QVariantList{QVariantMap{
             {QStringLiteral("id"), QStringLiteral("drives")}}}},
    }, 1, false);
    overlays.applyDialogsState(QVariantMap{
        {QStringLiteral("dialogs"), QVariantList{QVariantMap{
             {QStringLiteral("id"), QStringLiteral("confirm")}}}},
    }, 1);

    QCOMPARE(shellChanged.count(), 0);
    QCOMPARE(surfaces.shell().value(QStringLiteral("id")).toString(),
             QStringLiteral("shell"));
    QCOMPARE(overlays.commandMenus().size(), 1);
    QCOMPARE(overlays.dialogs().size(), 1);
}

void ShellStateStoreTests::dialogUpdatesRetainMenuCursor()
{
    OverlayStateStore overlays;
    QVariantMap menu{{"id", "drives"}, {"selected", 0}, {"top", 0}};
    overlays.applyMenuState({{"menus", QVariantList{menu}}}, 1, false);
    QSignalSpy structureChanged(&overlays, &OverlayStateStore::commandMenusChanged);
    menu["selected"] = 6;
    menu["top"] = 2;
    overlays.applyMenuState({{"menus", QVariantList{menu}}}, 2, true);
    overlays.applyDialogsState({{"dialogs", QVariantList{QVariantMap{{"id", "assign-key"}}}}}, 1);
    QCOMPARE(overlays.commandMenus(), QVariantList{menu});
    overlays.applyDialogsState({}, 2);
    QCOMPARE(overlays.commandMenus(), QVariantList{menu});
    QCOMPARE(structureChanged.count(), 0);
}

void ShellStateStoreTests::staleDialogRevisionDoesNotRestoreOlderGeometry()
{
    OverlayStateStore overlays;
    const auto dialogAt = [](int x, int y, int w, int h) {
        return QVariantMap{
            {QStringLiteral("id"), QStringLiteral("panel-settings")},
            {QStringLiteral("x"), x},
            {QStringLiteral("y"), y},
            {QStringLiteral("w"), w},
            {QStringLiteral("h"), h},
        };
    };

    overlays.applyDialogsState(QVariantMap{
        {QStringLiteral("dialogs"), QVariantList{dialogAt(10, 4, 60, 25)}}},
        10);
    QSignalSpy dialogsChanged(&overlays, &OverlayStateStore::dialogsChanged);
    QSignalSpy revisionChanged(&overlays,
                               &OverlayStateStore::dialogRevisionChanged);

    overlays.applyDialogsState(QVariantMap{
        {QStringLiteral("dialogs"), QVariantList{dialogAt(2, 1, 40, 15)}}},
        9);

    QCOMPARE(overlays.dialogRevision(), 10ULL);
    const QVariantMap stored = overlays.dialogs().constFirst().toMap();
    QCOMPARE(stored.value(QStringLiteral("x")).toInt(), 10);
    QCOMPARE(stored.value(QStringLiteral("y")).toInt(), 4);
    QCOMPARE(stored.value(QStringLiteral("w")).toInt(), 60);
    QCOMPARE(stored.value(QStringLiteral("h")).toInt(), 25);
    QCOMPARE(dialogsChanged.count(), 0);
    QCOMPARE(revisionChanged.count(), 0);
}

void ShellStateStoreTests::overlayRevisionIsPublishedAfterDialogPayload()
{
    OverlayStateStore overlays;
    const QVariantMap dialog{
        {QStringLiteral("id"), QStringLiteral("panel-settings")},
    };
    bool openingRevisionSawPayload = false;
    bool closingRevisionSawEmpty = false;
    QObject::connect(&overlays, &OverlayStateStore::dialogRevisionChanged,
                     [&]() {
                         if (overlays.dialogRevision() == 1) {
                             openingRevisionSawPayload =
                                 overlays.dialogs().size() == 1;
                         } else if (overlays.dialogRevision() == 2) {
                             closingRevisionSawEmpty =
                                 overlays.dialogs().isEmpty();
                         }
                     });

    overlays.applyDialogsState({
        {QStringLiteral("dialogs"), QVariantList{dialog}},
    }, 1);
    overlays.applyDialogsState({
        {QStringLiteral("dialogs"), QVariantList{}},
    }, 2);

    QVERIFY(openingRevisionSawPayload);
    QVERIFY(closingRevisionSawEmpty);
}

void ShellStateStoreTests::equivalentWorkspaceMenuBarKeepsDelegates()
{
    OverlayStateStore overlays;
    QVariantMap bar{
        {QStringLiteral("id"), QStringLiteral("workspace-one-bar")},
        {QStringLiteral("active"), false},
        {QStringLiteral("items"), QVariantList{QVariantMap{
            {QStringLiteral("index"), 0}, {QStringLiteral("text"), "Files"},
            {QStringLiteral("checked"), false}}}},
    };
    overlays.applyMenuState({{"menuBar", bar}}, 1, false);
    QSignalSpy changed(&overlays, &OverlayStateStore::menuBarChanged);
    bar.insert("id", "workspace-two-bar");
    overlays.applyMenuState({{"menuBar", bar}}, 2, false);
    QCOMPARE(changed.count(), 0);
    QCOMPARE(overlays.menuBar().value("id").toString(), QString("workspace-two-bar"));
    bar.insert("active", true);
    overlays.applyMenuState({{"menuBar", bar}}, 3, false);
    QCOMPARE(changed.count(), 1);
    bar.insert("items", QVariantList{QVariantMap{{"index", 0}, {"text", "Files"}, {"checked", true}}});
    overlays.applyMenuState({{"menuBar", bar}}, 4, false);
    QCOMPARE(changed.count(), 2);
}

QTEST_GUILESS_MAIN(ShellStateStoreTests)

#include "ShellStateStoreTests.moc"

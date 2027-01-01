#include "QtShellController.h"

#include "ExtUiSceneReducer.h"

#include <QMetaType>
#include <QSet>

using namespace ExtUiSceneReducer;

namespace
{
QVariantMap rootState(const QVariantMap &scene,
                      std::initializer_list<const char *> keys)
{
    QVariantMap state;
    for (const char *key : keys) {
        const QString name = QString::fromLatin1(key);
        if (scene.contains(name)) {
            state.insert(name, scene.value(name));
        }
    }
    return state;
}

QVariantMap projectChromeState(const QVariantMap &scene)
{
    return rootState(scene, {"schema", "version", "width", "height",
                             "presentation", "qmlIconSet", "fileGroupIconCatalog", "keyBar",
                             "toast"});
}

QVariantMap projectWorkspaceState(const QVariantMap &scene)
{
    return rootState(scene, {"activeScreen", "workspaceCount",
                             "workspaceTabs"});
}

QVariantMap menuState(const QVariantMap &scene)
{
    return rootState(scene, {"menuBar", "menus"});
}

QVariantMap dialogState(const QVariantMap &scene)
{
    return rootState(scene, {"dialogs"});
}

QSet<QString> mapPatchKeys(const QVariant &patchValue)
{
    QSet<QString> keys;
    if (patchValue.metaType().id() != QMetaType::QVariantMap) {
        return keys;
    }
    const QVariantMap patch = patchValue.toMap();
    const QVariantMap set = patch.value(QStringLiteral("set")).toMap();
    for (auto it = set.cbegin(); it != set.cend(); ++it) {
        keys.insert(it.key());
    }
    for (const QVariant &key : patch.value(
             QStringLiteral("clear")).toList()) {
        keys.insert(key.toString());
    }
    return keys;
}

bool intersects(const QSet<QString> &left,
                std::initializer_list<const char *> right)
{
    for (const char *key : right) {
        if (left.contains(QString::fromLatin1(key))) {
            return true;
        }
    }
    return false;
}

QVariantMap chromeStoreState(const ChromeStateStore *store)
{
    return {
        {QStringLiteral("schema"), store->schema()},
        {QStringLiteral("version"), store->version()},
        {QStringLiteral("width"), store->width()},
        {QStringLiteral("height"), store->height()},
        {QStringLiteral("presentation"), store->presentation()},
        {QStringLiteral("qmlIconSet"), store->qmlIconSet()},
        {QStringLiteral("fileGroupIconCatalog"), store->fileGroupIconCatalog()},
        {QStringLiteral("keyBar"), store->keyBar()},
        {QStringLiteral("toast"), store->toast()},
    };
}

QVariantMap workspaceStoreState(const WorkspaceStateStore *store)
{
    return {
        {QStringLiteral("activeScreen"), store->activeScreen()},
        {QStringLiteral("workspaceCount"), store->workspaceCount()},
        {QStringLiteral("workspaceTabs"), store->tabs()},
    };
}

QVariantMap menuStoreState(const OverlayStateStore *store)
{
    return {
        {QStringLiteral("menuBar"), store->menuBar()},
        {QStringLiteral("menus"), store->commandMenus()},
    };
}

void mergeMap(QVariantMap *target, const QVariantMap &source)
{
    for (auto it = source.cbegin(); it != source.cend(); ++it) {
        target->insert(it.key(), it.value());
    }
}

void replaceOrAppendPanel(QVariantMap *shell, int side,
                          const QVariantMap &panel)
{
    QVariantList panels = shell->value(QStringLiteral("panels")).toList();
    for (qsizetype index = 0; index < panels.size(); ++index) {
        const QVariantMap current = panels.at(index).toMap();
        bool declaredSideOK = false;
        const int declaredSide = current.value(QStringLiteral("side"))
                                     .toInt(&declaredSideOK);
        if ((declaredSideOK ? declaredSide : static_cast<int>(index)) == side) {
            panels[index] = panel;
            shell->insert(QStringLiteral("panels"), panels);
            return;
        }
    }
    panels.push_back(panel);
    shell->insert(QStringLiteral("panels"), panels);
}

void applyDocumentPatch(SurfaceRegistry *registry,
                        const AppliedScenePatch &applied)
{
    const QVariantMap document = applied.scene.value(
        QStringLiteral("surface")).toMap();
    if (applied.rootKeys.contains(QStringLiteral("surface"))) {
        registry->applyDocument(document, applied.revision);
        return;
    }
    if (applied.surfaceKeys.isEmpty()) {
        return;
    }

    const QSet<QString> stateKeys{
        QStringLiteral("pointerReleaseId"),
        QStringLiteral("cursorLine"), QStringLiteral("cursorPos"),
        QStringLiteral("cursorVisualRow"), QStringLiteral("cursorVisualColumn"),
        QStringLiteral("cursorVisible"), QStringLiteral("cursorShape"),
        QStringLiteral("cursorAbsoluteRow"),
        QStringLiteral("cursorAbsoluteColumn"), QStringLiteral("selection"),
        QStringLiteral("selectionAnchorRow"),
        QStringLiteral("selectionAnchorColumn"),
        QStringLiteral("selectionForeground"),
        QStringLiteral("selectionBackground"),
        QStringLiteral("selectionBold"),
        QStringLiteral("selectionUnderline"),
        QStringLiteral("selectionStrikeout"), QStringLiteral("secondaryCarets"), QStringLiteral("topBarRight"),
    };
    QSet<QString> contentKeys = applied.surfaceKeys;
    contentKeys.subtract(stateKeys);
    if (contentKeys.isEmpty())
        registry->applyDocumentState(document, applied.revision);
    else
        registry->applyDocument(document, applied.revision);
}
}

QVariantMap QtShellController::streamReducerScene(
    const QString &streamId) const
{
    QVariantMap scene = chromeStoreState(m_chromeState);
    mergeMap(&scene, workspaceStoreState(m_workspaceState));
    mergeMap(&scene, menuStoreState(m_overlayState));
    scene.insert(QStringLiteral("dialogs"), m_overlayState->dialogs());
    if (streamId == QStringLiteral("operations")) {
        scene.insert(QStringLiteral("operationsQueue"),
                     m_surfaceRegistry->operationsQueue());
    }
    if (streamId.startsWith(QStringLiteral("document/"))) {
        scene.insert(QStringLiteral("surface"), m_surfaceRegistry->document());
    }

    QVariantMap shell = m_surfaceRegistry->shell();
    if (shell.isEmpty()) {
        shell = {
            {QStringLiteral("id"), m_shellState->id()},
            {QStringLiteral("title"), m_shellState->title()},
            {QStringLiteral("mode"), m_shellState->mode()},
            {QStringLiteral("activePanel"), m_shellState->activePanel()},
            {QStringLiteral("showPanels"), m_shellState->showPanels()},
            {QStringLiteral("showLeftPanel"),
             m_shellState->showLeftPanel()},
            {QStringLiteral("showRightPanel"),
             m_shellState->showRightPanel()},
            {QStringLiteral("wide"), m_shellState->wide()},
            {QStringLiteral("widePanel"), m_shellState->widePanel()},
            {QStringLiteral("terminalActive"),
             m_shellState->terminalActive()},
            {QStringLiteral("terminalBusy"),
             m_shellState->terminalBusy()},
            {QStringLiteral("fallback"), m_shellState->fallback()},
            {QStringLiteral("reason"), m_shellState->fallbackReason()},
        };
    }
    shell.insert(QStringLiteral("commandLine"),
                 m_commandLineState->frame());
    const bool panelStream = streamId.startsWith(QStringLiteral("panel/"))
        || streamId.startsWith(QStringLiteral("panel-id/"));
    if (panelStream || streamId == QStringLiteral("shell")) {
        for (int side = 0; side < 2; ++side) {
            const QVariantMap panel = panelCatalogSnapshot(side);
            if (!panel.isEmpty()) {
                // Catalog updates travel independently of shell chrome.
                // A later shell patch resets QML's compact overrides, so its
                // base must carry the current completion flags and revision.
                // Shell patches still retain no catalog rows.
                replaceOrAppendPanel(&shell, side, panelStream
                    ? panel : withoutNativePanelPayload(panel));
            }
        }
    }
    scene.insert(QStringLiteral("shell"), shell);
    scene.insert(QStringLiteral("schema"), QStringLiteral("app"));
    scene.insert(QStringLiteral("version"), 4);
    return scene;
}

void QtShellController::commitTypedScenePatch(
    const QString &streamId, const AppliedScenePatch &applied)
{
    const qulonglong revision = applied.revision;
    if (intersects(applied.rootKeys,
                   {"schema", "version", "width", "height",
                    "presentation", "qmlIconSet", "fileGroupIconCatalog", "keyBar", "toast"})) {
        m_chromeState->applyState(projectChromeState(applied.scene), revision);
    }
    if (intersects(applied.rootKeys,
                   {"activeScreen", "workspaceCount", "workspaceTabs"})) {
        m_workspaceState->applyState(projectWorkspaceState(applied.scene),
                                     revision);
    }
    if (intersects(applied.rootKeys, {"menuBar", "menus"})) {
        // A scene patch can be carried by a stream whose payload also
        // contains a bounded menu projection (for example a legacy popup
        // transaction). Only the menus stream owns menuRevision; using the
        // carrier revision here would make a later real menu update look
        // stale. Keep the payload, but retain the menu stream's revision.
        const qulonglong menuRevision = streamId == QStringLiteral("menus")
            ? revision : m_overlayState->menuRevision();
        m_overlayState->applyMenuState(menuState(applied.scene),
                                       menuRevision, true);
    }
    if (applied.rootKeys.contains(QStringLiteral("dialogs"))) {
        // Dialogs have the same ownership rule as menus. This matters when
        // an older Go peer bundles dialogs with a menu patch: the payload is
        // still useful, but that menu revision must not poison the dialogs
        // stream's ordering guard.
        const qulonglong dialogRevision = streamId
                                                == QStringLiteral("dialogs")
            ? revision : m_overlayState->dialogRevision();
        m_overlayState->applyDialogsState(dialogState(applied.scene),
                                          dialogRevision);
    }
    if (applied.rootKeys.contains(QStringLiteral("operationsQueue"))) {
        m_surfaceRegistry->applyOperationsQueue(
            applied.scene.value(QStringLiteral("operationsQueue")).toMap(),
            revision);
    }

    const bool rootShell = applied.rootKeys.contains(
        QStringLiteral("shell"));
    if (rootShell || !applied.shellKeys.isEmpty()) {
        const QVariantMap shell = applied.scene.value(
            QStringLiteral("shell")).toMap();
        m_shellState->applyShell(shell, revision);
        if (rootShell
            || applied.shellKeys.contains(QStringLiteral("commandLine"))) {
            m_commandLineState->applyFrame(
                shell.value(QStringLiteral("commandLine")).toMap(),
                revision);
        }
        // Go may attach shell fields to the first affected panel stream.
        // Layout/surface changes must reach QML regardless of their envelope's
        // stream. Title, activation and command-line changes already have
        // compact projections and must not reset the retained panel surface.
        QSet<QString> surfaceKeys = applied.shellKeys;
        surfaceKeys.remove(QStringLiteral("title"));
        surfaceKeys.remove(QStringLiteral("activePanel"));
        surfaceKeys.remove(QStringLiteral("commandLine"));
        if (rootShell || streamId == QStringLiteral("shell")
            || !surfaceKeys.isEmpty()) {
            m_surfaceRegistry->applyShell(shell, revision,
                !rootShell && surfaceKeys.contains(QStringLiteral("terminalActive")));
        }
    }
    applyDocumentPatch(m_surfaceRegistry, applied);

    QSet<int> changedPanelSides;
    for (const QVariantMap &panel : applied.catalogPanels) {
        changedPanelSides.insert(panel.value(QStringLiteral("side")).toInt());
    }
    for (const QVariantMap &append : applied.catalogAppends) {
        changedPanelSides.insert(append.value(QStringLiteral("side")).toInt());
    }
    for (const QVariantMap &patch : applied.panelPatches) {
        changedPanelSides.insert(patch.value(QStringLiteral("side")).toInt());
    }
    for (int side : changedPanelSides) {
        QVariantMap panel;
        if (side >= 0 && side < 2
            && shellPanelAtSide(applied.scene, side, &panel)) {
            storePanelCatalogSnapshot(side, panel);
        }
    }
}

void QtShellController::storePanelCatalogSnapshot(
    int side, const QVariantMap &panel)
{
    if (side < 0 || side >= static_cast<int>(m_panelCatalogSnapshots.size())
        || panel.isEmpty()) {
        return;
    }
    m_panelCatalogSnapshots[static_cast<size_t>(side)] = panel;
    // Catalog signals are intentionally separate from shellChanged so normal
    // navigation does not invalidate both panel trees. Still advance the
    // retained row-free shell backing: QML construction may occur after the
    // compact signal, and must then observe this authoritative descriptor.
    m_surfaceRegistry->adoptShellPanelDescriptor(side, panel);
}

void QtShellController::applyCompactFieldsToTypedState(
    const QVariantMap &message, int activePanel, qulonglong revision,
    bool replacePanelDescriptor, const QVariantMap &panel)
{
    QVariantMap shell = m_surfaceRegistry->shell();
    shell.insert(QStringLiteral("activePanel"), activePanel);
    if (message.contains(QStringLiteral("shellTitle"))) {
        shell.insert(QStringLiteral("title"),
                     message.value(QStringLiteral("shellTitle")));
    }
    if (message.contains(QStringLiteral("commandLine"))) {
        shell.insert(QStringLiteral("commandLine"),
                     message.value(QStringLiteral("commandLine")));
        m_commandLineState->applyFrame(
            message.value(QStringLiteral("commandLine")).toMap(), revision);
    }
    if (replacePanelDescriptor && !panel.isEmpty()) {
        const int side = panel.value(QStringLiteral("side")).toInt();
        replaceOrAppendPanel(&shell, side, withoutNativePanelPayload(panel));
    }
    for (int side = 0; side < 2; ++side) {
        const QVariantMap &catalog =
            m_panelCatalogSnapshots[static_cast<size_t>(side)];
        if (!catalog.isEmpty()) {
            replaceOrAppendPanel(&shell, side,
                                 withoutNativePanelPayload(catalog));
        }
    }
    QVariantList descriptors = shell.value(QStringLiteral("panels")).toList();
    for (qsizetype index = 0; index < descriptors.size(); ++index) {
        QVariantMap descriptor = descriptors.at(index).toMap();
        bool sideOK = false;
        const int side = descriptor.value(QStringLiteral("side"))
                             .toInt(&sideOK);
        descriptor.insert(QStringLiteral("active"),
                          (sideOK ? side : static_cast<int>(index))
                              == activePanel);
        descriptors[index] = descriptor;
    }
    shell.insert(QStringLiteral("panels"), descriptors);
    m_shellState->applyShell(shell, revision);
    if (!replacePanelDescriptor) {
        m_surfaceRegistry->applyCompactShell(shell, revision);
    }

    if (message.contains(QStringLiteral("keyBar"))) {
        QVariantMap chrome = chromeStoreState(m_chromeState);
        chrome.insert(QStringLiteral("keyBar"), message.value(QStringLiteral("keyBar")));
        m_chromeState->applyState(chrome, m_chromeState->revision());
    }
    if (message.contains(QStringLiteral("workspaceTabs"))) {
        QVariantMap workspaces = workspaceStoreState(m_workspaceState);
        workspaces.insert(QStringLiteral("workspaceTabs"),
                          message.value(QStringLiteral("workspaceTabs")));
        m_workspaceState->applyState(workspaces, m_workspaceState->revision());
    }
    if (message.contains(QStringLiteral("menus"))) {
        QVariantMap menus = menuStoreState(m_overlayState);
        menus.insert(QStringLiteral("menus"),
                     message.value(QStringLiteral("menus")));
        // Compact panel frames are not menu-stream revisions. Keep their
        // bounded menu payload useful without poisoning menu ordering.
        m_overlayState->applyMenuState(menus, m_overlayState->menuRevision(),
                                       true);
    }
}

void QtShellController::synchronizeAllTypedState(
    qulonglong revision, bool allowMenuStateOnlyUpdate)
{
    m_chromeState->applyState(projectChromeState(m_scene), revision);
    m_workspaceState->applyState(projectWorkspaceState(m_scene), revision);
    m_overlayState->applyMenuState(menuState(m_scene), revision,
                                   allowMenuStateOnlyUpdate);
    m_overlayState->applyDialogsState(dialogState(m_scene), revision);
    const QVariantMap shell = m_scene.value(
        QStringLiteral("shell")).toMap();
    m_shellState->applyShell(shell, revision);
    m_commandLineState->applyFrame(shell.value(
        QStringLiteral("commandLine")).toMap(), revision);
    m_surfaceRegistry->applyShell(shell, revision);
    m_surfaceRegistry->applyDocument(m_scene.value(
        QStringLiteral("surface")).toMap(), revision);
    m_surfaceRegistry->applyOperationsQueue(m_scene.value(
        QStringLiteral("operationsQueue")).toMap(), revision);
}

void QtShellController::synchronizeTypedState(
    const QString &messageType, const QVariantMap &message,
    const ExtUiProtocol::Envelope &envelope, bool hasSemanticEnvelope)
{
    if (!hasSemanticEnvelope) {
        synchronizeLegacyTypedState(
            messageType, message,
            qMax(m_sceneRevision, m_panelActivationRevision));
        return;
    }
    synchronizeTypedStreamOwnedState(messageType, message, envelope);
    if (messageType == QStringLiteral("scene_patch")) {
        synchronizeTypedCrossStreamPatch(message, envelope);
    }
}

void QtShellController::synchronizeLegacyTypedState(
    const QString &messageType, const QVariantMap &message,
    qulonglong revision)
{
    if (messageType == QStringLiteral("scene")
        || messageType == QStringLiteral("scene_patch")) {
        synchronizeAllTypedState(
            revision, messageType == QStringLiteral("scene_patch"));
        return;
    }
    const QVariantMap shell = m_scene.value(
        QStringLiteral("shell")).toMap();
    if (messageType == QStringLiteral("command_line")) {
        m_commandLineState->applyFrame(shell.value(
            QStringLiteral("commandLine")).toMap(), revision);
        m_overlayState->applyMenuState(menuState(m_scene), revision, true);
        return;
    }
    if (messageType != QStringLiteral("panel_chrome")
        && messageType != QStringLiteral("panel_activation")
        && messageType != QStringLiteral("panel_catalog")) {
        return;
    }
    m_shellState->applyShell(shell, revision);
    if (message.contains(QStringLiteral("keyBar")))
        m_chromeState->applyState(projectChromeState(m_scene), m_chromeState->revision());
    if (message.contains(QStringLiteral("workspaceTabs")))
        m_workspaceState->applyState(projectWorkspaceState(m_scene), m_workspaceState->revision());
    if (messageType != QStringLiteral("panel_catalog")) {
        m_surfaceRegistry->applyShell(shell, revision);
    }
    if (message.contains(QStringLiteral("commandLine"))) {
        m_commandLineState->applyFrame(shell.value(
            QStringLiteral("commandLine")).toMap(), revision);
    }
}

void QtShellController::synchronizeTypedStreamOwnedState(
    const QString &messageType, const QVariantMap &message,
    const ExtUiProtocol::Envelope &envelope)
{
    const qulonglong revision = envelope.revision;
    const QString &stream = envelope.streamId;
    if (stream == QStringLiteral("chrome")) {
        m_chromeState->applyState(projectChromeState(m_scene), revision);
    } else if (stream == QStringLiteral("workspaces")) {
        m_workspaceState->applyState(projectWorkspaceState(m_scene), revision);
    } else if (stream == QStringLiteral("menus")) {
        m_overlayState->applyMenuState(menuState(m_scene), revision,
                                       messageType
                                           == QStringLiteral("scene_patch"));
    } else if (stream == QStringLiteral("dialogs")) {
        m_overlayState->applyDialogsState(dialogState(m_scene), revision);
    } else if (stream == QStringLiteral("operations")) {
        m_surfaceRegistry->applyOperationsQueue(m_scene.value(
            QStringLiteral("operationsQueue")).toMap(), revision);
    } else if (stream == QStringLiteral("command-line")) {
        const QVariantMap shell = m_scene.value(
            QStringLiteral("shell")).toMap();
        m_commandLineState->applyFrame(shell.value(
            QStringLiteral("commandLine")).toMap(), revision);
        if (message.contains(QStringLiteral("menus"))) {
            // A command-line frame may carry a compact menu projection for
            // legacy peers. Its envelope belongs to command-line, so it
            // must not advance the independent menus stream revision.
            m_overlayState->applyMenuState(menuState(m_scene),
                                           m_overlayState->menuRevision(),
                                           true);
        }
    } else if (stream == QStringLiteral("shell")) {
        const QVariantMap shell = m_scene.value(
            QStringLiteral("shell")).toMap();
        m_shellState->applyShell(shell, revision);
        m_surfaceRegistry->applyShell(shell, revision);
        if (message.contains(QStringLiteral("commandLine"))) {
            m_commandLineState->applyFrame(shell.value(
                QStringLiteral("commandLine")).toMap(), revision);
        }
    } else if (stream.startsWith(QStringLiteral("document/"))
               && messageType != QStringLiteral("scene_patch")) {
        m_surfaceRegistry->applyDocument(m_scene.value(
            QStringLiteral("surface")).toMap(), revision);
    } else if ((stream.startsWith(QStringLiteral("panel/"))
                || stream.startsWith(QStringLiteral("panel-id/")))
               && messageType == QStringLiteral("scene_patch")
               && !mapPatchKeys(message.value(
                       QStringLiteral("shell"))).isEmpty()) {
        // Panel operations can carry a tiny shell title/layout delta. Fixed
        // shell roles may consume it, but the surface registry deliberately
        // keeps its previous row-free panel descriptors until the shell
        // stream commits, avoiding panel-wide QML invalidation per cursor.
        m_shellState->applyShell(m_scene.value(
            QStringLiteral("shell")).toMap(), revision);
    } else if ((stream.startsWith(QStringLiteral("panel/"))
                || stream.startsWith(QStringLiteral("panel-id/")))
               && message.contains(QStringLiteral("commandLine"))) {
        m_commandLineState->applyFrame(m_scene.value(
            QStringLiteral("shell")).toMap().value(
                QStringLiteral("commandLine")).toMap(), revision);
    }
}

void QtShellController::synchronizeTypedCrossStreamPatch(
    const QVariantMap &message, const ExtUiProtocol::Envelope &envelope)
{
    const qulonglong revision = envelope.revision;
    const QString &stream = envelope.streamId;
    const QSet<QString> rootKeys = mapPatchKeys(message.value(
        QStringLiteral("root")));
    if (intersects(rootKeys, {"schema", "version", "width", "height",
                              "presentation", "qmlIconSet", "fileGroupIconCatalog", "keyBar",
                              "toast"})
        && stream != QStringLiteral("chrome")) {
        m_chromeState->applyState(projectChromeState(m_scene), revision);
    }
    if (intersects(rootKeys, {"activeScreen", "workspaceCount",
                              "workspaceTabs"})
        && stream != QStringLiteral("workspaces")) {
        m_workspaceState->applyState(projectWorkspaceState(m_scene), revision);
    }
    if (intersects(rootKeys, {"menuBar", "menus"})
        && stream != QStringLiteral("menus")) {
        m_overlayState->applyMenuState(menuState(m_scene),
                                       m_overlayState->menuRevision(), true);
    }
    if (rootKeys.contains(QStringLiteral("dialogs"))
        && stream != QStringLiteral("dialogs")) {
        m_overlayState->applyDialogsState(dialogState(m_scene),
                                          m_overlayState->dialogRevision());
    }
    if (rootKeys.contains(QStringLiteral("operationsQueue"))
        && stream != QStringLiteral("operations")) {
        m_surfaceRegistry->applyOperationsQueue(m_scene.value(
            QStringLiteral("operationsQueue")).toMap(), revision);
    }
}

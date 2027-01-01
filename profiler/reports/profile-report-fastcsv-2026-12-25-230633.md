# Первое открытие CSV в Quick View

F4 для Windows, Qt 6.11.1, масштаб 175 %. Профиль QML `logic`. В окне с двумя панелями скрипт отправил Ctrl+Q для выбранного файла CSV (4 783 байта). В запись вошло одно открытие. Запуск приложения и закрытие панели исключены.

Трасса QML `profiler/traces/qmlprofiler-trace-fastcsv-2026-12-25-230633.qtd` хранится локально. Длительность по настенным часам недоступна, поскольку события анимации не записывались.

Зарегистрировано 11053 событий. Сумма длительностей интервалов составляет **396.13 мс**. Обработчики, JavaScript и вычисления свойств вложены друг в друга и могут учитывать одно и то же время. Скорость появления кадра измеряется отдельно с отключённым профилировщиком.

## События

| Тип | Число событий | Сумма, мс |
|---|---:|---:|
| Javascript | 7539 | 180.06 |
| Binding | 2793 | 115.1 |
| HandlingSignal | 126 | 73.19 |
| Creating | 595 | 27.77 |

Число вызовов зависит от продолжительности записи и действий в окне. Для поиска причин задержки важны последовательность событий и вложенные вызовы.

## 30 наиболее затратных участков

| № | Сумма, мс | Вызовов | Среднее, мс | Тип | Исходный код | Детали |
|---:|---:|---:|---:|---|---|---|
| 1 | 29.9 | 1 | 29.902 | HandlingSignal | [ShellSceneStore.qml:568](../../qt/host/qml/ShellSceneStore.qml#L568) | — |
| 2 | 29.9 | 1 | 29.901 | Javascript | [ShellSceneStore.qml:568](../../qt/host/qml/ShellSceneStore.qml#L568) | onShellChanged |
| 3 | 29.9 | 1 | 29.899 | Javascript | [ShellSceneStore.qml:415](../../qt/host/qml/ShellSceneStore.qml#L415) | resetShellProjection |
| 4 | 27.1 | 1 | 27.098 | Javascript | [ShellSceneStore.qml:189](../../qt/host/qml/ShellSceneStore.qml#L189) | captureShellSurface |
| 5 | 14.76 | 3 | 4.919 | HandlingSignal | [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) | — |
| 6 | 14.75 | 3 | 4.918 | Javascript | [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) | onQuickViewWindowsChanged |
| 7 | 14.22 | 4 | 3.554 | Binding | [PanelPairSurface.qml:166](../../qt/host/qml/PanelPairSurface.qml#L166) | — |
| 8 | 12.03 | 4 | 3.008 | Binding | [QuickViewPanelView.qml:20](../../qt/host/qml/QuickViewPanelView.qml#L20) | — |
| 9 | 11.38 | 3 | 3.794 | HandlingSignal | [QuickViewPanelView.qml:202](../../qt/host/qml/QuickViewPanelView.qml#L202) | — |
| 10 | 11.38 | 3 | 3.794 | Javascript | [QuickViewPanelView.qml:202](../../qt/host/qml/QuickViewPanelView.qml#L202) | onPreviewKindChanged |
| 11 | 11.38 | 4 | 2.845 | Javascript | [QuickViewPanelView.qml:194](../../qt/host/qml/QuickViewPanelView.qml#L194) | syncMode |
| 12 | 11.37 | 2 | 5.686 | Binding | [QuickViewPanelView.qml:205](../../qt/host/qml/QuickViewPanelView.qml#L205) | — |
| 13 | 7.12 | 1 | 7.125 | Binding | [PanelsSurface.qml:21](../../qt/host/qml/PanelsSurface.qml#L21) | — |
| 14 | 6.78 | 1 | 6.778 | Binding | [CommandLineView.qml:12](../../qt/host/qml/CommandLineView.qml#L12) | — |
| 15 | 5.57 | 5 | 1.114 | Binding | [PanelPairSurface.qml:102](../../qt/host/qml/PanelPairSurface.qml#L102) | — |
| 16 | 5.45 | 1 | 5.452 | Binding | [PanelsSurface.qml:22](../../qt/host/qml/PanelsSurface.qml#L22) | — |
| 17 | 5.23 | 1 | 5.232 | HandlingSignal | [PanelsSurface.qml:28](../../qt/host/qml/PanelsSurface.qml#L28) | — |
| 18 | 5.23 | 1 | 5.231 | Javascript | [PanelsSurface.qml:28](../../qt/host/qml/PanelsSurface.qml#L28) | expression for onPanelListChanged |
| 19 | 5.23 | 2 | 2.614 | Javascript | [PanelsSurface.qml:46](../../qt/host/qml/PanelsSurface.qml#L46) | updatePanelDescriptor |
| 20 | 4.77 | 1 | 4.766 | Binding | [PanelPairSurface.qml:99](../../qt/host/qml/PanelPairSurface.qml#L99) | — |
| 21 | 4.4 | 3 | 1.465 | Javascript | [RetainedGalleryPanelContent.qml:61](../../qt/host/qml/RetainedGalleryPanelContent.qml#L61) | refreshDescriptor |
| 22 | 3.91 | 2 | 1.954 | Javascript | [PanelPairSurface.qml:50](../../qt/host/qml/PanelPairSurface.qml#L50) | retainOptionalPanels |
| 23 | 3.91 | 1 | 3.907 | HandlingSignal | [PanelPairSurface.qml:65](../../qt/host/qml/PanelPairSurface.qml#L65) | — |
| 24 | 3.91 | 1 | 3.907 | Javascript | [PanelPairSurface.qml:65](../../qt/host/qml/PanelPairSurface.qml#L65) | onQuickViewDockChanged |
| 25 | 3.88 | 1 | 3.881 | Binding | [PanelPairSurface.qml:159](../../qt/host/qml/PanelPairSurface.qml#L159) | — |
| 26 | 3.77 | 3 | 1.257 | Binding | [RetainedGalleryPanelContent.qml:80](../../qt/host/qml/RetainedGalleryPanelContent.qml#L80) | — |
| 27 | 3.66 | 1 | 3.656 | Binding | [FilePanelView.qml:632](../../qt/host/qml/FilePanelView.qml#L632) | — |
| 28 | 3.53 | 1 | 3.528 | Creating | [QuickViewPanelView.qml:209](../../qt/host/qml/QuickViewPanelView.qml#L209) | OfficeSurface |
| 29 | 3.06 | 2 | 1.531 | Creating | [OfficeSurface.qml:7](../../qt/host/qml/OfficeSurface.qml#L7) | QtQuick/Rectangle |
| 30 | 2.74 | 2 | 1.372 | HandlingSignal | [RetainedGalleryPanelContent.qml:44](../../qt/host/qml/RetainedGalleryPanelContent.qml#L44) | — |

## Разбор первых пяти записей

### 1. [ShellSceneStore.qml:568](../../qt/host/qml/ShellSceneStore.qml#L568) · Сигнал смены оболочки

```qml
function onShellChanged() { store.resetShellProjection() }
```

При открытии предпросмотра зарегистрирован один общий сигнал длительностью 29,9 мс. Он запускает обработку всех элементов окна. Если изменилась только панель просмотра, SurfaceRegistry может отправить специализированный сигнал `quickViewWindowsChanged`.

### 2. [ShellSceneStore.qml:568](../../qt/host/qml/ShellSceneStore.qml#L568) · Обработчик JavaScript

```qml
store.resetShellProjection()
```

JavaScript внутри того же сигнала занял те же 29,9 мс. Повторный подсчёт этих строк завысит оценку. При проверке оптимизации стоит считать общие сигналы для случая, когда добавляется только ожидающий загрузки документ.

### 3. [ShellSceneStore.qml:415](../../qt/host/qml/ShellSceneStore.qml#L415) · Обновление состояния двух панелей

```qml
shellPresentationOverrideSet = false
shellPresentationOverride = null
captureShellSurface()
```

Сброс затрагивает сохранённые параметры панелей и их привязки. Открытие документа можно обрабатывать по тем же условиям, что и текстовый просмотр. Перед этим нужно сопоставить все остальные поля оболочки и состояние терминала.

### 4. [ShellSceneStore.qml:189](../../qt/host/qml/ShellSceneStore.qml#L189) · Публикация данных оболочки

```qml
quickViewDock = quickViewWindows[0] || null
retainedShellFrame = shell
```

Из 27,1 мс этой операции заметная часть приходится на привязки списка панелей и командной строки. Для обновления одного документа достаточно обновить список предпросмотров, а при открытии или закрытии ещё и видимость панели.

### 5. [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) · Повторное открытие сеанса

```qml
const views = store.surfaceRegistry.quickViewMetadata()
const toggled = views.length !== store.quickViewWindows.length
store.quickViewWindows = views
```

Три локальные публикации заняли в сумме 14,76 мс. В трассе есть два вызова `request` для одной таблицы, между ними `open` без документа. Согласование поддержки видео с галереей должно оставлять активный CSV и незавершённое чтение в покое. Удалённый из панели документ по-прежнему должен освобождаться.

## Приоритеты

1. При изменении поддержки медиа сбрасывать только соответствующий просмотр изображения или видео. Проверить идентификатор документа до и после согласования возможностей.
2. Обрабатывать открытие и закрытие документа локально, если всё остальное окно сохранило состояние.
3. Сохранять элементы управления Office между открытиями, отменяя запросы и освобождая данные при закрытии. Проверить запоздалый ответ и смену файла.

> AI assistance has been used to create this output.

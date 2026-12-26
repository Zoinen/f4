# Первое открытие CSV в Quick View

F4 для Windows, Qt 6.11.1, масштаб 175 %. Профиль QML `logic`. В окне с двумя панелями скрипт отправил Ctrl+Q для выбранного файла CSV (4 783 байта). В запись вошло одно открытие. Запуск приложения и закрытие панели исключены.

Трасса QML `profiler/traces/qmlprofiler-trace-fastcsv-2026-12-25-231156.qtd` хранится локально. Длительность по настенным часам недоступна, поскольку события анимации не записывались.

Зарегистрировано 6854 событий. Сумма длительностей интервалов составляет **209.39 мс**. Обработчики, JavaScript и вычисления свойств вложены друг в друга и могут учитывать одно и то же время. Скорость появления кадра измеряется отдельно с отключённым профилировщиком.

## События

| Тип | Число событий | Сумма, мс |
|---|---:|---:|
| Javascript | 4209 | 75.76 |
| Binding | 1963 | 63.79 |
| HandlingSignal | 85 | 41.82 |
| Creating | 597 | 28.03 |

Число вызовов зависит от продолжительности записи и действий в окне. Для поиска причин задержки важны последовательность событий и вложенные вызовы.

## 30 наиболее затратных участков

| № | Сумма, мс | Вызовов | Среднее, мс | Тип | Исходный код | Детали |
|---:|---:|---:|---:|---|---|---|
| 1 | 23.56 | 2 | 11.779 | HandlingSignal | [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) | — |
| 2 | 23.55 | 2 | 11.776 | Javascript | [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) | onQuickViewWindowsChanged |
| 3 | 11.95 | 2 | 5.973 | Binding | [PanelPairSurface.qml:166](../../qt/host/qml/PanelPairSurface.qml#L166) | — |
| 4 | 11.13 | 2 | 5.567 | Binding | [QuickViewPanelView.qml:20](../../qt/host/qml/QuickViewPanelView.qml#L20) | — |
| 5 | 10.95 | 1 | 10.95 | HandlingSignal | [QuickViewPanelView.qml:202](../../qt/host/qml/QuickViewPanelView.qml#L202) | — |
| 6 | 10.95 | 1 | 10.949 | Javascript | [QuickViewPanelView.qml:202](../../qt/host/qml/QuickViewPanelView.qml#L202) | onPreviewKindChanged |
| 7 | 10.95 | 2 | 5.474 | Javascript | [QuickViewPanelView.qml:194](../../qt/host/qml/QuickViewPanelView.qml#L194) | syncMode |
| 8 | 10.94 | 2 | 5.47 | Binding | [QuickViewPanelView.qml:205](../../qt/host/qml/QuickViewPanelView.qml#L205) | — |
| 9 | 5.92 | 2 | 2.959 | Binding | [PanelPairSurface.qml:102](../../qt/host/qml/PanelPairSurface.qml#L102) | — |
| 10 | 4.52 | 1 | 4.521 | HandlingSignal | [PanelPairSurface.qml:65](../../qt/host/qml/PanelPairSurface.qml#L65) | — |
| 11 | 4.52 | 1 | 4.52 | Javascript | [PanelPairSurface.qml:65](../../qt/host/qml/PanelPairSurface.qml#L65) | onQuickViewDockChanged |
| 12 | 4.52 | 1 | 4.517 | Javascript | [PanelPairSurface.qml:50](../../qt/host/qml/PanelPairSurface.qml#L50) | retainOptionalPanels |
| 13 | 4.41 | 1 | 4.409 | Binding | [PanelPairSurface.qml:159](../../qt/host/qml/PanelPairSurface.qml#L159) | — |
| 14 | 3.92 | 1 | 3.924 | Binding | [FilePanelView.qml:632](../../qt/host/qml/FilePanelView.qml#L632) | — |
| 15 | 3.56 | 1 | 3.56 | Creating | [QuickViewPanelView.qml:209](../../qt/host/qml/QuickViewPanelView.qml#L209) | OfficeSurface |
| 16 | 3.42 | 2 | 1.712 | Creating | [OfficeSurface.qml:7](../../qt/host/qml/OfficeSurface.qml#L7) | QtQuick/Rectangle |
| 17 | 1.19 | 1 | 1.192 | Creating | [PanelPairSurface.qml:161](../../qt/host/qml/PanelPairSurface.qml#L161) | QuickViewPanelView |
| 18 | 1.1 | 2 | 0.549 | Creating | [QuickViewPanelView.qml:8](../../qt/host/qml/QuickViewPanelView.qml#L8) | QtQuick/Rectangle |
| 19 | 1.04 | 2 | 0.521 | Creating | [OfficeSurface.qml:464](../../qt/host/qml/OfficeSurface.qml#L464) | F4QtHost/OfficeCanvas |
| 20 | 0.95 | 2 | 0.476 | Creating | [OfficeSurface.qml:260](../../qt/host/qml/OfficeSurface.qml#L260) | QtQuick/Rectangle |
| 21 | 0.83 | 2 | 0.415 | Creating | [QuickViewPanelView.qml:178](../../qt/host/qml/QuickViewPanelView.qml#L178) | QtQuick/Item |
| 22 | 0.8 | 4 | 0.199 | Creating | [GalleryVisualHost.qml:5](../../third_party/ZoinGallery/qml/GalleryVisualHost.qml#L5) | QtQuick/Loader |
| 23 | 0.76 | 32 | 0.024 | Creating | [OfficeSurface.qml:195](../../qt/host/qml/OfficeSurface.qml#L195) | QtQuick/Text |
| 24 | 0.73 | 2 | 0.363 | Creating | [OfficeSurface.qml:317](../../qt/host/qml/OfficeSurface.qml#L317) | QtQuick/Row |
| 25 | 0.71 | 296 | 0.002 | Javascript | [F4HostWindow.qml:404](../../qt/host/qml/F4HostWindow.qml#L404) | snapPx |
| 26 | 0.65 | 1 | 0.645 | Creating | [QuickViewPanelView.qml:227](../../qt/host/qml/QuickViewPanelView.qml#L227) | DocumentSurface |
| 27 | 0.64 | 2 | 0.319 | Creating | [DocumentSurface.qml:9](../../qt/host/qml/DocumentSurface.qml#L9) | QtQuick/Rectangle |
| 28 | 0.62 | 300 | 0.002 | Javascript | [HostPresentationUtilities.qml:17](../../qt/host/qml/HostPresentationUtilities.qml#L17) | snapPx |
| 29 | 0.62 | 2 | 0.31 | Binding | [QuickViewPanelView.qml:18](../../qt/host/qml/QuickViewPanelView.qml#L18) | — |
| 30 | 0.58 | 167 | 0.003 | Javascript | [OfficeSurface.qml:53](../../qt/host/qml/OfficeSurface.qml#L53) | px |

## Разбор первых пяти записей

### 1. [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) · Две публикации предпросмотра

```qml
function onQuickViewWindowsChanged() {
    const views = store.surfaceRegistry.quickViewMetadata()
```

Первая публикация показывает ожидающую панель, вторая передаёт готовый документ. Обработчик учитывает и время вложенных вычислений. В трассе только один запрос таблицы. В первую очередь стоит проверить, как скрытие правой панели влияет на размеры её галереи.

### 2. [ShellSceneStore.qml:574](../../qt/host/qml/ShellSceneStore.qml#L574) · Передача метаданных в QML

```qml
store.quickViewWindows = views
```

Два вызова JavaScript относятся к тем же сигналам. На установку свойства приходится время наблюдателей, в том числе создания элементов просмотра. Отдельно менять формат метаданных имеет смысл лишь после измерения затрат на конвертацию.

### 3. [PanelPairSurface.qml:166](../../qt/host/qml/PanelPairSurface.qml#L166) · Привязка правой панели

```qml
quickView: pair.panelsSurface.quickViewForSide(1)
           || ({ "side": 1 })
```

Первое присваивание скрывает правую панель. При изменении высоты её заголовка пересчитывается геометрия галереи. Сохранить размеры скрытой панели можно, если привязать высоту заголовка к настройке отображения адресной строки.

### 4. [QuickViewPanelView.qml:20](../../qt/host/qml/QuickViewPanelView.qml#L20) · Выбор представления

```qml
readonly property string previewKind:
    hostWindow.cleanText(quickView.previewKind).toLowerCase()
```

Переход к режиму office запускает синхронное создание элементов управления. Почти всё время этой привязки приходится на вложенный обработчик. Ускорять преобразование регистра строки здесь нецелесообразно. Сохранять экземпляр уже созданной панели стоит до выбора другого типа просмотра.

### 5. [QuickViewPanelView.qml:202](../../qt/host/qml/QuickViewPanelView.qml#L202) · Создание таблицы при первом показе

```qml
function onPreviewKindChanged() { reader.syncMode() }
```

При первом появлении документа обработчик выбирает компонент OfficeSurface. Вызов занимает 10,95 мс, включая создание дочерних компонентов и запуск запроса. Для дальнейшего ускорения первого открытия можно измерить отложенное создание редко используемых элементов поиска. При этом важно проверить немедленный Ctrl+F и отсутствие задержек на последующих открытиях.

## Приоритеты

1. Сохранить размеры галереи при перекрытии. Проверить сигнал изменения высоты при открытии и закрытии Quick View, а также явное скрытие адресной строки.
2. Измерять первое создание OfficeSurface отдельно от повторных открытий. В отдельном эксперименте проверить, окупается ли создание формы поиска по требованию.
3. Сохранить проверку числа запросов и подтвердить освобождение данных закрытого файла. Для структурного разбора `ShellSceneStore.qml`, `PanelPairSurface.qml` и `QuickViewPanelView.qml` подходит `qt-qml-review`.

> AI assistance has been used to create this output.

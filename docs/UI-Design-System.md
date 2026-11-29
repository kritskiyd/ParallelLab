# Дизайн-система ParallelLab

Фундамент инженерного интерфейса ParallelLab на базе Qt 6 Widgets (`Fusion`), единой системы токенов (`pl::ThemeManager`), параметризованного QSS-шаблона (`:/styles/theme.qss`) и векторных иконок `QtSvg` (`pl::IconProvider`).

## 1. Общие принципы

- **Стиль**: острый геометричный инженерный интерфейс, скругления `4px` (`ThemeManager::Radius`) и `6px` (`ThemeManager::RadiusLarge`) для карточек/панелей, без градиентов.
- **Базовый Qt-стиль**: `Fusion` (`QApplication::setStyle("Fusion")`), управляемый `ThemeManager::apply(ThemeMode)`.
- **Нативные диалоги**: `Qt::AA_DontUseNativeDialogs` не устанавливается; `QFileDialog` остаётся нативным для ОС.
- **Стабильная геометрия**: при `:hover`, `:pressed`, `:focus`, `:selected` и `:disabled` толщина границ и отступы не меняются — видимость фокуса обеспечивается контрастным цветом границы (`Accent`, `AccentHover`, `FocusOnAccent`) без сдвигов макета.
- **Тёмный графитовый sidebar**: `#171717` сохраняется и в тёмной, и в светлой темах с явными ролями текста, hover и selected.
- **Зелёные CTA-кнопки**: фон `#76B900` с чёрным текстом (`OnAccent = #000000`) и контрастной рамкой фокуса. Кнопка компиляции (`#compileButton`) — вторичная.

## 2. Настройка и сохранение темы

- Ключ `QSettings`: `appearance/theme` со значениями `"dark"` (по умолчанию) и `"light"`.
- Загрузка при старте выполняется в `pl::Application::initialize()` до создания `MainWindow`:

```cpp
const ThemeMode themeMode =
    ThemeManager::modeFromKey(settings_->value("appearance/theme", "dark").toString());
ThemeManager::apply(themeMode);
```

- Для живого переключения из экрана Настройки достаточно сохранить `ThemeManager::modeKey(mode)` в `QSettings` по ключу `"appearance/theme"` и вызвать `ThemeManager::apply(mode)`. Виджеты с собственной отрисовкой (`CodeEditor`, `RunChartWidget`) могут подписаться на сигнал `&ThemeManager::instance(), &ThemeManager::themeChanged`.

## 3. Контракт `pl::ThemeManager` (`src/ui/theme/ThemeManager.h`)

```cpp
namespace pl {

enum class ThemeMode { Dark, Light };

enum class ThemeRole {
    Accent, AccentHover, AccentPressed, AccentMuted,
    Background, TitleBar, Sidebar, Surface, SurfaceElevated,
    Border, BorderHover,
    TextPrimary, TextSecondary, TextMuted, TextDisabled,
    Success, Warning, Error,
    EditorBackground, OnAccent,
    // Расширенные роли (текст акцента, фокус, выделение, sidebar, редактор, графики)
    AccentText, FocusOnAccent, SelectionBackground, SelectionText,
    SidebarText, SidebarTextMuted, SidebarHover, SidebarSelected, SidebarBorder, SidebarInput,
    SuccessMuted, WarningMuted, ErrorMuted,
    EditorGutter, EditorGutterText, EditorCurrentLine,
    EditorKeyword, EditorType, EditorNumber, EditorPreprocessor, EditorString, EditorComment,
    ChartGrid, ChartAxis, ChartSeries1, ChartSeries2, ChartSeries3, ChartSeries4
};

class ThemeManager final : public QObject {
  public:
    static ThemeManager &instance();
    static void apply(ThemeMode mode);
    static ThemeMode mode();
    static QColor color(ThemeRole role);
    static QColor colorForMode(ThemeRole role, ThemeMode mode);
    static QPalette palette(ThemeMode mode = ThemeManager::mode());
    static QString styleSheet(ThemeMode mode = ThemeManager::mode());
    static QString modeKey(ThemeMode mode);
    static ThemeMode modeFromKey(const QString &key, ThemeMode fallback = ThemeMode::Dark);
    static QFont baseFont();
    static QFont monoFont();
  signals:
    void themeChanged(pl::ThemeMode mode);
};

}
```

### Палитра цветов

| Роль (`ThemeRole`) | Dark | Light | Назначение |
| --- | --- | --- | --- |
| `Accent` | `#76B900` | `#76B900` | Основные CTA-кнопки, индикаторы выделения/прогресса |
| `AccentHover` | `#8CD600` | `#86CC00` | Наведение на акцентные элементы |
| `AccentPressed` | `#5D9400` | `#5D9400` | Нажатие акцентных элементов |
| `AccentMuted` | `#28351C` | `#E8F3D6` | Мягкий фон выделения и активных бейджей |
| `OnAccent` | `#000000` | `#000000` | Текст и иконки на зелёных кнопках |
| `Background` | `#101010` | `#F5F6F7` | Основной фон окна и страниц |
| `TitleBar` | `#080808` | `#EAECEF` | Заголовок и строка состояния |
| `Sidebar` | `#171717` | `#171717` | Левая навигационная панель (графитовая в обеих темах) |
| `Surface` | `#1E1E1E` | `#FFFFFF` | Карточки, таблицы, поля ввода, вкладки |
| `SurfaceElevated` | `#252525` | `#EDF0F3` | Приподнятые поверхности, заголовки таблиц, меню |
| `Border` | `#333333` | `#D0D5DC` | Базовые границы панелей и контролов |
| `BorderHover` | `#505050` | `#8D96A3` | Границы при наведении |
| `TextPrimary` | `#F5F5F5` | `#14171A` | Основной текст |
| `TextSecondary` | `#B0B0B0` | `#4A525D` | Второстепенный текст и обычные иконки |
| `TextMuted` | `#999999` | `#646E7A` | Подсказки и подписи осей/метрик |
| `TextDisabled` | `#666666` | `#9AA3AE` | Неактивные элементы |
| `Success` | `#76B900` | `#4D8200` | Статус успеха |
| `Warning` | `#EAB308` | `#A16207` | Предупреждение |
| `Error` | `#EF4444` | `#DC2626` | Ошибка и кнопка остановки |
| `EditorBackground` | `#101010` | `#FFFFFF` | Фон редактора кода и консолей |

### Размеры, отступы и типографика

- **Шрифты**:
  - UI: `"Segoe UI", "Noto Sans", "DejaVu Sans", sans-serif` (поддержка кириллицы, системный fallback через `QFontDatabase`).
  - Моноширинный: `"JetBrains Mono", "Consolas", "DejaVu Sans Mono", monospace`.
- **Кегли (логические px)**:
  - `FontBasePx = 13` (основной текст 13–14px)
  - `FontPageTitlePx = 26` (`#pageTitle`)
  - `FontSectionTitlePx = 16` (`#sectionTitle`)
  - `FontSecondaryPx = 12` (подписи, статус-бар, таблицы, консоли; 11–12px)
  - `FontSmallPx = 11` (`#navGroup`)
  - `FontMetricPx = 28` (`#statistic`, `#metricValue`)
- **Отступы и контролы**:
  - `Space4 = 4`, `Space8 = 8`, `Space12 = 12`, `Space16 = 16`, `Space24 = 24`, `Space32 = 32`
  - `Radius = 4`, `RadiusLarge = 6`
  - `ButtonHeight = 36` (итоговая высота кнопки с рамкой `38px`, в диапазоне 36–40px), `ButtonHeightLarge = 40`, `InputHeight = 36`
  - `IconSize = 18`, `IconSizeSmall = 16`, `IconSizeLarge = 20`, `SidebarWidth = 232`

## 4. Контракт `pl::IconProvider` (`src/ui/theme/IconProvider.h`)

```cpp
enum class IconName {
    Home, Experiments, Workspace, Results, Analysis,
    System, Environment, Settings,
    Add, Open, Save, Play, Stop, Compile, Clear,
    Check, Warning, ChevronDown, Close, Folder, Code
};
```

- `IconProvider::icon(IconName)` — возвращает `QIcon` на базе `QIconEngine` + `QSvgRenderer` (оригинальные SVG `24x24` в `:/icons/*.svg`). Цвета вычисляются динамически под текущую тему:
  - `Normal` -> `ThemeRole::TextSecondary`
  - `Active` -> `ThemeRole::TextPrimary`
  - `Selected` -> `ThemeRole::Accent` (`#76B900`)
  - `Disabled` -> `ThemeRole::TextDisabled`
- `IconProvider::icon(IconName, ThemeRole role)` — привязывает `Normal` к указанной роли темы (сохраняя живое переключение тем):
  - Для зелёных CTA-кнопок (`#primaryButton`, `#runButton`): `IconProvider::icon(IconName::Play, ThemeRole::OnAccent)` (чёрная иконка).
  - Для навигации тёмного графитового sidebar: `IconProvider::icon(IconName::Home, ThemeRole::SidebarText)` (светлая иконка в `Normal`, белая в `Active`, зелёная `Accent` в `Selected` даже в светлой теме).
- `IconProvider::icon(IconName, const QColor &color)` — фиксированный цвет (в `Disabled` автоматически переходит в `TextDisabled`).
- `IconProvider::pixmap(IconName, const QSize &, ThemeRole, QIcon::Mode)` и `IconProvider::resourcePath(IconName)` — вспомогательные методы.

### Ресурсные монохромные иконки QSS (`:/icons/ui/`)

В `resources/styles/theme.qss` через подстановку токенов используются отдельные SVG-стрелки и закрытие вкладок:
- `QComboBox::down-arrow`, `QComboBox#experimentSelector::down-arrow`, `:disabled`
- `QSpinBox::up-arrow` / `QSpinBox::down-arrow`, `:disabled`
- `QTabBar::close-button` и `:hover`
- `QCheckBox::indicator:checked`

## 5. Селекторы QSS (текущие и для новых экранов)

### Общие переиспользуемые классы и свойства для экранов

- **Кнопки**:
  - Основная зелёная: `objectName` `#primaryButton`, `#runButton`, `#startSeriesButton` или свойство `setProperty("accent", true)`
  - Вторичная (включая компиляцию): `#compileButton`, `#browseExperimentButton`, `#openFromEmptyWorkspaceButton`, `#closeExperimentButton`, `#runSeriesButton`, `#cudaPreviewButton`, `#cancelSeriesButton` или `setProperty("secondary", true)`
  - Опасная / Стоп: `#stopButton` или `setProperty("danger", true)`
- **Заголовки и типографика**:
  - `#pageTitle` (`26px`), `#sectionTitle` (`16px`)
  - `#metricValue`, `[metricValue="true"]`, `#statistic` (`28px` жирный)
  - `#mutedLabel`, `[muted="true"]` (`12px` приглушённый)
  - `#navGroup`, `[navGroup="true"]` (`11px` заголовок группы в sidebar)
- **Панели и карточки**:
  - `#panel`, `[panel="true"]`, `#card`, `#titleBar`, `#runSettings`, `#emptyWorkspace`
- **Состояния (бейджи и контейнеры)**:
  - `QLabel[state="success"]` / `"ok"`, `"warning"`, `"error"`, `"running"`, `"info"` / `"neutral"`
  - `QWidget[state="success"]` / `"ok"` / `"warning"` / `"error"` (и `QFrame[state=...]`)
  - `#availability`, `#errorLabel`
- **Графики и прокрутка**:
  - `#analysisChart`, `QWidget[chart="true"]`, `QFrame[chart="true"]`
  - `QScrollArea`, `QScrollBar:vertical`, `QScrollBar:horizontal`

### Поддержанные текущие `objectName`

- **Оболочка и навигация**: `sidebar`, `brand`, `sidebarMuted`, `experimentSelector`, `navigation`, `experimentContext`
- **Главная / Эксперименты / Результаты / Система / Окружение**: `primaryButton`, `statistic`, `availability`, `browseExperimentButton`, `experimentList`, `historyScope`, `errorLabel`, `historyEmpty`, `resultsTable`, `resultDetails`, `samplesTable`, `environmentDiagnostics`, `systemInfo`
- **Рабочая область**: `workspacePage`, `emptyWorkspace`, `openFromEmptyWorkspaceButton`, `closeExperimentButton`, `runSeriesButton`, `cudaPreviewButton`, `stopButton`, `runButton`, `compileButton`, `implementationSelector`, `fileTree`, `editorTabs`, `runSettings`, `runTechnology`, `problemSize`, `repetitionCount`, `openMpThreads`, `mpiProcesses`, `overrideCudaLaunch`, `cudaGridX/Y/Z`, `cudaBlockX/Y/Z`, `runArguments`, `consoleTabs`, `console`, `errorConsole`, `codeEditor`, `cudaTranslationDialog`, `cudaTranslationOrigin`, `translatedCode`
- **Анализ и диалоги**: `analysisPrompt`, `analysisAvailableRuns`, `analysisBaseline`, `analysisComparison`, `analysisTabs`, `analysisConditions`, `analysisHorizontalAxis`, `analysisVerticalAxis`, `analysisChart`, `analysisPointCount`, `experimentName`, `runSeriesDialog`, `seriesImplementations`, `seriesParameter`, `seriesValues`, `seriesTotal`, `seriesPlan`, `seriesSamples`, `seriesSummary`, `seriesProgress`, `startSeriesButton`, `cancelSeriesButton`

## 6. Зависимости сборки (`QtSvg`)

- `ParallelLab.pro`: `QT += core gui widgets svg sql concurrent`
- `tests/tests.pro`: `QT += core gui widgets svg sql concurrent testlib`
- `docker/Dockerfile`: добавлен пакет `qt6-svg-dev`

## 7. Рабочие сценарии

- На обзоре счётчики, окружение и недавние записи берутся из текущего каталога и истории. В пустых блоках есть подсказки к первому действию. В панели навигации активный экран отмечен зелёной полосой и иконкой. Контекст эксперимента обновляется при переключении, редактировании и запуске.
- В рабочей области сплиттеры меняют ширину дерева, редактора и параметров, а также высоту консоли. Прокрутка параметров оставляет поля CUDA доступными при малой высоте. «Компилировать» использует существующий backend с временным каталогом и переносит фокус вывода на вкладку «Сборка». «Запустить» выполняет программу и записывает результаты. Для обоих действий действуют проверка окружения и предупреждение о доверенном коде.
- В анализе подписи, маркеры и штрихи различают Sequential C++, OpenMP, MPI и CUDA-транслятор на CPU. Легенда отражает видимые точки. Шкалы подписаны единицами измерения. Неповторяющиеся значения X соединяются прямыми линиями внутри одной технологии. Если для одного X есть несколько измерений, их показывают точками без выбора произвольного значения для линии.
- Формы используют общие стили полей и кнопок. Системный выбор файла и каталога остаётся нативным. Сведения об окружении имеют явные подписи к состояниям и доступный для копирования подробный вывод.

## 8. Визуальная проверка

Снимки сняты с Windows EXE. В каталоге `build/ui-audit` папка `before` содержит исходные экраны, `after` и `after-light` — итоговые, `after-empty` — экраны пустого каталога. Для снимков с данными использован отдельный эксперимент по умножению матриц и история реальных запусков четырёх реализаций. Размеры в параметре `--capture-size` относятся к клиентской области в логических пикселях. Масштаб задаётся отдельно через `QT_SCALE_FACTOR`.

Визуальные ориентиры: [NVIDIA App](https://www.nvidia.com/en-us/software/nvidia-app/), [Nsight Systems](https://developer.nvidia.com/blog/accelerating-data-center-and-hpc-performance-analysis-with-nvidia-nsight-systems/), [Nsight Graphics](https://developer.nvidia.com/nsight-graphics).

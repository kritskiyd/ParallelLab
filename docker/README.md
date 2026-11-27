# Docker для сборки и тестирования

Образ содержит Linux-инструменты сборки ParallelLab: GCC с C++20 и OpenMP, Qt 6 Widgets/SQL/Test, qmake6, SQLite-плагин и Open MPI. Сборка выполняется через qmake и make. Docker не нужен для обычного нативного запуска приложения.

Это среда разработки и тестов доверенного кода. Контейнерное выполнение экспериментов из интерфейса пока не реализовано. Установка OpenMP и MPI в образ не добавляет соответствующие backend в приложение.

## Базовый образ и зависимости

Используется официальный `ubuntu:26.04`, закреплённый также по digest в Dockerfile. В Ubuntu 26.04 есть Qt 6.10.2, который удовлетворяет требованию приложения Qt 6.8+. Проверенные имена пакетов: `build-essential`, `g++`, `make`, `qt6-base-dev`, `qmake6`, `qt6-base-dev-tools`, `qt6-qpa-plugins`, `libqt6sql6-sqlite`, `openmpi-bin`, `libopenmpi-dev`, `pkg-config`, `git`, `ca-certificates`, `fonts-dejavu-core`, `util-linux`.

Для GCC OpenMP предоставляется флагом `-fopenmp` и его runtime libgomp. Пакет LLVM `libomp-dev` не требуется. CMake и CUDA Toolkit не устанавливаются. Во время сборки образа проверяются Qt/qmake, SQLite-плагин, настоящий OpenMP на двух потоках и MPI на двух процессах. Проверки запускаются без root.

Ссылки на источники пакетов: [Qt](https://packages.ubuntu.com/search?keywords=qt6-base&searchon=sourcenames&suite=resolute), [qmake6](https://packages.ubuntu.com/en/resolute/qmake6), [SQLite-плагин](https://packages.ubuntu.com/resolute/libqt6sql6-sqlite), [Open MPI](https://packages.ubuntu.com/resolute/openmpi-bin).

Digest фиксирует базовый образ; пакеты APT получают доступные обновления. Поэтому повторная сборка образа позднее не гарантирует побайтовое совпадение toolchain. Фактические версии записываются в `reports/packages.txt`. Для переноса точно той же среды сохраните готовый образ командой `docker image save` или используйте его digest в своём registry. Менять базовый digest следует вместе с повторным прогоном проверок.

## Установка и требования

Windows 10/11: установить [Docker Desktop с WSL2](https://docs.docker.com/desktop/setup/install/windows-install/), включить Linux containers и запустить Docker Desktop. Требования к версии Windows и WSL проверяются по актуальной документации Docker. Виртуализация должна быть включена.

Linux: установить [Docker Engine и Compose Plugin](https://docs.docker.com/engine/install/ubuntu/). Команды ниже используют `docker compose`, а не старый `docker-compose`. Пользователю нужен доступ к выбранному Docker Engine. Членство в группе docker предоставляет широкие права на хосте; контейнерные процессы при этом всё равно работают без root.

Проверить окружение:

```text
docker version
docker compose version
docker info
```

Основная проверяемая архитектура проекта — x86-64. На другой архитектуре требуется собственная проверка сборки и Qt Test; перенос бинарного файла между архитектурами не поддерживается. По умолчанию сборка ограничена четырьмя CPU, 4 ГиБ памяти и 512 процессами/потоками. Docker Desktop должен иметь достаточно ресурсов для этих лимитов и места для образа/кэша.

## Подготовка каталога

Все команды выполняются из корня репозитория. На Windows в PowerShell:

```powershell
New-Item -ItemType Directory -Force build/docker-artifacts | Out-Null
```

На Linux используйте UID/GID текущего пользователя, чтобы экспортированные файлы принадлежали ему:

```bash
export PARALLELLAB_UID="$(id -u)"
export PARALLELLAB_GID="$(id -g)"
mkdir -p build/docker-artifacts
```

UID/GID 0 не допускаются. Значения передаются при сборке образа. Если они изменились, пересоберите образ и используйте новый том кэша либо удалите только том этого Compose-проекта после сохранения нужных данных. В Windows через Docker Desktop обычно подходят значения по умолчанию 10001:10001.

## Сборка и повторный запуск

```text
docker compose config --quiet
docker compose build builder
docker compose run --rm builder
```

Образ содержит только входные файлы сборки. `.git`, локальные build-каталоги, базы, ключи и журналы исключены через `.dockerignore`. Исходники не монтируются с хоста. После их изменения выполните `docker compose build builder` ещё раз; оба сервиса используют тот же образ.

Промежуточные файлы находятся в именованном томе `parallellab_build-cache`. Каталог внутри тома определяется содержимым исходников, версией toolchain и архитектурой. Так разные версии образа не используют несовместимые объектные файлы. При неизменном образе повторный запуск использует уже собранные объекты:

```text
docker compose run --rm builder
```

Builder каждый раз запускает qmake и make, затем экспортирует актуальный бинарный файл. Общий кэш защищён блокировкой от одновременной сборки двух сервисов. При изменении исходников начинается отдельная сборка; старый кэш остаётся до удаления тома.

## Автоматические тесты

```text
docker compose run --rm test
```

Сервис проверяет сборку приложения и инструменты в условиях Compose, собирает Qt Test из тех же исходников и запускает настоящий GCC. Ошибка qmake/make или тестов возвращает ненулевой код. Пропущенные тесты также считаются ошибкой контейнерной проверки: в этом образе компилятор должен быть доступен. Тесты используют временные каталоги и свою SQLite, без доступа к пользовательской истории экспериментов. Отчёты TXT и JUnit XML сохраняются на хосте, в том числе при провале тестов.

Для запуска через `up` с передачей кода завершения:

```text
docker compose up --abort-on-container-exit --exit-code-from test test
docker compose down
```

Повторить отдельные проверки инструментов без пересборки приложения:

```text
docker compose run --rm builder check
```

Число заданий make и лимиты можно изменить через `PARALLELLAB_JOBS` (1–32), `PARALLELLAB_CPUS`, `PARALLELLAB_MEMORY`. Например, в PowerShell `$env:PARALLELLAB_JOBS='2'`; в bash `export PARALLELLAB_JOBS=2`. Эти настройки не являются параметрами вычислительного эксперимента.

## Артефакты

```text
build/docker-artifacts/
  app/ParallelLab             Linux ELF приложения
  tests/ParallelLabTests      Linux ELF тестов
  reports/build-app.log       вывод qmake/make приложения
  reports/build-tests.log     вывод qmake/make тестов
  reports/qt-test.txt          результат Qt Test
  reports/qt-test.xml          JUnit XML
  reports/toolchain.txt        версии и реальные проверки инструментов
  reports/toolchain-runtime.txt  проверки инструментов под ограничениями Compose
  reports/packages.txt         установленные пакеты и версии
  reports/build-fingerprint.txt
  reports/app-libraries.txt    зависимости бинарного файла
  reports/app-sha256.txt
```

Том кэша можно удалить без потери экспортированных файлов. Экспортированный ELF зависит от Linux-библиотек Qt и не является полностью автономным пакетом. Он запускается в совместимом Linux-окружении с нужными библиотеками. На Windows эта сборка выполняется внутри Linux VM/WSL2 и не создаёт Windows EXE. Нативная Windows-сборка остаётся в Qt Creator, скрипте `scripts/build-windows.bat` и Windows GitHub Actions.

## GUI и границы проверок

`QT_QPA_PLATFORM=offscreen` позволяет выполнить тесты виджетов без дисплея: проверить навигацию, редактор и основной сценарий компиляции/запуска. Шрифты DejaVu установлены для текста и редактора. Контейнер не подключает X11, Wayland, GPU, порты или сокеты хоста.

Offscreen не проверяет нативные оконные рамки, системные диалоги, ввод через оконный менеджер, масштабирование разных мониторов и все особенности реального рабочего стола. Эти проверки нужно продолжать в нативной Windows/Linux-сессии. Доступ к дисплею хоста ради автоматических тестов не предоставляется.

## Ограничения изоляции

Compose запускает процессы без root, с read-only корневой файловой системой, без сети, с удалёнными Linux capabilities и `no-new-privileges`. Доступны только отдельный том `/work`, каталог артефактов `/artifacts` и временный `/tmp`. Docker socket, домашний каталог, SSH-ключи и весь репозиторий хоста не монтируются. `/tmp` допускает выполнение файлов, поскольку тесты реально компилируют программы во временных каталогах.

Сборочные сервисы выполняют доверенный код проекта и могут изменять каталог артефактов на хосте. Их нельзя использовать как готовую песочницу для чужих C++-программ. Docker разделяет ядро с Linux-хостом/VM; ограничения не устраняют все способы атаки и не защищают от уязвимостей ядра или runtime. Лимит памяти сборки не равен отдельному лимиту каждого эксперимента.

Будущий Docker execution transport должен получать отдельную копию исходников конкретного запуска, а не репозиторий. Для каждого запуска нужны non-root UID, `--cpus`, `--memory`, `--pids-limit`, read-only root, ограниченный рабочий том, `--network none`, `--cap-drop ALL`, `no-new-privileges` и внешний тайм-аут. Остановка обязана завершать контейнер по ID, а не только клиент `docker`. Условия контейнера и digest образа должны сохраняться с результатом. См. [архитектуру](../docs/Architecture.md).

## Выполненные проверки

22 ноября 2026 года, Windows 11, Docker Desktop с Engine 29.9.2, Linux x86-64, Compose 5.6.1:

- `docker compose config --quiet` и `docker build --check`: успешно, предупреждений Dockerfile нет.
- Образ собран: Qt 6.10.2, qmake 3.1, GCC 15.2.0, Open MPI 5.0.10; CMake отсутствует.
- OpenMP: реальная редукция на двух потоках; MPI: реальная редукция на двух процессах. Обе проверки прошли, в том числе под ограничениями Compose.
- Приложение и Qt Test собраны через qmake/make. Qt Test: 29 пройдено, 0 ошибок, 0 пропусков.
- ELF и отчёты экспортированы в каталог хоста. Повторная сборка использовала кэш (`Nothing to be done`), SHA-256 приложения не изменился.
- Подтверждены UID/GID 10001:10001, read-only root, нулевые capabilities и no-new-privileges. `/tmp` имеет явный `exec` для настоящих компиляционных тестов.
- Нативная Windows-сборка после изменения модели среды выполнения: 29 пройдено, 0 ошибок, 0 пропусков.

Нативный Linux GUI, другой CPU/ОС хоста и удалённый GitHub Actions этим прогоном не проверялись. Контейнерный execution transport отсутствует.

## Очистка и перенос

```text
docker compose down
docker compose down --volumes
```

Первая команда удаляет контейнеры этого проекта. Вторая дополнительно удаляет его кэш сборки; экспортированные файлы в `build/docker-artifacts` остаются. Команды `docker system prune` и глобальная очистка других проектов не нужны.

Перенос собранного образа на другой совместимый компьютер:

```text
docker image save -o parallellab-build.tar parallellab-build:ubuntu26.04
docker image load -i parallellab-build.tar
docker compose run --rm --no-build builder
```

На втором компьютере также нужны `compose.yaml` и подготовленный каталог артефактов. Для Linux должен подходить UID/GID, записанный в образе; при несовпадении лучше пересобрать образ с UID/GID получателя. Архив образа не следует добавлять в Git.

## Типичные ошибки

- Engine недоступен: запустить Docker Desktop либо Docker Engine, проверить `docker context show` и `docker info`. Для Windows нужен Linux Engine.
- Не найден `docker`: добавить каталог Docker CLI в PATH или открыть новый терминал после установки.
- Ошибка записи `/artifacts` на Linux: проверить права на `build/docker-artifacts` и UID/GID, использованные при сборке. Не запускать весь процесс от root.
- Ошибка записи `/work`: том создан образом с другим UID. Сохранить нужные артефакты и удалить только кэш этого проекта командой `docker compose down --volumes`.
- Qt ниже 6.8: проверить, что используется этот Dockerfile на Ubuntu 26.04, а не системный qmake другого образа.
- APT/registry недоступен: проверить интернет, DNS и прокси Docker. Сеть нужна при сборке образа; готовые builder/test работают без неё.
- Сборка завершена с OOM: уменьшить `PARALLELLAB_JOBS` или выделить Docker больше памяти. Не отключать лимиты без причины.
- `Permission denied` при запуске ELF: каталог артефактов хоста может быть смонтирован с noexec. Сборка и тесты выполняются из Docker-тома `/work`, а не из этого каталога.
- CRLF в shell-скриптах: применить `.gitattributes` и повторно получить файлы с LF. Не исправлять это установкой другой системы сборки.

[Главный README](../README.md) · [Нативная сборка](../docs/development.md)

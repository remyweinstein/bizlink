# Сборка BizLink

**Русский** · [English](building.md) · [中文](building.zh-CN.md) · [README](../README.ru.md)

Как собрать настольный клиент, переносимое ядро и тесты. Готовые сборки лежат в [Releases](../../../releases/latest).

## Настольный клиент

### Сборка

Нужны CMake, Ninja, Python 3, зависимости переносимого ядра из следующего
раздела и Qt 6.4+ с Quick, Controls, Layouts, Shapes, Widgets, Network и Test.
Сценарии CI для трёх платформ находятся в [portable.yml](../.github/workflows/portable.yml).

**macOS 14+ на Apple Silicon или Intel**. Установите Xcode, `pkgconf` и Qt 6.8.3.
Укажите путь к SDK через `QT_ROOT_DIR`, если он установлен вне `.build/qt`.

```sh
scripts/build-deps.sh   # Только один раз, библиотеки собираются в deps/prefix
scripts/make-app.sh     # .build/desktop/gui/BizLink.app
scripts/make-release.sh # dist/BizLink-<версия>-macos-<arm64 или x86_64>.zip
```

Если с обновлением исходников добавилась библиотека (последняя — FreeRDP), снова
запустите `scripts/build-deps.sh`.

Скрипты собирают программу для процессора того Mac, на котором запущены. В релизах
есть только архив для Apple Silicon, поэтому на Mac с Intel BizLink показывает новые
версии, но не устанавливает их: обновите исходники и соберите заново.

[Сборка релиза](../.github/workflows/build.yml) собирает пакеты для трёх
систем: архив macOS с Qt и библиотеками (`scripts/make-release.sh`),
переносимую папку Windows со всеми DLL, плагинами Qt и GStreamer
(`scripts/bundle-windows.py`), пакеты `.deb` для Ubuntu 24.04,
Ubuntu 26.04 и Debian 13 (`scripts/make-deb.sh`, запускается в каждой системе) и AppImage
для любого Linux с glibc 2.35 или новее (`scripts/make-appimage.sh`,
запускается в Ubuntu 24.04 после установки пакета). Qt, GStreamer и OpenSSL лежат внутри
AppImage, поэтому исправления безопасности в них доходят до пользователей только с новым
выпуском; графические библиотеки и PipeWire берутся из системы (`scripts/bundle-linux.py`).
Тег `vX.Y.Z`, совпадающий с версией в [`gui/apple/Info.plist`](../gui/apple/Info.plist),
публикует все файлы в [Releases](../../../releases). Запуск workflow вручную
собирает их как артефакты без публикации. Архив macOS по умолчанию подписан
ad hoc и не нотаризован. Идентификатор приложения — `ru.sfbmac.BizLink`.

`BizLink.exe` подписывает [SignPath](code-signing.md), если в репозитории заданы
переменная `SIGNPATH_ORGANIZATION_ID` и секрет `SIGNPATH_API_TOKEN` (токен
пользователя SignPath с правом отправки). `SIGNPATH_PROJECT` — имя (slug) проекта,
по умолчанию `bizlink`. Запуск вручную использует политику `test-signing`; тег —
политику из `SIGNPATH_RELEASE_POLICY` и до 3 часов ждёт одобрения в SignPath, а
пока эта переменная не задана, файл остаётся неподписанным. Конфигурация
артефакта в SignPath — копия
[`.signpath/artifact-configuration.xml`](../.signpath/artifact-configuration.xml).

Без SignPath `BizLink.exe` подписывается, если в репозитории заданы секреты
`BIZLINK_WIN_SIGN_PFX` (сертификат Authenticode в формате `.pfx`, base64) и
`BIZLINK_WIN_SIGN_PASSWORD`; без них он не подписан. Для локальной сборки
`scripts/sign-windows.sh` подписывает с теми же переменными (путь к `.pfx` в
`BIZLINK_WIN_SIGN_PFX`), нужен `osslsigncode`. Сертификат собственного центра
сертификации компании, которому компьютеры доверяют через групповую политику,
убирает там «неизвестного издателя»; SmartScreen и Smart App Control доверяют
только публичным центрам.

На macOS клиент по умолчанию использует Network.framework, нативные модули звонков, файлов, видео и
Exchange. Параметр `-DBIZLINK_APPLE_MEDIA=OFF` переключает на базовую сборку
с GIO TLS. Для неё и для CLI см. настройку TLS ниже.

**Ubuntu 24.04, Ubuntu 26.04, Debian 13**. Дополнительно к зависимостям ядра установите

```sh
sudo apt install clang g++ libblocksruntime-dev libnice-dev libsrtp2-dev libsecret-1-dev \
  freerdp3-dev libportal-dev libxcb-xtest0-dev libxcb-screensaver0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-pipewire gstreamer1.0-libav \
  gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly \
  qt6-base-dev qt6-declarative-dev qt6-svg-dev libgl-dev fonts-dejavu-core \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtquick-shapes qml6-module-qtquick-templates qml6-module-qtquick-window \
  qml6-module-qtqml-workerscript
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang \
  -DBIZLINK_GSTREAMER=ON -DBIZLINK_TEST_CODECS=ON
```

Для презентаций в Wayland нужен работающий портал ScreenCast и PipeWire.
В X11 используется ximagesrc. Бездействие определяется на любом рабочем столе
с X11 (Cinnamon, Xfce, MATE, GNOME), а в Wayland — в GNOME и Cinnamon. Сохранение паролей требует доступной службы Secret Service.

**Windows x64**. В MSYS2 CLANG64 установите пакеты из задания Windows в CI.
Для звука, видео и презентаций дополнительно нужны плагины GStreamer
good, bad, ugly и libav с x264enc, avdec_h264 и d3d11screencapturesrc.

```sh
export OPENSSL_MODULES="$(cygpath -m /clang64/lib/ossl-modules)"
cmake -G Ninja -S . -B .build/desktop -DBIZLINK_GUI=ON -DCMAKE_C_COMPILER=clang -DBIZLINK_GSTREAMER=ON
```

`-DBIZLINK_KERBEROS=OFF` собирает без входа через Kerberos. Для его тестов нужны `krb5-kdc`,
`krb5-admin-server` и `krb5-user` (на macOS `brew install krb5`), без них тесты пропускаются.

`-DBIZLINK_DICTATION=OFF` собирает без голосового ввода. С ним CMake скачивает исходный код
whisper.cpp (сверяется SHA-256); без сети распакуйте его и задайте `-DFETCHCONTENT_SOURCE_DIR_WHISPER`.
На x86-64 голосовому вводу нужен процессор с AVX2. Модели — файлы релиза `speech-models-1`,
другое место задаёт `BIZLINK_SPEECH_URL`. Этот релиз должен быть помечен как pre-release, иначе
проверка обновлений примет его за новую версию. Проверка `speech` в `BizLinkUiTest` работает
с `BIZLINK_TEST_SPEECH` (файл WAV, 16 кГц, моно) и `BIZLINK_TEST_MODELS`.

`-DBIZLINK_RDP=OFF` собирает без FreeRDP и без показа экрана по RDP.

На Windows и Ubuntu без `BIZLINK_GSTREAMER` собирается клиент без звонков,
презентаций и файлов. Завершите сборку на выбранной платформе

```sh
cmake --build .build/desktop
ctest --test-dir .build/desktop --output-on-failure
```

| Система | Запуск без подключения к серверу |
|---|---|
| macOS | `open -n .build/desktop/gui/BizLink.app --args --demo` |
| Ubuntu | `.build/desktop/gui/BizLink --demo` |
| Windows (CLANG64) | `.build/desktop/gui/BizLink.exe --demo` |

Тесты проверяют в том числе отказ при ответе открытым SIP вместо TLS,
обработку тестового XML Exchange и сценарии интерфейса. Опция
`BIZLINK_TEST_CODECS` добавляет проверку с синтетическим звуком и видео.
Реальные устройства, корпоративный Exchange, прохождение через Edge и
совместимость с клиентами собеседников требуют проверки на целевых системах.

## Переносимое ядро и консольные клиенты

CMake собирает библиотеку `bizlink_core`, интерактивный клиент `sfb-cli` и
диагностическую утилиту `sfb-smoke` без Swift и Apple Frameworks.

### Зависимости

- Ubuntu 24.04 — `sudo apt install build-essential cmake ninja-build pkg-config libglib2.0-dev libssl-dev libxml2-dev libkrb5-dev glib-networking python3`.
- macOS — нужны CMake, Ninja, Python 3 и pkgconf. После `scripts/build-deps.sh`
  выполните `source scripts/env.sh` перед сборкой CMake. Для TLS один раз
  выполните `scripts/build-portable-tls.sh`, затем в каждом новом терминале
  из корня проекта выполните `source scripts/portable-env.sh`. Это подключает
  модуль GIO OpenSSL из `.build` и файл корневых сертификатов `/etc/ssl/cert.pem`.
  Свой набор доверенных корней в PEM можно указать через `SSL_CERT_FILE`.
- Windows — используйте терминал MSYS2 CLANG64. Набор пакетов и настройка
  `OPENSSL_MODULES` приведены в [portable.yml](../.github/workflows/portable.yml).

### Сборка и тесты

```sh
cmake -G Ninja -S . -B .build/portable
cmake --build .build/portable
ctest --test-dir .build/portable --output-on-failure
```

Тесты запускают локальный SIP-сервер на свободном порту. После 401 сервер
проверяет наличие заголовка NTLM в повторном REGISTER и имитирует 200 или 403.
Отдельный тест отправляет клиенту локальный MESSAGE и проверяет текст
и подтверждение 200 OK. Пароли и TLS в локальных тестах не проверяются. Режим `tcp` разрешён только для
127.0.0.1 и всегда использует тестовый пароль.

## Устройство

```
vendor/sipe/            ядро SIPE 1.25.0, без изменений кроме перечисленных в vendor/README.vendor
Sources/CSipe/
  include/csipe.h       C API (события и команды)
  config/config.h       замена autotools config.h
  backend/              реализация sipe-backend.h для macOS:
    sfb-client.c          жизненный цикл, события, статус, IM, чаты, поиск, разметка
    sfb-net.c             TCP/TLS через Network.framework, DNS SRV через dnssd, таймеры на GCD
    sfb-buddy.c           контакт-лист, сведения о контактах, MIME multipart
    sfb-media.c           звонки, видео, ICE (libnice), SRTP (libsrtp2)
    sfb-audio.c           звук (VoiceProcessingIO), G.722 / G.711
    sfb-ft.c              передача файлов
    sfb-appshare.c        презентация
    sfb-rdp.c             просмотр окна, показанного по RDP (FreeRDP)
    sfb-share.c           показ своего экрана по RDP (FreeRDP)
Sources/SfbKit/         адаптеры macOS для видео, календаря и Keychain
gui/                    интерфейс Qt/QML и адаптеры платформ
portable/               переносимый бэкенд SIPE и консольные клиенты
```

Нативный бэкенд macOS обслуживает SIPE на последовательной очереди GCD.
Переносимый бэкенд использует главный цикл GLib.

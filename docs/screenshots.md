# ListForge в LuCI

[К установке](../README.md#install) · [Скачать пакеты](https://github.com/Ruslik31/ListForge/releases/latest) · [Первый список](../README.md#start)

Снимки сделаны в теме Proton2025. Для раздела «Форматы файлов» использована версия 1.2.3, для остальных экранов — 1.2.1. Для демонстрации в неё загружены вымышленные данные. Числа, домены и настройки относятся только к этому примеру. В собственной установке названия и источники выбираете вы.

[Главный экран](#main) · [Настройки сервиса](#settings) · [Источники и свои записи](#source) · [Объединение и вычитание](#combine) · [Расписание](#schedule) · [Исключения и сокращение](#exclude) · [Форматы файлов](#formats) · [Готовый результат](#files) · [Поиск](#search) · [Только через VPN](#vpn)

<a id="main"></a>
## 1. Главный экран

Вверху видны поиск и общие действия. У «Мультимедиа» 1 690 записей, две входящие сборки и один список на вычитание. Карточка показывает связь с политикой Detour. Внизу видны свободная память, место в хранилище и выбранные ограничения.

[Тёмная тема](listforge.png) · [Светлая тема](screenshots/light-main.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-main.png">
  <img src="listforge.png" alt="Четыре готовые сборки и свободная память роутера" width="960">
</picture>

<a id="settings"></a>
## 2. Настройки сервиса

Кнопка **Настройки** открывает общие параметры. На снимке файлы хранятся в `/tmp/listforge`, лимит данных и резерв составляют по 8 МиБ. Передача в Detour включена для демонстрации. На чистой установке этот переключатель выключен.

[Тёмная тема](screenshots/dark-settings.png) · [Светлая тема](screenshots/light-settings.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-settings.png">
  <img src="screenshots/dark-settings.png" alt="Память, каталог результатов и передача в Detour" width="828">
</picture>

<a id="source"></a>
## 3. Источники и свои записи

В карточке «Видео и стриминг» нажмите **Изменить состав**. В верхнем поле находятся источники с обновлением, в нижнем — записи, заданные вручную. В примере `lists.example.org` обозначает адрес вашего текстового файла. Для проверки внешнего источника можно оставить только `v2fly:twitch`.

[Тёмная тема](screenshots/dark-source.png) · [Светлая тема](screenshots/light-source.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-source.png">
  <img src="screenshots/dark-source.png" alt="Категория V2Fly, URL, домены, IPv4 и IPv6" width="828">
</picture>

<a id="combine"></a>
## 4. Объединение и вычитание

У «Мультимедиа» раскройте **Другие списки · добавить или вычесть**. В сборку попадают «Видео и стриминг» и «Музыка и подкасты». Из результата удаляются совпадения с «Исключениями». Изменения любого из трёх списков вызывают пересборку.

[Тёмная тема](screenshots/dark-combine.png) · [Светлая тема](screenshots/light-combine.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-combine.png">
  <img src="screenshots/dark-combine.png" alt="Два списка добавляются, один вычитается" width="828">
</picture>

<a id="schedule"></a>
## 5. Расписание

В списке «Видео и стриминг» выбрана проверка каждые 12 часов. Если источник внезапно вернёт меньше 100 записей в итоговой сборке, сохранится последняя удачная версия. У общего списка собственный таймер можно отключить.

[Тёмная тема](screenshots/dark-schedule.png) · [Светлая тема](screenshots/light-schedule.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-schedule.png">
  <img src="screenshots/dark-schedule.png" alt="Период обновления 720 минут и минимум 100 записей" width="828">
</picture>

<a id="exclude"></a>
## 6. Исключения и сокращение

В поле **Убрать из результата** обычное имя охватывает поддомены. Знак `=` оставляет исключение точным. Строка `192.0.2.128/25` удаляет половину сети `192.0.2.0/24`. Настройка повторов между политиками появляется при интеграции с Detour.

[Тёмная тема](screenshots/dark-exclude.png) · [Светлая тема](screenshots/light-exclude.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-exclude.png">
  <img src="screenshots/dark-exclude.png" alt="Приоритет политик, точное исключение домена и вычитание подсети" width="828">
</picture>

<a id="formats"></a>
## 7. Форматы файлов

Здесь выключено «Хранить общий TXT на роутере». Домены и сети остаются в отдельных файлах, а общий TXT доступен для скачивания в LuCI. Если другое приложение читает смешанный список по пути к `plain.txt`, оставьте галочку включённой. Дополнительно выбраны IPv4, IPv6, Clash и sing-box.

[Тёмная тема](screenshots/dark-formats.png) · [Светлая тема](screenshots/light-formats.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-formats.png">
  <img src="screenshots/dark-formats.png" alt="Настройка хранения общего TXT и дополнительные форматы" width="828">
</picture>

<a id="files"></a>
## 8. Готовый результат

Откройте **Файлы** и выберите формат. Кнопка **Копировать путь** доступна для сохранённых файлов. В Detour указывайте пути к отдельным спискам доменов и сетей. **Скачать** передаст полный файл браузеру. В окне отображается только начало большого файла.

[Тёмная тема](screenshots/dark-files.png) · [Светлая тема](screenshots/light-files.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-files.png">
  <img src="screenshots/dark-files.png" alt="Предпросмотр domains.txt, путь на роутере и скачивание" width="828">
</picture>

<a id="search"></a>
## 9. Поиск

Введите часть названия, код списка или название политики. Счётчик справа показывает число совпадений. Нажмите крестик или **Esc**, чтобы снова увидеть все карточки.

[Тёмная тема](screenshots/dark-search.png) · [Светлая тема](screenshots/light-search.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-search.png">
  <img src="screenshots/dark-search.png" alt="По запросу «музыка» найдена одна карточка из четырёх" width="960">
</picture>

<a id="vpn"></a>
## 10. Только через VPN

Раздел виден у подключённого доменного списка. Имена на снимке демонстрационные. Перед включением изучите [требования и ограничения защиты](detour.md), особенно для устройств с собственным DNS и сайтов на общих IP.

[Тёмная тема](screenshots/dark-vpn.png) · [Светлая тема](screenshots/light-vpn.png)

<picture>
  <source media="(prefers-color-scheme: light)" srcset="screenshots/light-vpn.png">
  <img src="screenshots/dark-vpn.png" alt="Защищённые домены в списке, подключённом к Detour" width="828">
</picture>

[Вернуться к README](../README.md) · [Как подключить Detour](detour.md)

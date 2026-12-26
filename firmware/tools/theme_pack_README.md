# Сборщик темы (`theme_pack.py`)

Скрипт читает исходный `theme.json`, перекодирует указанные в нём картинки
в **24-bit BMP без сжатия** и собирает готовый `*.theme.zip` для загрузки
в разделе тем на часах. ZIP использует режим **STORE** (без сжатия):
GIF и анимированные картинки не поддерживаются.

Требуется Python 3 и Pillow:

```powershell
python -m pip install pillow
```

## Структура исходников

```text
MyTheme/
  theme.json
  art/
    boot.png
    clock.png
    focus.png
    mini.png
    weather.png
    settings.png
```

`theme.json` может выглядеть так:

```json
{
  "format": 1,
  "id": "mytheme",
  "name": "Моя тема",
  "version": "1.0",
  "boot_ms": 5000,
  "colors": {
    "bg": "#0b0f14",
    "text": "#ece7dc",
    "muted": "#7d8fa2",
    "accent": "#ff5a47",
    "card": "#131a22",
    "line": "#243241"
  },
  "font": {
    "family": "pixel",
    "sizes": {
      "clock": 5,
      "date": 2,
      "title": 2,
      "label": 2,
      "value": 7,
      "hint": 1
    }
  },
  "images": {
    "boot": "art/boot.png",
    "carousel.clock": "art/clock.png",
    "carousel.focus": "art/focus.png",
    "carousel.mini": "art/mini.png",
    "carousel.weather": "art/weather.png",
    "carousel.settings": "art/settings.png"
  }
}
```

Сборщик проверяет `format`, `id`, `name` и карту `images`. Остальные поля
(`colors`, `font`, `boot_ms`, `version` и т. п.) переносятся в итоговый
`theme.json` без изменений; окончательную проверку этих полей будет делать
прошивка, когда появится загрузчик тем.

Обязательные слоты `images`:

| Слот | Размер | Файл в ZIP |
|---|---|---|
| `boot` | 240×240 | `boot.bmp` |
| `carousel.clock` | 32×32 | `icons/clock.bmp` |
| `carousel.focus` | 32×32 | `icons/focus.bmp` |
| `carousel.mini` | 32×32 | `icons/mini.bmp` |
| `carousel.weather` | 32×32 | `icons/weather.bmp` |
| `carousel.settings` | 32×32 | `icons/settings.bmp` |

`id`: 1–24 символа, только `a-z`, `0-9`, `-` и `_`, первый символ не `_`.
`name`: до 39 символов.

Для оформления Flip доступны дополнительные необязательные ключи цветов:
`flip_bg`, `flip_card`, `flip_text`, `flip_muted`, `flip_short`,
`flip_top`, `flip_bottom`, `flip_fg` (если не задать — останутся значения
Win95). Примеры готовых тем и их арт лежат в `firmware/themes/`; их ZIP
собираются в `firmware/assets/themes/` и вшиваются в прошивку скриптом
`tools/gen_bootstrap_assets.py`.

## Запуск

```powershell
python firmware\tools\theme_pack.py MyTheme\theme.json
```

По умолчанию рядом с `theme.json` создаётся `<id>.theme.zip`. Можно указать
другое имя:

```powershell
python firmware\tools\theme_pack.py MyTheme\theme.json -o MyTheme.theme.zip
```

Если исходные картинки не того размера, сборщик остановится с ошибкой.
Ключ `--resize` разрешает автоматическое масштабирование: заставка —
Lanczos, иконки — nearest neighbour (чтобы не размывать пиксель-арт).

## Прозрачность иконок

24-bit BMP не хранит альфа-канал. В пяти иконках карусели прозрачность
кодируется цветом-ключом **`#FF00FF`**:

- пиксели исходника с альфа-каналом меньше 128 заменяются на `#FF00FF`;
- остальные пиксели остаются как есть;
- если непрозрачный пиксель иконки сам равен `#FF00FF`, сборщик сообщит
  об ошибке — такую иконку нужно перекрасить.

Лучше делать иконки 32×32 PNG с прозрачным фоном. Если альфа-канала нет,
иконка получится непрозрачной; сборщик выведет предупреждение.
Для заставки альфа-канал композитится на чёрный фон.

## Результат

ZIP содержит:

```text
theme.json
boot.bmp
icons/clock.bmp
icons/focus.bmp
icons/mini.bmp
icons/weather.bmp
icons/settings.bmp
```

В `theme.json` внутри ZIP пути `images` уже указывают на эти BMP-файлы;
исходные PNG в архив не попадают. Все BMP — 24-bit `BI_RGB`, без сжатия,
ZIP-записи — STORE (без deflate). Заставка занимает ~173 КБ, каждая
иконка — ~3,1 КБ; весь архив — около 190 КБ.

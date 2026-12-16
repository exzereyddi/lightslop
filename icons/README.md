# LightSlop — иконка

Генератор иконки приложения: собирает `src/app.ico` — резкий на всех размерах
(16 / 24 / 32 / 48 / 64 / 128 / 256, 32bpp PNG-кадры).

## Сборка иконки

```powershell
powershell -ExecutionPolicy Bypass -File .\gen_icon.ps1
```

Скрипт пишет:
- `..\src\app.ico` — иконка для сборки (её подхватывает `build.bat` через `rc`);
- `preview.png` — превью 256px.

После генерации пересобери проект (`build.bat`), `rc` перевшивает `app.ico`.

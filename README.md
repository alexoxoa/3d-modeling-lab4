# ЛР № 4. Формирование изображения трёхмерной поверхности

Вариант 4. Программа на C++17 читает карту `data/DepthMap_4.dat`, строит сетку, сохраняет её и формирует 24-битный BMP. Для настроек используется стандартный компонент Windows.Data.Json из Windows SDK.

## Сборка и запуск

Нужны Windows, Visual Studio 2022 или Build Tools с компонентом «Разработка классических приложений на C++» и Windows SDK с заголовками C++/WinRT. Команды для PowerShell из папки работы

```powershell
.\build.bat
.\build\lab4.exe .\config\lambert.json
.\build\lab4.exe .\config\blinn-phong.json
.\build\lab4.exe .\config\oren-nayar.json
```

| Конфигурация | Модель | Файлы в `out/` |
|---|---|---|
| `lambert.json` | Ламберта | `lambert.bmp`, `DepthMap_4.obj` |
| `blinn-phong.json` | Фонга-Блинна | `blinn-phong.bmp`, `DepthMap_4.ply` |
| `oren-nayar.json` | Орена-Найара | `oren-nayar.bmp`, `DepthMap_4.wrl` |

Модель и формат сетки выбираются независимо. Допустимые значения `reflection_model.name` указаны в названиях конфигураций. Для `output.format` используются `obj`, `ply` или `vrml` с расширениями `.obj`, `.ply` и `.wrl` соответственно. Пути привязаны к папке JSON. В ЛР № 4 исходный DAT содержит два числа double с высотой и шириной, затем значения глубины double по строкам. Ноль обозначает фон. Размер карты варианта составляет 267 × 190, сетка содержит 40 867 вершин и 79 148 треугольников.

## Git и сдача

Команды выполняются из папки уже клонированного репозитория для ЛР № 3 и № 4. Для ЛР № 3, если она ещё отсутствует в истории, сначала положить в папку `lab3/` её `src/`, `data/DepthMap_4.dat` и `build.bat`, затем сделать отдельный коммит.

```powershell
git add -- lab3
git commit -m "Add laboratory work 3"
```

В папку `lab4/` того же клона положить `src/`, `config/`, `data/`, `build.bat`, `README.md` и `.gitignore`. Затем выполнить

```powershell
git add -- lab4
git diff --cached --stat
git commit -m "Add laboratory work 4"
git push
git remote get-url origin
```

Вписать адрес главной страницы репозитория в `repo-url` в начале `report.typ` и пересобрать PDF из корня ГУАП. Тот же адрес приложить в ЛК при загрузке работы. Для закрытого репозитория дать преподавателю доступ.

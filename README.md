# basketball-3k2027

Прототип баскетбольного симулятора на **Unreal Engine 5 (C++)**. Первая версия: игрок бросает мяч в кольцо, даётся 5 попыток, считаются попадания.

![ball](SourceArt/Models/SM_Basketball.png) ![rim](SourceArt/Models/SM_RimNet.png)

## Управление

| Xbox геймпад | Клавиатура | Действие |
|---|---|---|
| левый стик | `WASD` | движение с ведением мяча (игрок всегда развёрнут к кольцу) |
| флик правым стиком в сторону свободной руки (или `LB`/`RB`) | `Q` | кроссовер: перевод мяча в другую руку |
| `X` (или `A`) | `SPACE` | бросок: жми, когда бегунок на шкале в **зелёной** зоне |
| `X` на ходу рядом с кольцом | `SPACE` + `WASD` | лей-ап (ближе 3.5 м к кольцу, стик отклонён) |
| `Menu` | `R` | начать заново |

Зелёная зона = чистое попадание, жёлтая = мяч на дужке, мимо = промах. Ранний тайминг даёт недолёт, поздний перелёт.

## Запуск на Windows 11

1. **Epic Games Launcher** → Unreal Engine → Library → установить **UE 5.8** (подойдёт и 5.4+, см. ниже).
2. **Visual Studio 2022** (Community бесплатна) с workload'ами **Desktop development with C++** и **Game development with C++** (в нём отметь *Unreal Engine installer* и последний *Windows SDK*).
3. `git clone https://github.com/Bezludnev/basketball-3k2027.git`
4. Двойной клик по `Basketball3K.uproject` → на вопрос *"Missing Basketball3K modules... rebuild now?"* ответить **Yes**. Первая сборка C++ займёт 1–3 минуты.
   - Если ругается на сборку: правый клик по `.uproject` → **Generate Visual Studio project files**, открыть `Basketball3K.sln`, конфигурация **Development Editor / Win64**, `Ctrl+Shift+B`, потом снова открыть `.uproject`.
5. В редакторе нажать **Play** (или `Alt+P`). Кликни в окно игры, чтобы оно получило фокус клавиатуры.

При первом запуске редактор сам импортирует модели из `SourceArt/Models` в `Content/Models` (смотри Output Log, строки `[Basketball3K]`). Если импорт не сработал, игра всё равно идёт, кольцо и мяч рисуются примитивами.

**Другая версия движка:** правый клик по `Basketball3K.uproject` → *Switch Unreal Engine version...* → выбрать свою.

## Как устроено

Вся сцена собирается кодом в рантайме, бинарных `.umap`/`.uasset` в репозитории нет (кроме моделей, которые импортируются автоматически). Карта по умолчанию пустая `/Engine/Maps/Entry`, всё остальное спавнит GameMode.

| Файл | Что делает |
|---|---|
| `BBGameMode` | спавнит площадку, кольцо, свет; задаёт pawn и HUD |
| `BBCourt` | паркет и разметка FIBA (трёхочковая 6.75 м, штрафная, зона) |
| `BBHoop` | щит, стойка, кольцо 45.7 см на высоте 3.05 м; коллизия дужки = 32 маленькие сферы |
| `BBBall` | мяч 24 см, 0.62 кг, физика Chaos + CCD, отскок 0.72 |
| `BBShooter` | pawn: ввод (геймпад/клавиатура), движение, ведение, кроссовер, логика попыток и шкалы; запасная фигура из примитивов с процедурным jump shot (monotone cubic splines, two-bone IK), если манекен не импортирован |
| `BBCharacterAnimComponent` | скелетный персонаж: манекен, локомоция, mocap ведения и броска, мяч в руках синхронно с кистями. Правил игры не знает, получает состояние от `BBShooter` |
| `BBAnimInstance` | анимация из кода: базовые лупы, слой верха тела, one-shot action, IK рук, поправки разворота клипов |
| `BBClipAnalysis` | разбор mocap-клипов при загрузке: касания мяча руками, момент релиза, разворот клипа, траектория отскока |
| `BBMoveSet` | data asset «набор анимаций»: какие клипы и с какими таймингами. Меняется без перекомпиляции, `-MoveSet=/Game/...` в командной строке |
| `BBHUD` | счёт, точки попыток, шкала силы, сообщения SWISH / SCORE / MISS / AIRBALL |
| `Tools/blender/make_models.py` | генерирует модели кольца с сеткой и мяча в Blender (`blender -b -P make_models.py`) |
| `Content/Python/init_unreal.py` | автоимпорт FBX при старте редактора |
| `Tools/blender/cmu_add_dummy_mesh.py` | делает FBX-скелеты без меша (CMU) пригодными для Unreal: добавляет «палочного человечка», чинит единицы (`blender -b --factory-startup -P cmu_add_dummy_mesh.py -- <in> <out>`) |
| `Tools/unreal/retarget_mocap.py` | импорт стороннего mocap со своим скелетом, IK Rig + IK Retargeter, пакетный перенос клипов на манекена (`UnrealEditor-Cmd ... -run=pythonscript -script="retarget_mocap.py --src <dir> --name CMU"`) |
| `Tools/unreal/create_moveset.py` | создаёт `DA_MoveSet_<name>` из выбранных клипов (`--name CMU --dribble ... --shot ...`) |

Физика броска: скорость считается по баллистике так, чтобы мяч прошёл через центр кольца под углом вылета 55°, затем ошибка тайминга превращается в ошибку скорости (±0.6% в зелёной зоне), плюс небольшой случайный разброс по направлению. Дальше всё решает физика: отскоки от дужки и щита честные.

Параметры (угол, ширина зон, скорость шкалы, число попыток) вынесены в `UPROPERTY` в `BBShooter.h`.

## Mocap

Что сработало и что нет с анимацией и mocap: [docs/animation-findings.md](docs/animation-findings.md).

Клипы CMU: The data used in this project was obtained from mocap.cs.cmu.edu. The database was created with funding from NSF EIA-0196217. Сторонние анимации (`Content/Mocap`) в git не хранятся: каждый импортирует их у себя скриптами выше.

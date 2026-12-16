#import "config.typ": project
#show: project.with(title: "Удосконалення системи розпізнавання дронів у відеопотоці")
#include "chapters/0_title.typ"

#include "chapters/task.typ"

#outline(
	title: "Зміст",
  indent: auto
)

#set page(
  header: context {
    let p = counter(page).get().first()
    if p >= 1 {
      set text(size: 14pt, font: ("Times New Roman", "Liberation Serif"), weight: 150)
      align(right)[#p]
    }
 	}
)
#counter(page).update(1)

#heading(numbering: none, outlined: true)[Перелік умовних позначень та скорочень]
#grid(
  columns: (3cm, 1fr),
  row-gutter: 0.8em,
  [БПЛА], [– безпілотний літальний апарат],
  [ЕПР], [– ефективна площа розсіювання],
  [НРК], [– наземний роботизований комплекс],
  [ОСРЧ], [– операційна система реального часу],
  [РЕР], [– радіоелектронна розвідка],
  [ШІМ], [– широтно-імпульсна модуляція],
  [CLI], [– Command Line Interface (інтерфейс командного рядка)],
  [DBSCAN], [– Density-Based Spatial Clustering of Applications with Noise],
  [EMA], [– Exponential Moving Average (експоненційне ковзне середнє)],
  [FAST], [– Features from Accelerated Segment Test],
  [FPS], [– Frames Per Second (кадрів за секунду)],
  [ISO], [– International Organization for Standardization],
  [POSIX], [– Portable Operating System Interface],
  [SIMD], [– Single Instruction, Multiple Data (одна інструкція – багато даних)],
  [SRAM], [– Static Random Access Memory],
  [TOML], [– Tom's Obvious Minimal Language],
  [TUI], [– Text User Interface (текстовий інтерфейс користувача)],
  [IO], [– Input Output (ввід вивід)]
)

#include "chapters/1_descr.typ"
#include "chapters/2_arch.typ"
#include "chapters/3_frames_anal.typ"
#include "chapters/4_tracking.typ"
#include "chapters/5_eval.typ"

#bibliography("chapters/references.bib", title: "Список використаних джерел", style: "ieee", full: true)

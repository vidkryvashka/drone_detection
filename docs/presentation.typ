// ============================================================================
// Університетська презентація до захисту магістерської роботи (7 хв, 16:9)
// Львівський національний університет імені Івана Франка
// ============================================================================

#let lnu-navy     = rgb("#132B55")
#let lnu-blue     = rgb("#2B579A")
#let accent-green = rgb("#157347")
#let accent-red   = rgb("#B42318")
#let ink          = rgb("#1E2430")
#let muted        = rgb("#5B6577")
#let card-bg      = rgb("#F5F7FB")
#let card-border  = rgb("#D6DFEC")
#let line-gray    = rgb("#E2E8F0")

#set page(
  width: 25.4cm,
  height: 14.2875cm,
  fill: white,
  margin: (top: 0cm, bottom: 0cm, left: 0cm, right: 0cm),
)

#set text(
  font: ("PT Sans", "Helvetica Neue", "Arial"),
  size: 11.5pt,
  fill: ink,
  lang: "uk",
)

#set par(leading: 0.5em, justify: false)
#set list(marker: text(fill: lnu-blue, weight: "bold")[▪], spacing: 0.45em, indent: 0.2em)
#set enum(spacing: 0.45em, indent: 0.2em)

#show raw.where(block: false): it => box(
  fill: rgb("#EEF2F8"),
  inset: (x: 3pt, y: 1pt),
  radius: 2.5pt,
  text(font: ("DejaVu Sans Mono", "Courier New"), size: 9.5pt, fill: lnu-navy, it),
)

// --- Допоміжні компоненти ---

#let card(title: none, accent: lnu-navy, fill: card-bg, body) = {
  block(
    width: 100%,
    fill: fill,
    stroke: (left: 3pt + accent, rest: 0.6pt + card-border),
    radius: (right: 4pt, left: 1pt),
    inset: (x: 10pt, y: 8pt),
    [
      #if title != none {
        text(size: 11.8pt, weight: "bold", fill: accent)[#title]
        v(3.5pt)
      }
      #body
    ],
  )
}

#let kpi(value, label, sub: none, accent: lnu-navy) = {
  block(
    width: 100%,
    fill: card-bg,
    stroke: (top: 3pt + accent, rest: 0.6pt + card-border),
    radius: 4pt,
    inset: (x: 10pt, y: 9pt),
    align(center)[
      #text(size: 22pt, weight: "bold", fill: accent)[#value] \
      #v(2pt)
      #text(size: 10.5pt, weight: "bold", fill: ink)[#label]
      #if sub != none {
        linebreak()
        v(1pt)
        text(size: 9.5pt, fill: muted)[#sub]
      }
    ],
  )
}

#let slide(title, subtitle: none, body) = {
  pagebreak(weak: true)
  block(
    width: 100%,
    height: 100%,
    inset: (x: 1.2cm, top: 0.75cm, bottom: 0.55cm),
    [
      // Верхній колонтитул
      #align(left, [
        #text(size: 19pt, weight: "bold", fill: lnu-navy)[#title]
        #if subtitle != none {
          linebreak()
          text(size: 10.5pt, fill: muted)[#subtitle]
        }
      ])
      #v(5pt)
      #line(length: 100%, stroke: 1.2pt + lnu-navy)
      #v(10pt)

      // Основний вміст
      #body

      // Нижній колонтитул
      #v(1fr)
      #align(bottom, [
      	#align(right, [
          #context text(size: 9.5pt, weight: "bold", fill: lnu-navy)[
            #counter(page).display("1 / 1", both: true)
          ]
        ])
      ])
    ]
  )
}

#let pipe-box(num, title, desc, highlight: false) = {
  block(
    width: 100%,
    fill: if highlight { rgb("#EBF1FA") } else { card-bg },
    stroke: (top: 2.5pt + if highlight { lnu-navy } else { lnu-blue }, rest: 0.6pt + card-border),
    radius: 4pt,
    inset: (x: 7pt, y: 8pt),
    align(center)[
      #text(size: 9pt, weight: "bold", fill: lnu-blue)[ЕТАП #num] \
      #v(2pt)
      #text(size: 11.5pt, weight: "bold", fill: lnu-navy)[#title] \
      #v(3pt)
      #text(size: 9.5pt, fill: ink)[#desc]
    ],
  )
}

// ============================================================================
// СЛАЙД 1: ТИТУЛЬНИЙ
// ============================================================================
#block(
  width: 100%,
  height: 100%,
  [
    #rect(width: 100%, height: 5pt, fill: lnu-navy)
    #block(
      width: 100%,
      height: 100% - 5pt,
      inset: (x: 1.4cm, top: 0.9cm, bottom: 0.9cm),
      [
        // Шапка: лого + факультет
        #grid(
          columns: (auto, 1fr),
          align: (left + horizon, right + horizon),
          image("images/LNU.png", height: 1.45cm),
          align(right)[
            #text(size: 11pt, weight: "bold", fill: lnu-navy)[
              Факультет прикладної математики та інформатики
            ] \
            #text(size: 10pt, fill: muted)[
              Кафедра дискретного аналізу та інтелектуальних систем
            ]
          ],
        )

        #v(0.6cm)

        // Центральний блок: назва + прев'ю роботи
        #grid(
          columns: (1.32fr, 1fr),
          column-gutter: 1.0cm,
          align: (left + horizon, center + horizon),
          [
            #text(size: 10.5pt, weight: "bold", fill: lnu-blue, tracking: 0.6pt)[
              МАГІСТЕРСЬКА КВАЛІФІКАЦІЙНА РОБОТА
            ]
            #v(5pt)
            #text(size: 23pt, weight: "bold", fill: lnu-navy)[
              Удосконалення системи розпізнавання дронів у відеопотоці
            ]
            #v(9pt)
            #rect(width: 3.8cm, height: 3pt, fill: lnu-blue)
            #v(9pt)
            #text(size: 11pt, fill: muted)[
              Низькорівневий конвеєр реального часу на ISO C99: \
              FAST-9 · сітковий DBSCAN · 2D-фільтр Калмана · модель достовірності
            ]
          ],
          block(
            stroke: 0.8pt + card-border,
            radius: 4pt,
            inset: 5pt,
            fill: card-bg,
            [
              #image("images/kalman.jpg", width: 100%)
              #v(3pt)
              #align(center)[
                #text(size: 9pt, fill: muted)[Супроводження цілі та 5-кроковий прогноз траєкторії]
              ]
            ],
          ),
        )

        #v(1fr)
        #line(length: 100%, stroke: 0.6pt + line-gray)
        #v(8pt)

        // Відомості про автора та керівника
        #grid(
          columns: (1fr, 1fr, auto),
          align: (left + bottom, left + bottom, right + bottom),
          [
            #text(size: 10pt, fill: muted)[Виконав:] \
            #text(size: 11.5pt, weight: "bold", fill: ink)[Клюфас Северин Олегович] \
            #text(size: 10pt, fill: muted)[група ПМІМ-23, спеціальність F3 Комп'ютерні науки]
          ],
          [
            #text(size: 10pt, fill: muted)[Науковий керівник:] \
            #text(size: 11.5pt, weight: "bold", fill: ink)[Притула Микола Миколайович] \
            #text(size: 9pt, fill: muted)[доктор фіз-мат наук, професор]
          ],
          align(right)[
            #text(size: 11.5pt, weight: "bold", fill: lnu-navy)[Львів – 2026]
          ],
        )
      ],
    )
  ],
)

// ============================================================================
// СЛАЙД 2: ПОСТАНОВКА ЗАДАЧІ ТА МОТИВАЦІЯ
// ============================================================================
#slide(
  "Постановка задачі та мотивація",
  subtitle: "Чому пасивний оптичний канал і класичний конвеєр на C99 без нейромереж",
)[
  #grid(
    columns: (1.05fr, 1fr),
    column-gutter: 16pt,
    [
      #card(title: "Проблема та обмеження", accent: accent-red)[
        - Малі розміри БПЛА ($5 times 5$–$25 times 25$ px на дистанції) та низька ЕПР ускладнюють виявлення.
        - Пасивний оптичний канал не випромінює сигналів і не залежить від радіоканалу цілі.
        - На вбудованих платформах важкі нейромережі обмежуються затримками та енергоспоживанням.
        - *Попередній прототип* (ESP32-CAM + FreeRTOS) давав лише *≈ 2 FPS* і не фільтрував коливання фону.
      ]
    ],
    [
      #card(title: "Мета та завдання роботи", accent: lnu-navy)[
        *Мета:* створити швидкий і стійкий конвеєр виявлення та супроводження БПЛА на *ISO C99* без OpenCV.
        #v(5pt)
        1. Побудувати швидкий цикл *FAST-9 → DBSCAN $O(N)$*.
        2. Компенсувати власний рух камери медіаною фону.
        3. Інтегрувати *2D-фільтр Калмана* та квадратичну екстраполяцію з демпфуванням.
        4. Реалізувати *модель кінематичної достовірності* для усунення перескоків на шум.
        5. Перевірити швидкодію і точність на розмічених відеопослідовностях.
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 3: АРХІТЕКТУРА КОНВЕЄРА
// ============================================================================
#slide(
  "Архітектура потокового конвеєра",
  subtitle: "Модульна реалізація на ISO C99 із масштабонезалежним конфігуруванням",
)[
  #v(4pt)
  #grid(
    columns: (1fr, 14pt, 1fr, 14pt, 1fr, 14pt, 1fr, 14pt, 1fr),
    align: center + horizon,
    pipe-box("1", "Кадр GRAY", "stb_image\n1 байт/px\n(×3 менше пам'яті)"),
    text(size: 16pt, weight: "bold", fill: lnu-blue)[→],
    pipe-box("2", "FAST-9", "ID3-дерево\n≈2.2 пер./px\n8-зв'язний NMS"),
    text(size: 16pt, weight: "bold", fill: lnu-blue)[→],
    pipe-box("3", "DBSCAN O(N)", "Просторова сітка\n3×3 комірки\nВторинне злиття"),
    text(size: 16pt, weight: "bold", fill: lnu-blue)[→],
    pipe-box("4", "Трекер + KF", "2D Калман\nКаскадні пари\nКінематика", highlight: true),
    text(size: 16pt, weight: "bold", fill: lnu-blue)[→],
    pipe-box("5", "Вихід", "Прогноз +1..+5\nМетрики JSON\nЕкспорт FFmpeg"),
  )

  #v(14pt)

  #grid(
    columns: (1fr, 1fr),
    column-gutter: 16pt,
    [
      #card(title: "Масштабонезалежна параметризація", accent: lnu-blue)[
        На старті обчислюється діагональ кадру:
        #text(size: 10.5pt)[
          $ D_("diag") = op("round")(sqrt(W^2 + H^2)), \ D_("px") = max(1, op("round")((D_("diag") dot P_("diag")) / 100)). $
        ]
        Один конфіг працює без переналаштування для 360p–4K (`dbscan.max_distance = 3.0%`, `track.max_distance = 1.8%`).
      ]
    ],
    [
      #card(title: "Інженерні рішення та конфігурування", accent: lnu-navy)[
        - *Конфіг:* двошаровий — файл `config.toml` (`[dbscan]`, `[track]`) + CLI-прапорці для шляхів вводу-виводу.
        - *Пам'ять:* власний `vector_t`, прямі 1D-буфери `image_t`, стекові робочі буфери без покадрових алокацій.
        - *Візуалізація:* перехід у RGB лише при експорті; швидкий шлях для `dim_coefficient = 0`.
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 4: FAST-9 ТА СІТКОВИЙ DBSCAN
// ============================================================================
#slide(
  "Виділення ознак (FAST-9) та сітковий DBSCAN",
  subtitle: "Точна просторова кластеризація зі складністю O(N) без апроксимації",
)[
  #grid(
    columns: (1.2fr, 1fr),
    column-gutter: 16pt,
    [
      #card(title: "FAST-9 (детекція кутів)", accent: lnu-blue)[
        - Коло Брезенхема ($R = 3$, 16 точок), дуга з 9 яскравіших/темніших пікселів за порогом `t = 40`.
        - Бінарне дерево рішень ID3 (≈ 2.2 перевірки/піксель) + 8-зв'язне придушення немаксимумів (`fast9CornerScore`).
      ]
      #v(8pt)
      #card(title: "Оптимізований DBSCAN O(N)", accent: lnu-navy)[
        - Замість перебору $O(N^2)$ — плоска рівномірна сітка з коміркою $c = epsilon$ (гістограма → `cell_offsets` → `sorted_indices`).
        - Перевірка лише околиці $3 times 3$ комірок дає *математично тотожний* результат; сітка (≈ 510 комірок) вміщується у *кеш L1*.
        - Повторне використання буферів BFS на стеку та вторинне злиття центроїдів ($2 epsilon$) при $> 24$ кластерах.
      ]
    ],
    [
      #block(stroke: 0.6pt + card-border, radius: 4pt, inset: 4pt, fill: card-bg)[
        #image("images/fast9.jpg", width: 100%, height: 3.6cm, fit: "cover")
        #v(2pt)
        #align(center)[#text(size: 8.8pt, fill: muted)[Ключові точки FAST-9 на фоні рослинності]]
      ]
      #v(7pt)
      #block(stroke: 0.6pt + card-border, radius: 4pt, inset: 4pt, fill: card-bg)[
        #image("images/dbscan_mavic.jpg", width: 100%, height: 3.6cm, fit: "cover")
        #v(2pt)
        #align(center)[#text(size: 8.8pt, fill: muted)[Кластеризація DBSCAN та виділення центроїдів]]
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 5: ПРОБЛЕМА БАЗОВОГО ТРЕКІНГУ
// ============================================================================
#slide(
  "Проблема базового трекінгу на природному фоні",
  subtitle: "Чому проста різниця координат призводить до «телепортації» мітки",
)[
  #grid(
    columns: (1.05fr, 1fr),
    column-gutter: 16pt,
    [
      #card(title: "4 системні причини зривів", accent: accent-red)[
        1. *«Броунівський рух» центроїдів:* флуктуації точок FAST-9 на листі створюють хибні миттєві сплески швидкості.
        2. *Необмежене $"Score" = D^2 dot "Age"$:* нерухомий старий кластер (`age = 200`) при зсуві на 3 px перебиває реальний дрон.
        3. *Скидання при пропуску 1 кадру:* ігнорування `missed_frames > 0` миттєво перекидає ціль на випадковий кластер у протилежному кінці кадру.
        4. *Жадібна асоціація:* порядок обходу центрів дозволяє шумовому кластеру перехопити трек дрона.
      ]
      #v(8pt)
      #block(
        width: 100%,
        fill: rgb("#FDF2F2"),
        stroke: 0.8pt + rgb("#F5C2C7"),
        radius: 4pt,
        inset: (x: 10pt, y: 7pt),
        text(size: 11pt, fill: accent-red, weight: "bold")[
          Наслідок у базовій версії: 107 різких стрибків цілі (> 80 px) за 720 кадрів — у середньому раз на 6–7 кадрів.
        ],
      )
    ],
    [
      #block(stroke: 0.6pt + card-border, radius: 4pt, inset: 6pt, fill: card-bg)[
        #image("images/tracking.jpg", width: 100%)
        #v(5pt)
        #align(center)[
          #text(size: 9.5pt, fill: muted)[
            Базове супроводження: фонові кластери конкурують із траєкторією дрона за відсутності інерційної моделі
          ]
        ]
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 6: 2D-ФІЛЬТР КАЛМАНА ТА НЕЛІНІЙНИЙ ПРОГНОЗ
// ============================================================================
#slide(
  "2D-фільтр Калмана, асоціація та прогноз траєкторії",
  subtitle: "Згладжування шуму центроїдів, каскадні пари та 5-крокова екстраполяція",
)[
  #grid(
    columns: (1.15fr, 1fr),
    column-gutter: 16pt,
    [
      #card(title: "Аналітичний 2D-фільтр Калмана (Constant Velocity)", accent: lnu-navy)[
        Незалежні фільтри по $x, y$ зі станом $bold(x)_k = [p_k, v_k]^T$, $Q_("pos") = 0.2$, $Q_("vel") = 1.5$, $R = 4.0$:
        $ bold(x)_(k|k-1) = mat(1, Delta t; 0, 1) bold(x)_(k-1), quad bold(x)_k = bold(x)_(k|k-1) + bold(K)(z_k - p_(k|k-1)). $
        Для шуму фону з нульовим середнім оцінена швидкість $bold(v) -> 0$.
      ]
      #v(8pt)
      #card(title: "Каскадна асоціація та медіанний фон", accent: lnu-blue)[
        - *3 етапи:* спершу захоплена ціль і треки з $C >= 0.35$, далі глобальне сортування найближчих пар, потім нові треки (бутстреп-строб $1.55 D_("max")$).
        - *Фон:* покомпонентна *медіана* швидкостей (без урахування захопленого дрона) замість середнього арифметичного.
      ]
    ],
    [
      #block(stroke: 0.6pt + card-border, radius: 4pt, inset: 4pt, fill: card-bg)[
        #image("images/kalman.jpg", width: 100%, height: 4.5cm, fit: "cover")
        #v(2pt)
        #align(center)[
          #text(size: 8.8pt, fill: muted)[
            Червоний — локалізація; салатовий → помаранчевий — прогноз $+1 dots +5$
          ]
        ]
      ]
      #v(7pt)
      #card(title: "Квадратична екстраполяція (+1..+5 кроків)", accent: accent-green)[
        EMA-прискорення $bold(a)_k$ з насиченням і гіперболічним демпфуванням:
        #text(size: 10pt)[
          $ hat(bold(p))_(k+s|k) = bold(p)_(k|k) + bold(v)_(k|k) s + 1 / 2 bold(a)_k s^2 dot 1 / (1 + 0.18 s). $
        ]
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 7: МОДЕЛЬ КІНЕМАТИЧНОЇ ДОСТОВІРНОСТІ ТА ІНЕРЦІЇ
// ============================================================================
#slide(
  "Модель кінематичної достовірності та інерції",
  subtitle: "Дрон рухається за інерцією і не може раптово опинитися на іншому краю кадру",
)[
  #grid(
    columns: (1fr, 1fr),
    column-gutter: 16pt,
    [
      #card(title: "1. Обмежена достовірність треку C ∈ [0, 1]", accent: lnu-navy)[
        Замість необмеженого $D^2 dot "Age"$ кожен кадр формує свідчення $E_k = S_("spd") dot S_("dir") dot S_("pred")$:
        - *Насичувана швидкість:* $S_("spd") = D^2 / (D^2 + D_("thresh")^2)$ — одиничний викид не перекриває стабільний політ.
        - *Інерція напрямку:* косинус $cos theta$ між $bold(v)_("rel", k)$ і $bold(v)_("rel", k-1)$ відсікає коливальний шум ($cos theta <= -0.25$).
        - *Узгодженість із Калманом:* штраф за велику нев'язку $norm(bold(r)_k)_2^2 / D_("max")^2$.
        - Асиметричне згасання: повільне при зависанні/розвороті цілі ($0.93$), швидше для шуму ($0.84$).
      ]
    ],
    [
      #card(title: "2. Інерційне утримання", accent: lnu-blue)[
        - *Коустинг:* при пропуску 1–5 кадрів ціль ведеться за прогнозом Калмана без скидання захоплення.
        - *Просторовий бар'єр* для віддаленого кандидата на відстані $d$:
        $ P_("spatial") = 1 + 2.8 h dot C_("barrier") dot min(1, 3 d / D_("diag")). $
        - *Інерційний «привид»:* після зникнення треку стан `ghost_kf` короткочасно допомагає підхопити дрон уздовж траєкторії (з негайним скиданням при виході за межі кадру).
        - *Налаштування в TOML:* `track.confidence_hardness` ($h >= 0$; `0` — вимкнено, `1.0` — базовий, `>1.0` — жорсткіше утримання).
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 8: РЕЗУЛЬТАТИ — ТОЧНІСТЬ ЛОКАЛІЗАЦІЇ ТА СТРИБКИ
// ============================================================================
#slide(
  "Результати: точність локалізації та усунення стрибків",
  subtitle: "Експериментальна перевірка на 720 і 3527 розмічених кадрах реального польоту (640×360)",
)[
  #grid(
    columns: (1fr, 1fr, 1fr),
    column-gutter: 14pt,
    kpi("107 → 2", "Стрибки цілі (> 80 px)", sub: "Зменшення на 98.1% (720 кадрів)", accent: accent-green),
    kpi("5.68 %", "Похибка локалізації", sub: "Проти 10.66% базової / 8.04% Калмана", accent: lnu-navy),
    kpi("2.31 %", "Прогноз на +1 крок", sub: "Промахи >5%: 12.91% → 6.14% (-52.4%)", accent: lnu-blue),
  )

  #v(14pt)

  #set table(
    stroke: 0.5pt + card-border,
    inset: (x: 9pt, y: 6.5pt),
    fill: (x, y) => if y == 0 { lnu-navy } else if y == 3 { rgb("#EAF6EE") } else if calc.odd(y) { card-bg } else { white },
  )
  #show table.cell.where(y: 0): set text(fill: white, weight: "bold", size: 11pt)

  #table(
    columns: (1.9fr, 1fr, 1fr, 1fr, 1fr),
    align: (left, center, center, center, center),
    [Етап розвитку трекера], [Похибка $E_("rel")$\ (720 к.)], [Стрибки >80 px\ (720 к.)], [Похибка $E_("rel")$\ (3527 к.)], [Промахи +1 >5%\ (3527 к.)],
    [Базовий кінематичний трекер], [10.66 %], [—], [—], [—],
    [2D-фільтр Калмана (до оптимізації)], [8.04 %], [107], [10.08 %], [16.76 %],
    [*Калман + модель достовірності ($h = 1.0$)*], [*5.68 %*], [*2*], [*7.43 %*], [*9.81 %*],
  )
]

// ============================================================================
// СЛАЙД 9: ГОРИЗОНТИ ПРОГНОЗУ ТА ВПЛИВ CONFIDENCE_HARDNESS
// ============================================================================
#slide(
  "Прогноз траєкторії та параметр confidence_hardness",
  subtitle: "Точність екстраполяції на +1..+5 кадрів і керований баланс жорсткості (720 кадрів)",
)[
  #set table(
    stroke: 0.5pt + card-border,
    inset: (x: 6.5pt, y: 5.5pt),
    fill: (x, y) => if y == 0 { lnu-navy } else if calc.odd(y) { card-bg } else { white },
  )
  #show table.cell.where(y: 0): set text(fill: white, weight: "bold", size: 10pt)

  #grid(
    columns: (1fr, 1.08fr),
    column-gutter: 14pt,
    [
      #text(size: 12pt, weight: "bold", fill: lnu-navy)[Точність за горизонтами ($h = 1.0$, у дужках — до змін)]
      #v(5pt)
      #text(size: 10.5pt)[
        #table(
          columns: (0.6fr, 0.7fr, 1.35fr, 1.45fr),
          align: center,
          [Крок], [Зсув], [Похибка], [Промахи >5%],
          [+1], [33 мс], [*2.31%* (4.43%)], [*6.14%* (12.91%)],
          [+2], [67 мс], [*2.69%* (4.75%)], [*6.46%* (13.23%)],
          [+3], [100 мс], [*3.16%* (5.13%)], [*7.55%* (13.86%)],
          [+4], [133 мс], [*3.71%* (5.62%)], [*10.03%* (15.54%)],
          [+5], [167 мс], [*4.29%* (6.13%)], [*13.93%* (18.58%)],
        )
      ]
      #v(6pt)
      #text(size: 10pt, fill: muted)[
        На повній вибірці (3527 к.): крок $+1$ покращено з *5.47% → 3.29%*, крок $+5$ — з *7.27% → 5.20%*.
      ]
    ],
    [
      #text(size: 12pt, weight: "bold", fill: lnu-navy)[Вплив `track.confidence_hardness` ($h >= 0$)]
      #v(5pt)
      #text(size: 10.5pt)[
        #table(
          columns: (1.35fr, 0.95fr, 0.95fr, 0.95fr, 0.85fr),
          align: center,
          [Значення $h$], [$E_("rel")$], [Прогн. +1], [Пром. +1], [Прогн. +5],
          [`0.0` (вимкн.)], [9.46%], [4.60%], [13.25%], [6.36%],
          [`0.5` (м'який)], [*5.59%*], [2.61%], [8.43%], [4.48%],
          [`1.0` (базовий)], [5.68%], [2.31%], [6.14%], [4.29%],
          [`1.5` (жорсткий)], [5.84%], [*1.58%*], [*4.25%*], [3.51%],
          [`2.0` (суворий)], [6.29%], [1.67%], [4.43%], [*3.38%*],
        )
      ]
      #v(6pt)
      #text(size: 10pt, fill: muted)[
        $h in [0.5, 1.0]$ — найкращий баланс повноти й точності; $h = 1.5$ знижує 1-крокову похибку прогнозу до *1.58%*.
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 10: ШВИДКОДІЯ КОНВЕЄРА
// ============================================================================
#slide(
  "Швидкодія та інженерна ефективність",
  subtitle: "Запас продуктивності понад 11× відносно стандартного відеопотоку 30 FPS",
)[
  #grid(
    columns: (1.35fr, 1fr),
    column-gutter: 16pt,
    [
      #set table(
        stroke: 0.5pt + card-border,
        inset: (x: 8pt, y: 6.5pt),
        fill: (x, y) => if y == 0 { lnu-navy } else if y == 5 { rgb("#EAF6EE") } else if calc.odd(y) { card-bg } else { white },
      )
      #show table.cell.where(y: 0): set text(fill: white, weight: "bold", size: 10.5pt)

      #text(size: 11pt)[
        #table(
          columns: (2.2fr, 1fr, 0.95fr, 1fr),
          align: (left, center, center, center),
          [Конфігурація (720 кадрів)], [Час], [мс/кадр], [FPS],
          [Базова версія (до рефакторингу)], [2321 мс], [3.22], [310.2],
          [Оптимізований C99], [2014 мс], [2.80], [357.5],
          [SIMD (ARM NEON / AVX2)], [2010 мс], [2.79], [358.2],
          [2D-фільтр Калмана], [2061 мс], [2.86], [349.3],
          [*Сітковий DBSCAN + кінематика*], [*2040 мс*], [*2.83*], [*352.9*],
        )
      ]
    ],
    [
      #kpi("352.9 FPS", "720 кадрів · 2.83 мс/кадр", sub: "На 3527 кадрах: 330.6 FPS (10 668 мс)", accent: accent-green)
      #v(10pt)
      #card(title: "Аналіз вузьких місць", accent: lnu-blue)[
        - Конвеєр є переважно *memory/I/O-bound* (декодування й запис JPEG), тому SIMD дає $< 0.5\%$ приросту.
        - Сітковий DBSCAN $O(N)$ і стекові буфери компенсували витрати на каскадну асоціацію та оцінку достовірності — *загальний час зменшився*.
      ]
    ],
  )
]

// ============================================================================
// СЛАЙД 11: ВИСНОВКИ
// ============================================================================
#slide(
  "Висновки",
  subtitle: "Основні результати кваліфікаційної роботи",
)[
  #grid(
    columns: (1.28fr, 0.92fr),
    column-gutter: 18pt,
    [
      #card(title: "Досягнуті результати", accent: lnu-navy)[
        1. Розроблено оптимізований конвеєр виявлення та супроводження БПЛА на *ISO C99* без сторонніх CV-бібліотек (*352.9 FPS* на 720 кадрах, *330.6 FPS* на 3527 кадрах).
        2. Прискорено DBSCAN до точного $O(N)$ за допомогою рівномірної просторової сітки в кеші L1.
        3. Реалізовано 2D-фільтр Калмана, каскадну асоціацію, медіанну компенсацію фону та *модель кінематичної достовірності* з параметром `confidence_hardness`.
        4. Кількість різких стрибків цілі скорочено зі *107 до 2 (-98.1%)*, похибку локалізації знижено з *10.66% → 5.68%*, а похибку 1-крокового прогнозу — з *4.43% → 2.31%* (до *1.58%* при $h = 1.5$).
      ]
    ],
    [
      #block(
        width: 100%,
        height: 9.2cm,
        fill: card-bg,
        stroke: (top: 3pt + lnu-navy, rest: 0.6pt + card-border),
        radius: 4pt,
        inset: 16pt,
        align(center + horizon)[
          #v(24pt)
          #text(size: 20pt, weight: "bold", fill: lnu-navy)[Дякую за увагу!]
          #v(18pt)
          #line(length: 65%, stroke: 0.6pt + card-border)
          #v(10pt)
          #text(size: 10pt, fill: muted)[Вихідний код та демо-відео (GIF):] \
          #v(2pt)
          #text(size: 10pt, weight: "bold", fill: lnu-navy)[github.com/vidkryvashka/drone_detection]
        ],
      )
    ],
  )
]

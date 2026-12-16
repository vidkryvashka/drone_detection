// ==========================================
// НАЛАШТУВАННЯ ДОКУМЕНТА ТА СТИЛІВ ЗА МЕТОДИЧКОЮ
// ==========================================

#let project(title: "", body) = {
	// 6.1 Загальні вимоги до сторінки:
	// формат А4, ліве - 25 мм, верхнє - 20 мм, нижнє - 20 мм, праве - 10 мм
	// 6.2 Нумерація сторінок: у правому верхньому куті, на титульному аркуші номер не ставлять
	set page(
		numbering: none,
	  paper: "a4",
	  margin: (
	    top: 20mm,
	    bottom: 20mm,
	    left: 25mm,
	    right: 10mm,
	  ),
		header: none
	)

	// Основний шрифт та розмір (Times New Roman, 14pt)
	set text(
	  font: ("Times New Roman", "Liberation Serif"),
	  size: 14pt,
	  lang: "uk",
	  weight: "regular"
	)

	// Налаштування параграфів:
	// 1.5 інтервали (leading: 0.7em для 14pt шрифту), абзацний відступ 1.25 см, вирівнювання за шириною
	set par(
	  justify: false,
	  first-line-indent: (amount: 1.25cm, all: true),
	  leading: 0.7em,
	)

	// Налаштування переліків (6.6)
	set list(indent: 1.25cm, marker: [–])
	set enum(indent: 1.25cm, numbering: "1)")

	// Нумерація заголовків (без крапки в кінці: 1, 1.1, 1.1.1)
	set heading(
   	numbering: "1.1"
	)

	// Оформлення заголовків (6.1, 6.3):
	// Заголовки розділів і структурних елементів: з нового аркуша, посередині, великими літерами, без крапки в кінці
	// Заголовки підрозділів і пунктів: з абзацного відступу (1.25 см), маленькими літерами з першої великої
	show heading: it => {
	  if it.level == 1 {
	    counter(figure.where(kind: image)).update(0)
	    counter(figure.where(kind: table)).update(0)
	    counter(math.equation).update(0)
	    pagebreak(weak: true)
	    v(1em)
	    align(center)[
	      #text(size: 14pt, weight: "bold")[
	        #if it.numbering != none {
	          context counter(heading).display("1")
	          [ ]
	        }
	        #upper(it.body)
	      ]
	    ]
	    v(1.5em)
	  } else if it.level == 2 {
	    v(1.2em)
	    text(size: 14pt, weight: "bold")[
	      #if it.numbering != none {
	        context counter(heading).display()
	        [ ]
	      }
	      #it.body
	    ]
	    v(1em)
	  } else {
	    v(1em)
	    text(size: 14pt, weight: "bold")[
	      #if it.numbering != none {
	        context counter(heading).display()
	        [ ]
	      }
	      #it.body
	    ]
	    v(0.8em)
	  }
	}

	// Оформлення змісту (великими літерами та жирним для розділів 1-го рівня)
	show outline.entry.where(level: 1): it => {
	  v(0.5em)
	  strong(upper(it))
	}

	// Нумерація ілюстрацій та таблиць у межах розділу (6.4, 6.5)
	let sec-num(..nums) = {
	  let chap = counter(heading).get().first()
	  if chap == 0 {
	    str(nums.pos().first())
	  } else {
	    str(chap) + "." + str(nums.pos().first())
	  }
	}

	show figure.where(kind: image): set figure(supplement: [Рисунок], numbering: sec-num)
	show figure.where(kind: table): set figure(supplement: [Таблиця], numbering: sec-num)

	// Назва таблиці над таблицею та вирівняна за правим краєм (6.5)
	show figure.where(kind: table): it => {
	  set figure.caption(position: top)
	  it
	}

	// Форматування підписів: назва таблиці справа зверху, назва рисунка по центру знизу
	show figure.caption: it => {
	  set text(size: 14pt)
	  if it.kind == table {
	    align(right)[#it.supplement #context it.counter.display(it.numbering) – #it.body]
	  } else {
	    align(center)[#it.supplement #context it.counter.display(it.numbering) – #it.body]
	  }
	}

	// Налаштування посилань на рисунки, таблиці та формули у тексті за нормами української мови (6.10)
	show ref: it => {
	  let el = it.element
	  if el != none and el.func() == figure {
	    link(it.target)[#context {
	      let num = counter(figure.where(kind: el.kind)).at(it.target).first()
	      let chap = counter(heading).at(it.target).first()
	      if el.kind == image [рисунку #chap.#num] else if el.kind == table [таблиці #chap.#num] else [#it]
	    }]
	  } else if el != none and el.func() == math.equation {
	    link(it.target)[#context {
	      let num = counter(math.equation).at(it.target).first()
	      let chap = counter(heading).at(it.target).first()
	      if chap == 0 [(#num)] else [(#chap.#num)]
	    }]
	  } else {
	    it
	  }
	}

	// Нумерація формул лише на тих формулах, на які посилаються в тексті (6.9, 6.10)
	set math.equation(numbering: none)

	// Підсвічування посилань
	show link: set text(fill: rgb("#000080"))
	show cite: set text(fill: black)

	// Перенесення рядків у довгому коді за символами '_' та '/'
	show raw.where(block: false): it => {
	  set text(font: ("DejaVu Sans Mono", "Courier New"))
	  it.text.split("_").join("_\u{200b}").split("/").join("/\u{200b}")
	}

	// Стиль для коду
	show raw.where(block: true): it => block(
	  fill: rgb("#f5f5f5"),
	  stroke: 0.5pt + rgb("#d0d0d0"),
	  inset: 8pt,
	  radius: 2pt,
	  width: 100%,
	  text(font: ("DejaVu Sans Mono", "Courier New"), size: 10pt, it)
	)

	context {
	  let refs = query(ref).map(r => r.target)
	  let eq-labels = query(math.equation.where(block: true))
	    .filter(eq => eq.has("label") and eq.label in refs)
	    .map(eq => eq.label)
	    .dedup()

	  if eq-labels.len() > 0 {
	    show selector.or(..eq-labels): set math.equation(numbering: num => {
	      let chap = counter(heading).get().first()
	      if chap == 0 {
	        "(" + str(num) + ")"
	      } else {
	        "(" + str(chap) + "." + str(num) + ")"
	      }
	    })
	    body
	  } else {
	    body
	  }
	}
}

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: light)" srcset="assets/freepad-light.png">
    <img src="assets/freepad.png" width="150" alt="Freepad icon">
  </picture>
</p>

# Freepad

Notes, code and whiteboards in one small window for Windows. It can float above everything, go see-through and fit
itself into any corner of the screen. It starts in about 0.35 s and uses about 70 MB of memory.

<p align="center">
  <img src="docs/motion.gif" width="720" alt="Freepad in motion: the start page, code with its side panel, the command palette, a whiteboard and a change of theme">
</p>

## Window

- **Always on top** (the pin, `Ctrl+Alt+T`): stays above every window, including other programs' always-on-top
  windows. A game in *exclusive* full screen can't be covered; borderless ones can.
- **Opacity** (the half-filled circle, its wheel, or `Ctrl+Alt+=` / `Ctrl+Alt+-`): 10 to 100 %. *Solid while I'm using
  this window* makes it opaque while you type in it.
- **Fit to a corner** (the button next to it, or `Ctrl+Alt+Q` `W` `A` `S` for the four corners).
  - Sizes: Mini, Small, Medium, Quarter, Tall side, Wide strip, *Fit to contents* (grows with the text), your own
    percentages, or the size it has.
  - Drag the window near a corner and it snaps in. Resize it there and it keeps that size, still in the corner.
  - It stays fitted when the taskbar, the resolution or the monitors change. `Ctrl+Alt+M` sends it to the next monitor.
  - In a small window the panels and bars fold away, so there is room for what you write.
  - `Ctrl+Alt+Z` brings back the old size and place; dragging it out of the corner brings back the size.
- **Let clicks through** (Window menu, `Ctrl+Alt+Shift+X` from anywhere): the mouse reaches what is behind the window.
- **Icon next to the clock**, start with Windows, and keys that work in every program (show or hide, new note, new board).
- **Split view** and **several windows**; tabs move between them.
- Tabs sit in the title bar. The menus are behind the button at the top left, or press `Alt`.
- **Themes:** Dark, Graphite, Midnight and Light, with seven accent colours (`Ctrl+,`).
- **Find anything** (`Ctrl+Shift+P` or `F1`): every command, and every file, symbol, line and language.
- **Search in the settings** (`Ctrl+,`, then type): what fits appears with its own switches, under the name people use for it
  (“dark mode”, “transparency”, “autosave”, a programming language, or a shortcut such as `ctrl+shift+f`).
- **Your own keys** for every command (Settings › Keyboard). English, Spanish, French and German; other languages can be
  added as `%LOCALAPPDATA%\Freepad\lang\<id>.tsv`.

![Searching the settings](docs/settings-search.png)

## Motion

The film at the top is slowed down to about half speed.

Durations and curves are those of Windows 11 (83, 167, 250 and 333 ms; quickly in, settling; out of the way when leaving).
Panels come from the edge they belong to, the tab's background and the marks in lists slide to what is chosen, pages take
turns without being seen through each other, the board's zoom keeps the point under the mouse, the window glides into its
corner, the text cursor glides (Settings › Appearance). Nothing waits for an animation: the new state is there at once, and
a key, a click or the wheel ends it. *Settings › Appearance › Animations* makes them quicker or slower or turns them off;
*Accessibility › Less motion* and Windows' own setting turn them off as well. Idle, nothing runs.

## Notes

Freepad starts on the start page. What wasn't saved waits there, and one click brings back all the tabs from last time
(*Settings › Notes* can do that by itself). Find and replace (with regular expressions), go to line, time and date, zoom,
word wrap, print. Each file's encoding and line endings are kept, and can be changed.

- **Markdown:** a formatting bar and a preview beside the text, checklists that can be ticked, tables with Tab, links.
- **Spelling** with Windows' dictionaries, autocorrect, word count, bookmarks, column selection, **macros**.
- **All notes** (`Ctrl+Alt+F`): one search through the notes folder, with `#tags`, `[[links]]` and what links here.
- **Reminders**, also repeating ones. **Earlier versions** of every saved file.
- **Passwords:** AES-256, and nobody can open it without. Protected notes lock themselves.
- **Compare** two files, tabs, the clipboard or an earlier version. **Auto-save**.

## Math

![Math in a note](docs/math.png)

Type `12.5 % of 80 =` and the answer stands behind it; `Tab` writes it down. Equations, derivatives and integrals show
theirs in a small label. A click opens the whole of it: exact and rounded, with a graph and the steps. It works in notes
and in a whiteboard's text boxes and sticky notes, on your PC alone, with an engine of Freepad's own.

- **Numbers** are exact: fractions, roots and π stay what they are. Percentages (`80 + 15%`, `20% off 80`), about 100 units
  (`100 km/h in m/s`, `3 kg * 9.81 m/s^2 =`), names (`a = 12`, `f(x) = x^2`), columns (`total =`), money.
- **Equations** (powers, roots, absolute values, e and ln, sines), systems on lines below each other, inequalities.
- **Calculus:** derivatives, integrals (also from … to …), limits, sums, Taylor polynomials. Factor, expand, simplify.
- **Graphs** with zeros, highest and lowest points and where they meet; drag, zoom, put them on a board.
- Written as people write it, `x² − 5x + 6 = 0`, or as LaTeX. Copy as text, LaTeX, with the steps, or as a picture.
- **Calculator anywhere:** `Ctrl+Shift+P`, then `=`. `Ctrl+Shift+M` works out what is selected, or the current line.
- *Settings › Notes › Math*: only after “=”, everywhere or never; radians or degrees; how many decimals.

It says so when it doesn't find an answer. Matrices and differential equations aren't part of it, and it doesn't find every
integral that has a formula; those from … to … then come as numbers.

### Written by hand, and anywhere on the screen

![Math written by hand on a whiteboard](docs/math-hand.png)

- **By hand:** write `47 + 18 =` on a whiteboard, and when the pen rests the answer appears above it. Or select what you
  wrote: the right-click menu solves it or turns it into text. A scribble isn't taken for math.
- **On the screen** (`Ctrl+Alt+Shift+M` in any program, or *Edit › Read math on the screen*): drag a box around it. Lines with
  words in them (“Solve 2x + 5 = 17”) are read with Windows' own text recogniser. The picture stays in memory until the card
  is closed; it isn't saved or sent.
- **Pictures on a whiteboard:** right-click, *Solve math*.
- What was read stands in the card and can be corrected there. Handwriting is read worse than print: the neater, the better.
- **Better reading of formulas** (*Settings › Notes › Math*) fetches a larger reader, 120 MB, for complicated formulas.
  Windows' own runtime runs it on your PC.

![A formula read off the screen](docs/math-screen.png)

What all of it takes, measured on a Core i9-12900K:

| | Processor time | Memory |
|---|---|---|
| Nothing is done | none | nothing |
| Answers in a short note | 0.2 ms for each key | 1 MB |
| Answers in a note of 4000 lines | 0.7 ms for each key, 0.4 s when it is opened | 3 MB |
| Handwriting | 35 ms when the pen rests | 17 MB, freed half a minute later |
| A box on the screen | 60 ms | 35 MB, freed with the card and half a minute later |
| The larger reader, if it was fetched | 1.5 s on four cores (0.3 s by the clock) | 145 MB, freed half a minute later |

## Code

![Code](docs/code.png)

A note becomes code as soon as it has a language: from its file name, or picked with `Ctrl+Shift+L`. A small IDE then
appears around it, and goes away again with notes and boards.

- **652 languages** with colours, folding, comments and word suggestions. For anything else there is *General code*, and
  Kate syntax files can be put into `%LOCALAPPDATA%\Freepad\syntax`.
- **Run** (`F5`): 239 languages have a run command, used if their compiler or interpreter is on the PC. If it isn't, the
  app says what's missing and how to install it. Every command can be changed in Settings › Languages.
- **Language servers:** 127 languages get errors while typing, real suggestions, documentation on hover, go to
  definition (`F12`, `Ctrl`+click), references, rename (`F2`) and format (`Shift+Alt+F`) if their server is installed.
- **Terminal** (`Ctrl+`` ` ``): a real Windows console, as many as you like, side by side. Errors in its output can be clicked.
  Quick fixes (`Ctrl+.`), format on save, hints between words, the project's symbols (`Ctrl+Alt+O`).
- **Debugger** (`F6`): breakpoints with conditions, stepping, variables, watches, call stack, console. Python (debugpy),
  C, C++, Rust, Zig and others (lldb-dap, or gdb 14 and newer), Go (delve), .NET (netcoredbg), JavaScript
  (js-debug-adapter), Dart; `.vscode/launch.json` is understood.
- **Tests** (`Ctrl+Shift+Y`): pytest, unittest, cargo, go, ctest, dotnet, jest, vitest, node.
- **Tasks** (`Shift+F7`, build with `Ctrl+F7`): from package.json, Makefile, CMake, Cargo, Go, .NET, Maven, Gradle, just,
  `.vscode/tasks.json`, or your own.
- **Files, search, outline:** open a folder (`Ctrl+Shift+D`); search and replace in all files (`Ctrl+Shift+F`).
- **Git:** changes, staging, diffs, commits; push, pull, branches, stashes, history, who changed a line, and merge
  conflicts solved with a click.
- **Editing:** several cursors (`Ctrl+D`, `Alt`+click, `Ctrl+Alt+↑/↓`), snippets, bracket closing, move / duplicate /
  join / sort lines, minimap, indent guides, breadcrumbs. Indentation is taken from the file.

## Whiteboard

![Whiteboard with layers](docs/board.png)

The board has no edges: wheel to zoom, Space-drag to move around.

- **Draw anywhere:** pen (with tablet pressure and smoothing) and seven more brushes, highlighter, eraser (pixels or whole
  objects), fill bucket, twelve shapes, gradients, dashes. Shapes drawn by hand become neat ones.
- **Lines that stay attached:** straight, curved or with right angles, with six kinds of ends; they follow what they
  connect.
- **Arrange:** snapping with guides, align, space evenly, group, flip, lasso.
- **Frames** name an area, and are the pages of a **presentation** (`Shift+F5`, with a laser pointer). Twelve templates.
- **Type anywhere:** double-click an empty spot, or the text tool; drag for a box that wraps. Fonts, sizes, colours,
  bold / italic / underline / strikethrough, alignment, bullets, box backgrounds. Sticky notes.
- **Pictures:** paste, drop or insert them; crop, and 17 filters with a preview.
- **Touch:** one finger draws, two zoom. With a pen at hand, fingers only move the board.
- **Everything stays editable:** move, resize, rotate, recolour, copy, re-order. Erased parts move with their object.
- Dots, squares, ruled lines or no grid, on any background. Export as PNG (also transparent), JPEG, SVG
  or PDF, also with a page per frame. Find words on the board with `Ctrl+F`.

### Layers, as in Photoshop

`F7` shows the panel.

- Visibility (Alt-click an eye for only that layer, drag over several), lock, opacity, rename, thumbnails.
- All **27 blend modes** from Normal to Luminosity, and Pass Through for groups.
- **Groups** in groups, drag to re-order, **clipping masks** (Alt-click), duplicate, layer via copy (`Ctrl+J`).
- **Masks** to paint on, **adjustment layers** with sliders, **layer effects** (shadow, glow, outline, colour), locked
  transparency.
- Merge down (`Ctrl+E`), merge visible, flatten. Merging keeps objects editable whenever that looks the same, and makes
  a picture only when blending or opacity requires it.
- *New text boxes get their own layer* is in the panel's menu. *Select from any layer* decides whether clicking picks
  objects from any layer or only from the active one.

## Accessibility

![Accessibility settings](docs/accessibility.png)

Settings › Accessibility: the size of everything, high contrast (with Windows or by itself), colours for colour-blind
people, the text cursor's thickness and blinking, easier fonts, room between lines, letters and words, only the current
paragraph standing out, reading aloud (`Ctrl+Alt+Shift+R`), less motion, larger targets, how long messages stay.

Everything can be reached with the keyboard: `Tab` through buttons and through the objects on a board, `Alt+F6` from area
to area. Screen readers get the board's objects, the layers, the terminal's text and what happens.

## Assistant

Off until you turn it on (Settings › Assistant), with a key of your own or a model on your PC. A panel that answers
questions about what you send it, and suggestions while typing code if you want them. Protected notes are never sent.

## Updates

*Check for updates* looks at an address you give it, or the one it was built with (`build.ps1 -UpdateUrl`): GitHub's
"latest release", or `{"version", "url", "sha256", "notes"}`. Downloads are checked against their fingerprint, and nothing
is installed without asking.

`Ctrl+F1` lists all keyboard shortcuts.

## Licence

Freepad is free software under the [GNU General Public License v3.0](LICENSE). Its language definitions and colour themes
([src/syntax](src/syntax)) are under the [MIT licence](src/syntax/LICENSE).

It comes with Qt (LGPL v3) and KDE's syntax highlighting (MIT), as DLLs that can be replaced. [THIRD-PARTY.txt](THIRD-PARTY.txt)
names everything it contains, [licenses](licenses) has the texts; both are installed with the program, and *Settings › About*
opens them.

## Building

```powershell
powershell -ExecutionPolicy Bypass -File setup.ps1                # once: Qt, compiler, CMake, syntax engine
powershell -ExecutionPolicy Bypass -File build.ps1 -Test          # dist\Freepad\Freepad.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Installer     # releases\Freepad-Setup-<version>.exe
powershell -ExecutionPolicy Bypass -File build.ps1 -Installer -Sign <thumbprint>   # signed, with your own certificate
```

C++20 and Qt 6, with KDE's syntax highlighting engine.

| | |
|---|---|
| `src/theme`, `src/widgets` | the design system: colours, type, spacing, icons, shared controls |
| `src/mainwindow` | title bar, tabs, menus, panels, session |
| `src/appcore` | what all windows share: settings, session, tray, global keys |
| `src/ide` | editor, languages, language servers, terminal, Git, tasks, tests, debugger |
| `src/board` | whiteboard: `model` and `items`, `blend`, `adjust`, `canvas`, `layerspanel`, templates, presenting |
| `src/math` | the math engine (numbers, algebra, calculus, equations, units), finding math in text, graphs, the answer card, reading handwriting and pictures |
| `tools/reader` | what the handwriting reader was taught with, and how |
| `src/access`, `src/speech` | accessibility: options, screen readers, reading aloud |
| `src/lang`, `src/i18n` | translations, one English phrase and its translation per line |
| `src/docking` | fits the window into corners |
| `src/syntax` | language definitions KDE doesn't have, written by `tools/make_syntax.py` |
| `src/motion`, `src/motionfx` | how things move: timing, transitions, buttons, marks |
| `tests` | drive the real window; `FREEPAD_SHOTS=<folder>` also saves pictures of every screen |

Whiteboards are `.freepad` files. Settings are in `HKEY_CURRENT_USER\Software\Freepad`; tabs that were never saved to a
file are in `%LOCALAPPDATA%\Freepad`. Settings, tabs and `.egboard` whiteboards of earlier versions are taken over.

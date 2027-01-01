# Lessons

**Help > Learn** opens the lessons beside your work. A lesson is a list of short steps you do in the app itself: what to do, why it matters, and what to look for. The app looks at the design, ticks a step once it is done, whichever way you did it, and moves on. **Show me** outlines the place in the window; **Do it for me** runs the step's commands.

A lesson works in a library of its own (`lesson_…`) and touches nothing else. It can be left and gone on with another day, or started over.

Those that come with the app: fourteen lessons spanning an inverter drawn, simulated and timed; its layout, checked, and broken on purpose; a digital counter from Verilog to a clean chip; an amplifier brought to a target, matched and laid out; 3D/EM parasitics; device physics; signal integrity; and graduate TreeSPICE solver walkthroughs. All fourteen also run in the browser in [OpenVLSI Studio](web.md#lessons) using the exact same `lessons/*.json` files.

## Writing one

A lesson is one file, `<name>.json`. Put it in `lessons/` beside your workspace (for those who work there), or in `~/OpenVLSI/lessons` (yours in every workspace; `OPENVLSI_LESSONS` names another folder). One of the same name as one of the app's takes its place. The app's own, in `lessons/` of its source, are written in just this way.

```json
{
  "title": "A voltage divider",
  "about": "Two resistors, and the voltage between them.",
  "minutes": 5,
  "library": "lesson_divider",
  "process": "sg13g2",
  "needs": ["sg13g2-devices"],
  "drawings": {
    "resistors": {"instances": [
      {"name": "R1", "master": "analogLib/res/symbol", "at": [0, 200], "orient": "R0", "params": {"r": "1k"}},
      {"name": "R2", "master": "analogLib/res/symbol", "at": [0, 0], "orient": "R0", "params": {"r": "1k"}}]}
  },
  "steps": [
    {
      "title": "Two resistors",
      "do": "Make a schematic `divider` in **{library}**. With **I**, place two `res`, one above the other, so that they touch.",
      "why": "The same current passes through both, so each takes its share of the voltage.",
      "look": "Where the two meet is one [[net]].",
      "show": [{"kind": "tree_item", "text": "{library}"}, {"kind": "menu_item", "text": "New Schematic…"}],
      "done": [{"circuit": {"view": "divider/schematic", "devices": [
                 {"cell": "res", "joins": {"MINUS": "middle"}, "swap": ["PLUS", "MINUS"]},
                 {"cell": "res", "joins": {"PLUS": "middle"}, "swap": ["PLUS", "MINUS"]}]},
                "say": "the drawing needs two res that share a net."}],
      "run": [{"draw": "divider/schematic", "parts": ["resistors"]}]
    }
  ]
}
```

While you write, `lesson_file_check {"file": "/path/to/it.json"}` in the command window lists every mistake with its place (`steps[2].done[0].read is …`). A lesson with one is shown in the list with what is wrong, and does not start. Then do it once by hand, and once with **Do it for me** at every step.

### The lesson

| Field | What it is |
|---|---|
| `title`, `about` | what the list shows |
| `minutes` | how long it takes |
| `order` | its place in the list (the app's own have 1 to 4; without it, after them) |
| `library` | the library it makes and works in. A library of this name that the lesson did not make is never touched: the lesson says so and does not start |
| `process` | the process that library is attached to (`layout_tech_get` lists them) |
| `design` | for a digital one: the name of its design, and of its test, `<design>_rtl` |
| `needs` | what must be installed, by its name in `needs.json` |
| `names` | values looked up when they are used, below |
| `drawings` | pieces of schematics, by name, as `view_get` returns them: `instances`, `wires`, `labels`, `pins` |
| `setup` | what to run before the first step, as a step's `run` |
| `words` | words explained, for this lesson alone |
| `steps` | the steps |

### A step

| Field | What it is |
|---|---|
| `title` | a few words |
| `do` | what to do, by the names on the screen |
| `why` | why it matters: the idea, in two or three sentences |
| `look` | what to look for when it is done |
| `view` | the cell and view it is done in, `inv/schematic`: brought to the front by **Show me** and **Do it for me** |
| `show` | the places, in the order they are used, each as `ui_locate` finds it: `kind` and `text` (or `x` and `y`). The outline sits on the furthest one that is on the screen, so it goes from a menu to its item to the field of the form that opens |
| `done` | the checks: all of them must hold |
| `run` | the step's own commands |

In a text, `**bold**` is for what stands on the screen, `` `code` `` for what is typed, and `[[net]]` or `[[net|nets]]` marks a word that is explained: under the step where it first appears, and by a click anywhere else.

### Checks

Look at what is there, not at how it came to be there. Each check has `say`: what the panel says while it does not hold ("the two gates are not joined."). There are two kinds.

**A circuit**: a schematic has these devices, joined this way, whatever each is called and however it is wired.

- `view`: the cell and view
- `devices`: each with its `cell`; `joins`, which of its pins is on which net, under names of your own; `swap`, two pins that are alike, as a transistor's source and drain; `params`, the least and the most a value may be: `{"w": ["1.6u", "4u"]}`
- `pins`: those of the nets that must be the cell's pin of that name
- `named`: those that must carry that name

Two nets of different names must be two nets in the drawing. More devices than these may be there.

**A read**: a command that only reads, and what its answer must be.

- `read`, `arguments`: the command
- `at`: the way to the value in its answer: a field's name; a number, a place in a list (`-1` the last); or `{"kind": "lvs"}`, which keeps the rows with that value
- one of: `is` (equal), `least` and `most` (a number), `holds` (a list has it, a text contains it), `there` (`true`: something is there, `false`: nothing)

A check may be asked every second, so it cannot be a command that changes, runs or opens something, nor one that brings a window to the front (`editor_state`). `ui_state` says which tabs are open.

### Commands

`run` is a list of:

- `{"command": …, "arguments": {…}}`. With `"try": true` the step goes on when it is refused: making what may be there already. Give what takes long `"wait": false`, and let the check see that it has ended
- `{"draw": "inv/schematic", "parts": ["transistors", "wires"]}`: the schematic becomes these drawings together, in place of what is there. So a step half done by hand is no obstacle
- `{"clear": "inv/layout"}`: everything drawn in the view goes

### Names

`{library}` and `{design}` are the lesson's own. `names` adds others, each a read: with

```json
"names": {"last": {"read": "ade_history_list", "arguments": {"library": "{library}", "cell": "tb", "view": "maestro"}, "at": [-1]}}
```

`{last}` in an argument is the latest run, whoever started it.

### Shared files

`words.json` holds words and what they mean, `needs.json` what lessons need; both may stand in your folder too, and add to the app's. A need has a `title`, `how` to get it, the `done` checks that see it, and, if a form helps, a `button` and the `form` it opens (`command`, `arguments`). A lesson whose need is not met says so, with how to get it, before it makes anything; it begins by itself once it is.

## Commands

`lesson_list`, `lesson_start` (`again` starts over), `lesson_state`, `lesson_check`, `lesson_do`, `lesson_point`, `lesson_step`, `lesson_stop`, `lesson_show`, `lesson_words`, `lesson_file_check`: [api.md](api.md).

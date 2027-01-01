# Shuttle files

What a shuttle run asks of a chip is a file, not a part of the program. `ship_checklist` (Tools > Ship It…) holds a chip to it, and `ship_package` writes the folder it wants. A file says who asks for each thing, where that was read, and on which day.

They are found as [process kits](kits.md) are, the last of these winning:

1. built in: `shuttles/*.json` of the source;
2. yours: `~/OpenVLSI/shuttles` (or the folder in `OPENVLSI_SHUTTLES`);
3. the workspace's: `shuttles/` beside it.

Built in now: `ihp-open-mpw` (IHP's runs for open designs), `tinytapeout-ihp`, `tinytapeout-sky130`, and `own-form`, which is of no foundry: a list to start your own from.

## One of your own

```
shuttle_save {"shuttle": "our-foundry", "from": "own-form"}
```

or **Ship > Shuttle File of Your Own…** in an open Ship It. It returns the file; edit it with any editor. It is read again each time the list is, and one with a mistake is not used: `shuttle_get` and Ship It say what is wrong, and where.

- Write only what the foundry or broker says, with the page or the form under `sources` and the day you read it. Never guess a number: a thing you do not know is a requirement of the check `ask`.
- Nothing a foundry gave you in confidence belongs in a file that others get. A workspace's own `shuttles/` stays with the workspace.

## The file

| Field | What it is |
|---|---|
| `title`, `about` | as people call it, and what it is: which run, until when |
| `processes` | the kits it takes (`kit_list`); `[]` for any |
| `sources` | a name to `{title, url, read}`: where things were read, and the day. `url` may be `""` |
| `sizes`, `sizes_source` | `[{name, width_um, height_um}]`: the slots there are |
| `refused_for` | `{rules, source}`: the design rules no explanation will do for |
| `facts` | what it wants to know of a project beyond the usual: `[{name, title, type, about}]` |
| `requirements` | what is asked, a line each |
| `package` | the files to write |
| `hand_in` | what the person then does, a step each |

### Requirements

Each has an `id`, a `check`, a `title` (the line, as a person reads it) and a `source`. `required` is true unless said otherwise; one that is not is shown as advice. `note` is shown with the line.

| `check` | What it holds the chip to | Its own fields |
|---|---|---|
| `top_name` | one top cell, of the name asked | `pattern`, a regular expression; may have `example`, and `cell_names`, a pattern for every cell inside |
| `size` | the die against `sizes`, or an area | `fits`: `within` one, `exactly` one (from the origin), or `any`; may have `max_area_mm2`, and `boundary`, the layer whose shape is the whole outline |
| `drc` | the design rules by the kit's deck | `density` and `recommended`: whether those rules are applied; may have `explain`: a finding may stand if the project says why |
| `deck_has` | that the deck here has every rule of `refused_for` | |
| `lvs`, `erc` | layout against schematic; the electrical rules | |
| `antenna` | the antenna rules: of a run of the flow by its router, of a drawn layout by the deck | `rules`: a pattern for their names in the deck |
| `seal_ring`, `fill` | that they are there, as the kit draws them | |
| `pads` | every pad the schematic places is on a net, and LVS matched | |
| `layers` | only layers the process has | may have `forbidden`, `allowed`: names of the kit's (`TopMetal2`), or numbers (`134/0`) |
| `timing` | setup and hold at every corner of the kit, of a run, or of the blocks in a chip that the flow built | |
| `ports` | pins of these names | `names` |
| `pins` | the project says of every pin what it is for | |
| `fact` | the project says this | `fact` |
| `open` | the run still takes designs | `closes`, its last day |
| `ask` | what only the shuttle can say | `where` to ask |

A line's state is **met**, **not met**, **not checked** or **does not apply**, and comes from the reports on disk:

- A report says which drawing it was of, by SHA-256. One of any other drawing is *not checked*, whatever it found. Undo the change, and it counts again. LVS is not given the fill, so filling a chip does not put its LVS out of date.
- A run of the flow has its own reports; one older than its layout is *not checked*.
- `ask` is met by an answer you write, and the line says that it is by your word.

### The project's facts

They are kept beside the workspace, in `<workspace>.project.json` (`project_get`, `project_set`, and **The Project** in Ship It). The usual ones are in `shuttles/facts.json`: title, description, authors, licence, repository, how it works, how to test it, what is needed beside it, clock, and what each pin is for. A shuttle adds its own under `facts`; `type` is `text`, `lines`, `number`, `texts` (a list), `choice` (with `choices`) or `map` (a name to a text), and `otherwise` is what stands in the package when nothing is said.

One workspace is one project: two chips in it share these facts.

### The package

Each row has `write`, `to` (a path in the folder) and, for some, `content`. `optional` ones are left out, and that is said, when they cannot be made; any other that cannot be made stops the package.

| `write` | What |
|---|---|
| `gds` | the layout, byte for byte the one the checks were of |
| `cdl` | the netlist LVS compared |
| `verilog` | a run's routed netlist, or a chip's schematic as Verilog |
| `lef` | the outline and the pins, by their labels |
| `sources` | the Verilog its blocks were built from; `to` is a folder |
| `reports` | the reports the checklist was read from; `to` is a folder |
| `json`, `yaml` | `content`, an object |
| `text` | `content`, a list of lines |

In `to` and `content`, `{name}` is a fact, `{pin:clk}` what a pin is for, or one of: `{top}`, `{match}` (the first group of `top_name`'s pattern), `{width_um}`, `{height_um}`, `{width_mm}`, `{height_mm}`, `{area_mm2}`, `{process}`, `{date}`, `{shuttle}`, `{slot}`, `{pins_table}`, `{explained_table}`, `{source_files}`. In JSON and YAML a number standing alone stays a number.

Every package also has a `README.md` (what was asked and found, how to hand it in), `checklist.json`, and `SHA256SUMS`, which `shasum -a 256 -c SHA256SUMS` reads. It is refused while something required is not met. A draft (`"draft": true`) is made all the same: its folder's name, a `DRAFT.txt`, its texts, its netlists and the library name inside its GDS say that it is one. Paths of this computer are taken out of the texts. Nothing is sent anywhere.

## Tiny Tapeout local check pipeline

On the desktop app, **Ship It** runs Tiny Tapeout's own `tt-support-tools` check (`tt_precheck`) locally as a pipeline view, displaying each step's state, elapsed time, and output while naming missing prerequisites and install commands. Nothing is uploaded. Compatible with Tiny Tapeout (`tt-support-tools`, Apache-2.0); not affiliated with or endorsed by Tiny Tapeout.

## Checking it

`tools/ship_test.py` (the ctest `ship`) takes a made-up process and a made-up shuttle through all of this. `tools/m7_gate.py --first-chip` takes a real chip through IHP's list, and reads its package's GDS back in KLayout.

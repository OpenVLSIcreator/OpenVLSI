# Process kits

Everything OpenVLSI knows of a manufacturing process's layers, design rules, checks and digital flow is in a **kit**: a folder with a `kit.json`, and the files that names. SG13G2, SkyWater 130
and ASAP7 come with the app as kits, and yours is no different from them: silicon, gallium nitride, nanotubes, light guides, or a process of your own.

## Making one

- **File > New Process Kit…** (`kit_create`): a name, and either nothing more (a small start of two metals and a via) or `extends`, a kit to start from. A kit that extends another holds only what
  differs, so a process with one thinner metal is one line.
- **Change it** in the kit editor, which opens on a new kit and by **File > Edit Process Kit…** (`kit_view`). Its parts are on the left; the one chosen is a table to type in, or a form that says what each
  field is. The table's last row adds one. What is wrong is listed below and marked where it is: click it to go there. Every change can be undone (Cmd+Z). In a kit that extends another, what comes from
  that one is dim; type over it to change it, and **Clear Value** brings it back. A kit built in is shown, and **Make Your Own…** starts one from it.
- **Or in any text editor, or by a script** (`kit_set`): a path of names and a value, as `["layout", "metals", "Metal1", "min_width_um"]` to `0.25`. A row that is not there is added; `null` takes a value or
  a row out. The app reads a kit again as soon as it changes, and the editor shows it. `kit_fields` returns every field there is, with what it means (`kits/fields.json`: the readers, the check and the
  editor all go by that one list).
- **Check it: File > Check Process Kit…** (`kit_check`): every problem at once, each with its place (`layout.metals[2].min_width_um is missing`), and what the kit does *without*, with what that means.
  A kit with a problem is not used until it is mended, but for a file it names that is missing: then only what needs that file does not work (`used` says which).
- **Use it:** in the Library Manager, right click a library, Attach Process… (`layout_tech_set`). **File > Install Kit Devices…** (`kit_install`) brings its devices in as cells to place in a schematic,
  each with a symbol; do it again after you change them.

A kit is looked for beside the workspace (`kits/<name>/`), then in your own folder (`~/OpenVLSI/kits`, or `OPENVLSI_KITS`), then among those built in; the first with a name wins. To give a kit to
someone, give them the folder. A kit can hold scripts (its decks, its power grid) that KLayout and OpenROAD run on your computer: use kits only from people you trust.

## kit.json

This page explains the parts and how they work together. Every single field, with what it is, is in the kit editor, in `kit_fields`, and in `kits/fields.json`.

Lengths are in microns, areas in square microns. Only `layout` is needed to draw, route and check by hand; everything else adds something: `devices` has transistors and their kind drawn for you, from a
size or a whole schematic.

| Field | What it is |
|---|---|
| `name`, `title`, `about` | `name` is the folder's name |
| `extends` | a kit to start from: objects are merged key by key, and the tables below row by row, a row found by its name (`metals` and `vias` by their `layer`). `{"name": "x", "remove": true}` takes a row out |

### `layout`

| Field | What it is |
|---|---|
| `process` | the name libraries are attached to (default: the kit's) |
| `unit_um`, `grid_um` | the database unit (default 0.001) and the manufacturing grid; every length must be on the grid |
| `pin_datatype`, `label_datatype` | where a metal's pins and labels go (default 2 and 25) |
| `cell_boundary` | the layer whose shape is a cell's outline, which abuts its neighbours' (default: the box of all the cell draws) |
| `any_angle` | `true` where shapes are curved or slanted: the generated check does not ask for corners on the grid |
| `layers` | `name`, `gds` (`"8/0"`), `color`, `about`; in the order of the palette |
| `permittivity` | of the insulator between the wires, relative to vacuum (3.9 of silicon dioxide): what a wire holds is solved from it and the wires' places, next |
| `metals` | from the bottom up: `layer`, `min_width_um`, `min_space_um`, `min_area_um2`; `wide_over_um` and `wide_space_um` together: a shape wider than the first keeps the second |
| `vias` | from the bottom up, each from a metal to the next: `layer`, `from`, `to`, `cut_um`, `space_um`, `array_space_um` (in arrays over 3 by 3), and how far each metal goes beyond the cut: `from_enclosure_um` all round, `from_endcap_um` at two ends; `to_...` for the upper; `ohm`, of one cut |
| `rules` | rules of the process's own, below |

**What wires hold and lose** (`verify_extract`). A metal may say `height_um` (its underside, above the substrate) and `thickness_um`, together (the 3D views raise a layout by them too), and `ohm_sq`, a square's resistance. From those and the
`permittivity` its capacitance is solved for: to ground, to a wire beside it, to one over it. Or give what was measured: `area_ff_um2` and `edge_ff_um`, to ground. What the kit leaves out is taken from its
`digital.tech_lef`, if it has one.

A rule is `{"name": "G.x", "check": "extension", "layer": "Gate", "other": "Tube", "um": 0.4, "about": "a gate goes beyond its tubes"}`:

| `check` | Says |
|---|---|
| `width`, `space`, `size` | the `layer` is at least `um` wide, at least `um` apart, exactly `um` each way |
| `area` | a piece of it is at least `um2` |
| `enclosure` | the `layer` lies within `other`, at least `um` from its edge |
| `extension` | the `layer` goes at least `um` beyond `other` |
| `separation` | the two are at least `um` apart, and never overlap |
| `overlap` | where they overlap, by at least `um` |
| `inside`, `forbidden` | the `layer` is all within `other`; or never on it |

### `devices`

`cells` lists the devices that are drawn for you: Create > Device… in the layout editor (`layout_device`, `layout_devices`), and every instance of that name when a layout is generated from a schematic.
Each has a `name` (the cell a schematic places), and how to `make` it:

| `make` | What it draws, and its fields |
|---|---|
| `transistor` | a planar one, of any number of fingers, and with it matched pairs and current mirrors. `polarity` (`n` or `p`), `min_w_um`, `min_l_um`, `max_w_um`, `max_l_um`, and `covers`: the layers over its active, as an implant and a well, each `{"layer", "um"}` beyond it, or `x_um` and `y_um` |
| `resistor` | a straight strip of `strip` (default: the gate's layer) with contacts at both ends, `contact_gap_um` past the body; `body`: the layers that mark the body; `covers`: those over all of it |
| `capacitor` | `plate` between two metals, `bottom` (wider by `bottom_over_plate_um`) and `top`, joined to the upper by `cut`s of `cut_um` |
| `script` | anything else, by a Python file of the kit's: next section |

**The form of a device.** `pdk_install` and `kit_install` give each device cell the property `form`: how the Properties panel and the table of devices ask for its parameters, and what a command that sets them is held to
(`device_form`). It is made of what is here: the least and most (`min_w_um`, `max_w_um`, `min_l_um`, `max_l_um`; a transistor's widths are of one finger), `grid_um` as the step, `max_area_um2`, and `about`.
A device that is placed but not drawn here says its limits in `limits`, beside `cells`: `[{"name": "sg13_hv_nmos", "min_w_um": 0.3, "min_l_um": 0.45, "max_l_um": 10}]`.
Any cell of your own may have a form too (`cell_prop_set`, key `form`; the format is at the top of `cmd/device_form.h`).

`planar` holds the distances the first two go by: the layers `active`, `gate`, `contact`, `well`; `contact_um` and `contact_space_um`; how far each lies from or beyond the next
(`active_over_contact_um`, `contact_to_gate_um`, `gate_beyond_active_um`, `gate_over_contact_um`, `gate_contact_to_active_um`, `gate_to_active_um`, `gate_space_um`, `active_space_um`); the first metal over
a contact, at a strip's ends (`metal_over_contact_um`) and sides (`metal_beside_contact_um`); `gate_contact_covers`; `contact_ohm`, one contact's resistance. `ties` says how the `substrate` and the `well` are tied, in guard rings too;
`placement`, how far apart a generated layout puts things. SG13G2 and SkyWater 130 are both drawn from nothing but these numbers: read their kits beside each other to see what differs.

Every device may also have:

| Field | What it is |
|---|---|
| `pins` | its symbol's (default: `D`, `G`, `S`, `B` of a transistor, `PLUS`, `MINUS` of a resistor or capacitor); a script's device names its own |
| `params` | what a schematic sets, with their defaults, as text: `{"tubes": "4", "l": "2u"}` |
| `lvs` | how the process's LVS deck has it, a line of its netlist: `"M[@name] [|D] [|G] [|S] [|B] nfet_01v8 w=[@w:um] l=[@l:um]"`. `[|D]` is the net on a pin, `[@w]` a parameter, `[@w:um]` one as a plain number of microns. Not needed without a deck |
| `extracted` | what an extraction adds to that line of what the LVS deck measured, by the deck's own names: `"as=[@as]p ad=[@ad]p"`. With `:um` or `:um2` where the deck was given plain microns, as SkyWater's is. `[@sa]`, `[@sb]` and `[@sd]` are measured whatever the deck: microns from a transistor's gates to the ends of its active, and between two gates, which strain the channel (17 % of a SkyWater p-device's current). What it adds takes the place of the same name in `netlist`. Not without a deck |
| `netlist` | how a simulation has it: `{"prefix": "X", "template": "[|D] [|G] [|S] cnfet tubes=[@tubes]"}` |

`models`, beside `cells`, is what a simulation of them reads: `[{"file": "models/all.lib", "section": "tt"}]`, files of the kit's. A section named `mc` is for Monte Carlo (`mc_mismatch` where only the parts differ, not the whole chip): a new simulation takes it for its samples. A model in **Verilog-A**, as those of new devices are published, is named the
same way (`{"file": "models/cntfet.va"}`): `kit_install` compiles it by OpenVAF, with what it includes from its own folder. Its module's name is then a model type, for a `.model` card in another of the files:
`.model cnt cntfet vth=0.3`, and the device's line is `{"prefix": "N", "template": "[|D] [|G] [|S] cnt tubes=[@tubes]"}`.

**Models someone else publishes** need not be copied into a kit. A model's `file` may start with `$MODELS/`, the folder of the foundry's files, or `$OSDI/`, that of compiled models, and a file of the kit's may
name both in its `.include` and `.lib` lines. `kit_install` asks for the two folders (`models`, `osdi`), says which file is missing from them, and remembers them. `models_from` says who publishes them; without
them a kit's devices can still be drawn and compared. SkyWater's kit is the example: `kits/sky130hd/models/sky130.lib` has the corners `tt`, `ff`, `ss`, `sf`, `fs`, and `ll` and `hh` for the capacitor's least
and most, which a corner of an ADE setup picks by the file `kit_install` returns. Get its models from github.com/google/skywater-pdk-libs-sky130_fd_pr. IHP's is another, its folder
`ihp-sg13g2` of github.com/IHP-GmbH/IHP-Open-PDK. Where a computer has the files of several processes in one folder, each under its kit's name, the variable `OPENVLSI_KIT_MODELS` names it and `models` need not be given.

**A device of your own shape.** Name a script, and it can be a nanotube transistor, a ring resonator or a coil:

`{"name": "cnfet", "make": "script", "script": "cnfet.py", "polarity": "n"}`

It is run with one argument, a JSON object: `device` (the name), `params` (as the schematic has them: `{"l": "2u"}`), `si` (those that are numbers, in metres and the like: `{"l": 2e-6}`) and `kit` (all of
this file, for its rules). It prints one:

```json
{"shapes": [{"layer": "Tube", "rect": [0, 0, 6, 1]}, {"layer": "Gate", "polygon": [[2, -0.4], [4, -0.4], [4, 1.4], [2, 1.4]]}],
 "terminals": {"S": [{"metal": "Metal1", "rect": [0, 0, 1.5, 1]}], "D": [{"metal": "Metal1", "rect": [4.5, 0, 6, 1]}]}}
```

`terminals` says where the router may reach each pin of the symbol. To refuse a size, end with a message (`sys.exit("one tube at least")`): it is what the user reads.

### `checks`

| Field | What it is |
|---|---|
| `drc` | `deck`: a KLayout DRC script of the foundry's (run with `-rd in_gds=` and `-rd report_file=`), with `defines` and `edits`. **Without one, OpenVLSI makes the check** from the metals, the vias and the `rules` above. With one, the deck alone decides: a kit that extends another keeps its deck, so a rule you change there guides the drawing and the router but not the check (`"deck": ""` has OpenVLSI make it) |
| `lvs` | `deck`: a KLayout LVS script, with `edits`; `cell_netlists`, `flatten`. **Without one, OpenVLSI compares a hand-drawn cell itself**: each generated device is known by its terminals, and the metal that joins them is compared with the schematic. That sees a wire missing, a short, a wrong size, a device too many; not what is drawn inside a device, nor its body and tie (the run says so) |

### `digital`

What Verilog to layout needs, on OpenROAD-flow-scripts: `time_unit`, `supply_v`, `liberty`, `corners` (each a `name`, its `liberty` and, for transistor-level runs, `transistors`), `wire_rc`, `tech_lef`,
`cell_gds`, `cell_verilog`, `layer_properties`, `flow_config`, `clock_gate`, `scan_clock_gate`, `blocks`, and `least_core_width_um` with `least_core_height_um`: the smallest core the
platform's power grid fits in. A design whose utilization would give a smaller one gets this, and its run says so; a die given by hand that is too small is refused. A file is looked for in the kit's own folder, then in the flow's platform of the kit's name; `~/`
is your home folder. `kit_get ihp-sg13g2` shows one filled in.

A kit that `extends` one of the flow's own platforms uses that platform's files, and takes Verilog to layout as it does. One with a platform folder of its own (a `config.mk`, as OpenROAD-flow-scripts describes)
keeps it in the kit.

## What an extraction does not know

One insulator is taken to fill everything between the wires. Where a process puts another beside one metal the solved values are off there: on SkyWater 130, against OpenROAD's own table at the least spacing,
met1 to met4 are within 4 %, li1 is 32 % low and met5 19 %. With no LVS deck, what is inside a device (its contacts, its diffusion) is its model's to have; its metal is counted as wiring.

## Cells it comes with

`cells` names the sets of cells the process has to place by hand, standard cells, pads or memories. `pdk_install_cells` (**File > Install PDK Cells…**) makes each a library: every cell with its layout, a symbol,
its netlist for LVS and one for simulation. The process's devices come first (`kit_install`).

| Field | Meaning |
|---|---|
| `name`, `library`, `about` | the set (`stdcell`), and the library it becomes |
| `cdl` | the cells' netlists. With a `*` in its name, every file that fits: `cdl/RM_IHPSG13*.cdl`; a `*` in the other files' names is then the same in each |
| `gds`, `lef`, `verilog` | lists: the layouts, the pins (needed for a black box), and models for a test that places them |
| `liberty` | a black box's timing, at the corner the flow closes at |
| `stand_in` | the kit's own Verilog for a model that `verilog` names and this computer does not have |
| `black_box` | `true` where what places a cell compares it by its pins, not by what is inside: pads, memories |
| `keeps` | what a transistor's line in those netlists says that a simulation is to have too: `["sa", "sb", "sd"]`. Its size is known from `lvs` |
| `leaves_out`, `as_is`, `global_nets` | diodes a simulation goes without; subcircuits the devices' own models define; nets every cell shares |

The first set that is not a black box is the process's standard cells: a finished run becomes a block of them (`flow_make_macro`), `lib_characterize` measures them, and `test_spice` runs a routed chip on their transistors.

**Memories.** A black box whose LEF says `CLASS BLOCK` is a memory a design can use by its name (`flow/memory`, `rtl_memories`; Source > Insert Memory… in the Verilog editor). `flow_run` then brings its layout, pins, timing and netlist, joins the supply pins its LEF names, puts the power grid over it (`digital.blocks.grid_over_memories`, a script with `MEMORIES` where their names go) and gives the core the room; `test_run` brings its model.

## A chip's rim

`chip` has what goes round and between a chip's blocks. Any part may be missing: its command then says so. Lengths are in microns; a layer is one of `layout.layers`, or its numbers (`"39/0"`).

| Part | What it says | Command |
|---|---|---|
| `pads.kinds` | what each pad is for: `cell`, `kind` (input, output, tristate, bidirectional, analog, power, ground, io_power, io_ground), `title`, `pin` (the terminal outside; of a supply pad, the supply), `in`, `out`, `enable` (its terminals inside). Pads for Every Pin and the Pad Ring form go by it |
| `pads` | `library` and how its pads' names begin (`cells`), a pad's `width_um` along the side and `depth_um`, `from_edge_um` from the die's edge to the ring, the `corner` cell, `fillers` (each a `cell` and its `width_um`), and the `bond_pad` (`cell`, `size_um`, `beside_um` in from its pad's side, the `metal` the chip's pins are on), and an `example`, the sides the window's form starts from | `layout_pad_ring` |
| `wires` | `signal_um` and `signal_metals` (from lowest up, each next to the last) for signals; `supply_um` and `supply_metals` (thick metals, two for one supply to cross another) for supplies | `layout_place_blocks`, `layout_route_chip` |
| `seal_ring` | its `width_um` and `corner_stairs`; `layers`, each `from_um` the edge, as wide as the ring or a trench of its own `width_um`; `strips` of short pieces outside; the `boundary` layer; the `marker`, one of the layers, under which the check made from the kit's rules lets cuts be trenches | `layout_seal_ring` |
| `fill` | `shapes`: rows of squares of `size_um`, `space_um` apart, on a `layer` wherever they are `away_um` from what is `around`. Or the foundry's own `script`, run by KLayout, with the files it wants `beside` it and its `settings`; one in Ruby (`.rb`), the kit's own or beside it, gets `in`, `out`, `top` and `run`, its folder (IHP's: its own macros, run by `fill.rb`) | `layout_fill` |

## What is not in a kit yet

`pdk_install` is SG13G2's, ASAP7's and ASAP5's, whose models it prepares; `kit_install` is any kit's. Both `ihp-sg13g2` and `sky130hd` declare Monte Carlo statistical sections (`mc`, `mc_process`, `mc_mismatch`, checked by `tools/kit_statistics.py`); `kit_install` resolves model folders by kit name under `OPENVLSI_KIT_MODELS` and drops stale stored paths.

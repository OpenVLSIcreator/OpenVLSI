# OpenVLSI 4-Tap Programmable FIR + Sigma-Delta DAC

For: Tiny Tapeout on SkyWater 130. Top cell: `tt_um_openvlsi_mac_dsp`, on sky130hd. Made by OpenVLSI on 2026-12-30.

Nothing has been sent to anyone: handing it in is yours to do.

## Handing it in

1. Make a repository from https://github.com/TinyTapeout/ttsky-verilog-template, put src, info.yaml and docs/info.md of this folder in it, and let its actions build and check it.
2. Hand it in on https://app.tinytapeout.com before the run closes. Tiles are paid for there.

## What was asked, and what was found

| | Asked | Found |
|---|---|---|
| met | Which run is open, and until which day? | by your word: Targeting next Tiny Tapeout SkyWater 130 shuttle (TTSKY27a, 1x1 tile 161.0 x 111.52 um). |
| met | One top cell, tt_um_ and a name no one else has | tt_um_openvlsi_mac_dsp |
| met | Exactly the tiles taken, from the origin | exactly 1x1, 161 x 111.52 um |
| met | The shuttle's ports, all of them | all 8 |
| met | Pins and supplies where the shuttle's frame has them | by your word: Generated as an exact 161.0 x 111.52 um 1x1 sky130hd tile without met5; drop src/, info.yaml, and docs/info.md into ttsky-verilog-template for shuttle frame integration. |
| met | Design rules | clean: the flow's own check |
| met | Layout matches schematic (LVS) | matched, 465 devices, 1754 nets: the flow's own |
| met | No electrical finding (ERC) | none |
| met | Antenna rules (advice) | no net, by the router's check |
| met | No layer the shuttle does not take | 38 layers, all of them known |
| met | Timing met at every corner | setup slack 9.742 ns, hold 0.454 ns at worst, at typ |
| met | The shuttle's own check is green on your repository | by your word: Local OpenVLSI DRC/LVS/ERC/timing/layer checks clean; ready for GitHub Actions precheck inside ttsky-verilog-template. |
| met | Its title | OpenVLSI 4-Tap Programmable FIR + Sigma-Delta DAC |
| met | Who made it | OpenVLSIcreator |
| met | What it does, in one line | 4-tap programmable signed 8-bit folded FIR filter with saturating MAC and 1st-order sigma… |
| met | The language it is written in | Verilog |
| met | How it works | Four signed 8-bit filter taps reset to [+64,+64,+64,+64] (moving average) and update at r… |
| met | How to test it | Assert rst_n=0 for 3 cycles, release rst_n=1, drive signed samples on ui_in with uio_in[3… |
| met | What the pins are for: ui[0] to ui[7], uo[0] to uo[7], uio[0] to uio[7] | 24 said |

Each of these checks was of the very layout in this folder (SHA-256 9136227c3a5f820b…), and the reports are here too.

## Files

- `README.md`
- `checklist.json`
- `docs/info.md`
- `gds/tt_um_openvlsi_mac_dsp.gds`
- `info.yaml`
- `lef/tt_um_openvlsi_mac_dsp.lef`
- `netlist/tt_um_openvlsi_mac_dsp.cdl`
- `netlist/tt_um_openvlsi_mac_dsp.v`
- `reports/drc/report.lyrdb`
- `reports/lvs/report.lvsdb`
- `reports/lvs/run.json`
- `reports/tt_um_openvlsi_mac_dsp_run.1/report.json`
- `reports/tt_um_openvlsi_mac_dsp_run.1/run.json`
- `reports/tt_um_openvlsi_mac_dsp_run.1/timing.json`
- `src/tt_um_openvlsi_mac_dsp.v`

`SHA256SUMS` has each file's checksum: `shasum -a 256 -c SHA256SUMS` in this folder says whether they are whole.

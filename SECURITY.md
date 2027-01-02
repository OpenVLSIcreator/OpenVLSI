# Security Policy

## Reporting a Vulnerability

If you discover a security vulnerability in OpenVLSI, OpenVLSI Studio, or TreeSPICE, please report it privately through [GitHub Private Vulnerability Reporting](https://github.com/OpenVLSIcreator/OpenVLSI/security/advisories/new).

Please include:

- A description of the issue and potential impact.
- Minimal reproduction steps, netlist, GDSII, or command sequence.
- Affected version or commit SHA, OS, and browser (if web).

## Scope Notes

- **OpenVLSI Studio (`openvlsi.vercel.app/studio`)** runs locally in your browser via WebAssembly and OPFS; user designs are not uploaded to a server. Immutable WebAssembly engine assets are loaded from jsDelivr (`OpenVLSIcreator/openvlsi-engine`) with SHA-256 Subresource Integrity checks and fallback to the site origin.
- **Desktop app** invokes external EDA tools (KLayout, Yosys, OpenROAD, Icarus Verilog, Verilator) on user-selected project files. Do not run untrusted Ruby/Tcl rule decks or Makefiles from unknown sources.

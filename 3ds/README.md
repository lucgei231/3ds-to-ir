# TextIR

This devkitPro/libctru homebrew app opens the 3DS software keyboard and sends
the entered UTF-8 bytes through the 3DS IRU service. The transmitted payload is
`CYD1`, one byte of text length, then the text (up to 111 UTF-8 bytes; the
keyboard input is limited to 37 UTF-16 code units).

Build from this directory in a devkitPro shell with `make`; this creates
`TextIR.3dsx`, `TextIR.cia`, and the 3DS menu icon/banner assets. Copy the CIA
to the 3DS SD card and install it with a homebrew CIA installer. The CIA is
test-signed for homebrew use and requires a 3DS with custom firmware; it is
not an eShop-signed package.
At startup it checks IR service access and shared-memory creation separately,
then prints the failing stage and decoded result if initialization still fails.
If the reported code was `0xE0E01BF5`, that code indicates an invalid address;
use the new startup checks to see whether it comes from shared-memory creation
or the IRU service initialization.

The Home Menu banner is a stereoscopic 3D model. The build generates
`TextIR_3D_Model.3mf` as a raised-relief model from `TextIR_banner.png`, converts
that 3MF mesh into a CGFX 3D scene, and packages the scene and banner audio into
`TextIR.bnr`. The CIA also sets the SMDH flags required for a 3D extended banner.
The `.bnr` remains necessary because it is the 3DS banner container; the HOME
Menu displays the 3D CGFX model inside it, not the `.3mf` file directly.

The first 3D-banner build fetches pinned `pycgfx` sources into the devkitPro
tools folder and installs its Python dependencies in a local virtual environment.
`tools/build_home_menu_banner.py` validates the generated CGFX against the
HOME Menu's 512 KiB limit before bannertool creates the `.bnr`.

The paired CYD sketch is currently a signal diagnostic, not a text decoder.
The 3DS uses IrDA-SIR, whereas a VS1838B is a 38 kHz remote-control receiver.
They may be incompatible; the diagnostic helps check whether GPIO27 sees any
activity. If no pulses are detected, an IrDA-compatible transceiver is needed
on the CYD before the text link can work.

The CYD sketch uses TFT_eSPI and expects its setup to match the CYD display
variant. For a common 2.8-inch ILI9341 CYD, select the matching
`Setup_ESP32_2432S028.h` setup in TFT_eSPI's `User_Setup_Select.h`.

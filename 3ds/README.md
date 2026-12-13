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

`TextIR_banner.png` is compiled into the 3DS's `.bnr` banner. `TextIR_3D_Model.3mf`
is a separate 3D-printable badge model; 3MF is not a Nintendo 3DS banner format
and is not embedded in the CIA.

The paired CYD sketch is currently a signal diagnostic, not a text decoder.
The 3DS uses IrDA-SIR, whereas a VS1838B is a 38 kHz remote-control receiver.
They may be incompatible; the diagnostic helps check whether GPIO27 sees any
activity. If no pulses are detected, an IrDA-compatible transceiver is needed
on the CYD before the text link can work.

The CYD sketch uses TFT_eSPI and expects its setup to match the CYD display
variant. For a common 2.8-inch ILI9341 CYD, select the matching
`Setup_ESP32_2432S028.h` setup in TFT_eSPI's `User_Setup_Select.h`.

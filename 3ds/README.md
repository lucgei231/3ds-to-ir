# TextIR

This devkitPro/libctru homebrew app provides a bottom-screen touch keyboard and
sends the entered ASCII text through the 3DS IRU service. Tap a key to type, or
move the selection with the D-pad/Circle Pad and press A. Tap DELETE or press B
to erase, tap CASE or press R to change case, and tap SEND or press Y to send.
Text grows until the 3DS runs out of available memory. Longer messages are sent
in 100-character chunks. The unchanged CYD displays each chunk separately,
replacing the previous chunk; a three-second pause between chunks gives time to
read each one. A full-size chunk can take about two minutes to transmit.
Text is sent as identical one-byte IR beacons. A 550 ms gap marks the start;
each following beacon interval encodes one MSB-first data bit (100 ms for 0,
190 ms for 1). The decoded frame contains the chunk length, ASCII text, and an
XOR checksum.
This timing code is intended for the CYD receiver that reports one falling
edge per beacon, even when it cannot decode the 3DS's IrDA-SIR payload.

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

The paired CYD sketch timestamps falling edges on GPIO27, reconstructs the
timed bits, and writes each decoded character to the display as it arrives. It
centers and wraps the text, reducing its font size only as needed to fit; the
received bytes are also logged to Serial. The receiver must produce a separate
falling edge for each beacon and return high between transmissions.

The CYD sketch uses TFT_eSPI and expects its setup to match the CYD display
variant. For a common 2.8-inch ILI9341 CYD, select the matching
`Setup_ESP32_2432S028.h` setup in TFT_eSPI's `User_Setup_Select.h`.

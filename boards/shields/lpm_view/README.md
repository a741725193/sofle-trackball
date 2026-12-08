# JDI LPM009M360A (144x72) view

This shield replaces the nice!view display with a JDI LPM009M360A memory LCD
using the `jdi,lpm009m360a` driver from
[ZMK-JDI](https://github.com/a741725193/ZMK-JDI).

The shield expects a `&lpm_view_spi` SPI bus in the keyboard shield/board DTS
with at least SCK, MOSI, and CS defined. The JDI panel uses the same 3-wire
SPI pinout as nice!view (plus power), so the existing nice!view header can be
reused.

The custom status widget was adapted from ZMK's nice!view widget for the
144x72 resolution. If the image is mirrored or inverted, adjust `rotation`
and `reverse` in `lpm_view.overlay`.

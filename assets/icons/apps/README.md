# NebulaOS application icons

Place application icons in this folder as uncompressed BMP files. Supported
formats are 24-bit or 32-bit BMP, up to 256 by 256 pixels. Square icons around
48 by 48 pixels work well. The build embeds the files in the kernel image.

Use these names to replace the current dock letter marks:

- `home.bmp`
- `files.bmp`
- `terminal.bmp`
- `settings.bmp`
- `power.bmp`

The icon loader can also draw another BMP by its filename key, for example
`icon_draw_named("calculator", x, y, 32, 32)`. Add the file and run `make iso`
to include it in the next image. If a dock icon is missing or invalid, NebulaOS
continues to show the existing letter mark.

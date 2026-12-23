# Nebula API standalone image

This folder contains the public Nebula API headers and implementations, a demo that exercises the APIs, and an isolated copy of the OS sources used to produce a bootable ISO.

## Build

From this folder's parent project directory, run:

```sh
make -C nebula iso
```

The image is written to `nebula/system/nebula.iso`. The `nebula/system` tree is the build snapshot; edits made there do not change the original OS source tree. To remove generated objects and the image, run `make -C nebula clean`.

The API showcase starts after kernel initialization. It demonstrates screen drawing, colors, file and directory operations, path helpers, keyboard/mouse events, windows, and the UI controls. Press Escape to leave it and continue to the shell.

# Themes

gpulse ships three themes: `aurora` (default), `btop` and `nord`. Switch with `t`, in
the options menu (`o`), with `--theme NAME` or with `theme = NAME` in the
[config file](configuration.md).

## User themes

A user theme is a text file named `<name>.theme` in the `themes` folder of the config
directory:

| OS | Folder |
|---|---|
| Windows | `%APPDATA%\gpulse\themes\` |
| Linux | `$XDG_CONFIG_HOME/gpulse/themes/` (default `~/.config/gpulse/themes/`) |
| macOS | `~/.config/gpulse/themes/` |

- The file name without `.theme` is the theme name (`ocean.theme` → `theme = ocean`).
- Themes are loaded at start-up, in file-name order, after the built-in ones.
- A user theme with a built-in name (`aurora.theme`, `btop.theme`, `nord.theme`)
  replaces that built-in theme.
- Every key is optional. **Missing keys inherit from `aurora`**, so a theme can change
  just a few colours.

## Format

```ini
# Comment lines start with '#'
key = value
```

- Colours are hex: `#rrggbb` (exactly six hex digits, upper or lower case).
- Gradients are 2 to 4 hex colours separated by spaces, from low to high values.
- Problems are reported as footer warnings (`<name>:<line>: <problem>`) and that line is
  skipped: unknown key, invalid colour, a gradient with fewer than 2 or more than 4
  stops, or a line without `=`.
- A file with no valid key at all is skipped (`<name>: no valid theme keys, skipped`).

## Keys

### Colours

| Key | Used for |
|---|---|
| `bg` | Background |
| `fg` | Normal text |
| `dim` | Labels and secondary text |
| `faint` | Empty meter cells and separator lines |
| `title` | Titles, header name and clock, selected text |
| `sel` | Selected row background |
| `accent` | Header dot, key hints and options menu |
| `cache` | Cache segment of the memory bar |
| `nv` | NVIDIA vendor colour (GPU processes) |
| `amd` | AMD vendor colour (GPU processes) |
| `intel` | Intel vendor colour (GPU processes) |
| `border_cpu` | Border of the cpu panel |
| `border_gpu` | Border of the gpu panel |
| `border_mem` | Border of the mem panel |
| `border_io` | Border of the io panel |
| `border_procs` | Border of the gpu processes panel |

### Gradients (2–4 stops)

| Key | Used for |
|---|---|
| `grad_cpu` | CPU meters and graph |
| `grad_gpu` | GPU utilisation |
| `grad_vram` | GPU memory |
| `grad_mem` | System memory |
| `grad_temp` | Temperatures |
| `grad_pwr` | GPU power |
| `grad_net` | Network download |
| `grad_net_up` | Network upload |
| `grad_disk` | Disk usage and rates |

## Example

The built-in `aurora` theme written as a file. Copy it to
`themes/mytheme.theme`, change what you like and set `theme = mytheme`:

```ini
# mytheme.theme - starts as a copy of aurora
bg     = #0a0d14
fg     = #c5cde0
dim    = #5c6680
faint  = #1c2232
title  = #ffffff
sel    = #1e2844
accent = #7af0c1
cache  = #33639b
nv     = #76b900
amd    = #ff4d5e
intel  = #3b82f6

border_cpu   = #2ec4b6
border_gpu   = #9b5de5
border_mem   = #f9c74f
border_io    = #4cc9f0
border_procs = #f15bb5

grad_cpu    = #2ec4b6 #90f1a0 #f9c74f #f94160
grad_gpu    = #4cc9f0 #7b6cff #c77dff #f15bb5
grad_vram   = #5e60ce #9b5de5 #f15bb5
grad_mem    = #f9c74f #f8961e #f94144
grad_temp   = #4cc9f0 #90f1a0 #f9c74f #f94144
grad_pwr    = #90f1a0 #f9c74f #f94144
grad_net    = #4cc9f0 #5e60ce
grad_net_up = #f15bb5 #f9c74f
grad_disk   = #2ec4b6 #f9c74f #f94144
```

A minimal theme that only changes the background and the CPU gradient:

```ini
bg       = #101418
grad_cpu = #3a86ff #ff006e
```

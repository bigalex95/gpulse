# Configuration

gpulse reads one plain-text config file. On first run it writes the defaults, each key
with a one-line comment, so there is always a file to edit.

## Location

| OS | Path |
|---|---|
| Windows | `%APPDATA%\gpulse\gpulse.conf` |
| Linux | `$XDG_CONFIG_HOME/gpulse/gpulse.conf`, or `~/.config/gpulse/gpulse.conf` when `XDG_CONFIG_HOME` is unset |
| macOS | `~/.config/gpulse/gpulse.conf` (`$XDG_CONFIG_HOME/gpulse/` if that variable is set) |

`--config PATH` uses a different file. User themes are always read from the `themes`
folder in the default config directory (see [themes.md](themes.md)).

## Format

```ini
# Comment lines start with '#'
key = value
```

- One `key = value` per line; spaces around `=` are optional. A UTF-8 BOM is accepted.
- Keys are case-sensitive. Values of `graph_style`, `temp_unit`, `shown_panels` and
  `panel_order` are not, and neither is `auto` for `gpu`.
- Unknown keys are ignored and kept when gpulse rewrites the file.
- When gpulse saves a setting (a key press or the options menu), it rewrites the known
  keys in place, normalized (e.g. `AUTO` becomes `auto`, invalid values are replaced
  by their defaults), and keeps your comments, unknown keys and line order. Missing
  keys are appended with their comment.

## Keys

| Key | Default | Allowed values | Comment written by gpulse |
|---|---|---|---|
| `theme` | `aurora` | `aurora`, `btop`, `nord` or a user theme name | Color theme: aurora, btop, nord or a user theme name |
| `interval_ms` | `1000` | integer `250`–`5000` | Refresh interval in milliseconds (250-5000) |
| `shown_panels` | `cpu gpu mem io procs` | any of `cpu gpu mem io procs`, space separated | Visible panels, space separated: cpu gpu mem io procs |
| `panel_order` | `cpu gpu mem io procs` | the same names, each at most once | Panel order in one-column mode, space separated |
| `graph_style` | `braille` | `braille`, `block` | Graph style: braille or block |
| `temp_unit` | `c` | `c`, `f` | Temperature unit: c or f |
| `gpu` | `auto` | `auto` or a non-negative adapter index `0`, `1`, ... | GPU to show: auto or adapter index (0, 1, ...) |
| `font_size` | `10` | integer `6`–`32` | Font size used by --install-shortcut (6-32) |

Notes:

- `shown_panels`: panels not listed are hidden. Toggle them at runtime with `1`–`5`.
- `panel_order` only affects the one-column layout (below 110 columns). Panels you do
  not list keep their default relative order after the listed ones. The two-column
  arrangement is fixed.
- `gpu = auto` shows the primary (discrete) GPU in the GPU panel; an index picks a
  specific adapter (adapters are numbered from `0`, discrete ones first, then
  integrated ones). An index with no matching adapter (e.g. `gpu = 3` on a machine
  with two GPUs) behaves like `auto`. The options menu cycles through the available
  adapters.
- `font_size` is not used by the monitor itself; it is the default for
  `--install-shortcut` on Windows.

A default file looks like this:

```ini
# Color theme: aurora, btop, nord or a user theme name
theme = aurora

# Refresh interval in milliseconds (250-5000)
interval_ms = 1000

# Visible panels, space separated: cpu gpu mem io procs
shown_panels = cpu gpu mem io procs

# Panel order in one-column mode, space separated
panel_order = cpu gpu mem io procs

# Graph style: braille or block
graph_style = braille

# Temperature unit: c or f
temp_unit = c

# GPU to show: auto or adapter index (0, 1, ...)
gpu = auto

# Font size used by --install-shortcut (6-32)
font_size = 10
```

## Invalid values

An invalid value never stops gpulse. The key falls back to its default and the footer
shows a warning in the form `<key>: <value> <problem>, using <default>`, for example:

```text
interval_ms: 99999 out of range (250-5000), using 1000
graph_style: dots is not braille or block, using braille
shown_panels: cpu ram contains unknown panel 'ram', using cpu gpu mem io procs
gpu: RTX 3050 is not auto or a GPU index, using auto
```

An empty value gives `<key>: empty value, using <default>`. A `theme` that names no
known theme falls back to `aurora` with `theme: <name> not found, using aurora`.

## Command-line overrides

These apply to the current run only and are not written to the file:

| Option | Overrides | Invalid value |
|---|---|---|
| `--theme NAME` | `theme` | warning, `aurora` is used |
| `--interval MS` | `interval_ms` | out of range: clamped to 250–5000 with a warning; not a number: warning, config value kept |
| `--config PATH` | the config file location | — |
| `--install-shortcut --font-size N` | `font_size` (Windows shortcut only) | out of range (6–32): error |

Settings you change with keys or the options menu while running are saved to the file,
even when the run started with `--theme` or `--interval`.

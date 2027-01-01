# Plotting

Mylo's plotting library draws 2D and 3D plots, images and volumes, in the style of MATLAB.

![Some of the demos](plot.png)

```javascript
import native "plot.mylo"

x: f64[] = Plot::linspace(0, 10, 200)

f: Plot::Figure = Plot::figure(800, 600)
f.plot(x, Plot::sin(x), "b-")
f.title("A sine wave")
f.xlabel("Time (s)")
f.show()
```

It's one of the [modules](../README.md#the-modules-directory), so build Mylo with `-DMODULES=ON`.
There's a demo of every kind of plot in `modules/plot/demos`:

```bash
> ./mylo modules/plot/demos/surface.mylo
```

Two things to know:

* **Every argument is needed.** Pass `""` for the usual style and `[]` for values to be chosen for you.
* **A call styles what was plotted last.** `f.plot(...)` and then `f.line_width(2)` changes that line.

Mistakes, such as an `x` and `y` of different lengths, print a message starting `[Plot]` and leave
that plot out. `Plot::error()` returns the last one.

## Axis steps

Steps are chosen so that they're easy to read and their labels fit:

* They're 1, 2 or 5 times a power of ten, or 2.5 when that would leave fewer than four, and never
  more than ten of them.
* Labels are measured, so wide ones such as `12000` get wider steps, as do small plots.
* Limits are moved out to whole steps. Bars, areas and histograms start at zero.
* Large and small numbers share a factor, such as `×10³`. Long numbers that hardly change share an
  offset, such as `+101,325`.
* Counts, rows and columns only get whole numbers.

To set them, use these. Each has a `y` and a `z` version.

| Method | |
|---|---|
| `xstep(6)` | A tick every 6 |
| `xtick_count(4)` | At most 4 steps, at round values |
| `xticks([0, 9, 17])` | Ticks at exactly these values |
| `xticklabels(["a", "b"])` | Names for the ticks, in order. Long ones are slanted |
| `xformat("%.2f")` | How to write them: a `printf` format, or `percent`, `comma`, `si` (`1.5k`) or `sci` |
| `xminor(5)` | Divides each step into 5 with small ticks |
| `xlim(0, 24)` | The ends of the axis. If the first is larger, the axis runs backwards |
| `xlog(true)`, `xreverse(true)` | A log scale, or backwards |
| `xlabel("Time")` | The axis label |
| `xauto()` | Back to automatic |

`limits("tight")` ends every axis at the data, `limits("padded")` leaves a little room, and
`limits("ticks")` is the usual way. `get_ticks("x")`, `get_tick_labels("x")`, `get_step("x")` and
`get_limits("x")` return what was chosen.

## Plots

Arrays can be of any number type. A matrix is one flat array, a row at a time.

| 2D | |
|---|---|
| `plot(x, y, style)` | Lines and markers |
| `scatter(x, y, style)` | Markers |
| `bubble(x, y, sizes, values)` | Markers with their own sizes and colours. Either can be `[]` |
| `stem(x, y, style)`, `stairs(x, y, style)` | |
| `errorbar(x, y, error, style)`, `errorbar_range(x, y, below, above, style)` | |
| `area(x, y, color)`, `fill_between(x, low, high, color)`, `polygon(x, y, color)` | |
| `bar(x, heights)`, `barh(y, lengths)` | `x` is numbers, names, or `[]` for 1, 2, 3... |
| `bar_grouped(x, heights, series)`, `bar_stacked(x, heights, series)` | Several series, with a row of `heights` for each place. Also `barh_grouped` and `barh_stacked` |
| `hist(values, bins)` | `bins` is `[]`, `[n]`, or the edges |
| `boxplot(values, name)`, `boxplot_groups(values, groups)` | One box at a time, or one for each number in `groups` |
| `pie(values, names)` | |
| `imshow(rgb, rows, cols)` | A picture, as red, green and blue bytes |
| `imagesc(z, rows, cols)`, `imagesc_at(z, rows, cols, x, y)` | A matrix as colours. `x` and `y` are the first and last positions |
| `contour(x, y, z, levels)`, `contourf(x, y, z, levels)` | `levels` is `[]`, `[n]`, or the levels |
| `quiver(x, y, u, v, color)` | Arrows |
| `hline(y, style)`, `vline(x, style)`, `text(x, y, text)` | |

| 3D | |
|---|---|
| `plot3(x, y, z, style)`, `scatter3(x, y, z, style)`, `bubble3(x, y, z, values)` | |
| `surf(x, y, z)`, `mesh(x, y, z)` | An `x` for each column, a `y` for each row, and a `z` for every point |
| `surf_colored(x, y, z, values)` | Coloured by something other than height |
| `surface(x, y, z, rows, cols)` | An `x`, `y` and `z` for every point, for shapes such as a sphere |
| `contour3(x, y, z, levels)`, `bar3(z, rows, cols)`, `text3(x, y, z, text)` | |
| `volshow(values, [nx, ny, nz])` | A volume, seen through like fog. See `opacity`, `threshold` and `brightest` below |
| `isosurface(values, size, level, color)` | The surface where a volume crosses a value |
| `slice(values, size, xs, ys, zs)` | Planes through a volume |

Volumes go along `x`, then `y`, then `z`.

## Style

Style strings are MATLAB's: a colour, a line and a marker, in any order, such as `"r--o"`.

* Colours: `r g b c m y k w`, a name such as `orange` or `teal`, or `#rrggbb`
* Lines: `-`, `--`, `:` and `-.`
* Markers: `o . x + * s d ^ v < > p h`. A marker without a line draws only the markers.

For the last thing plotted: `style`, `color`, `rgb(r, g, b)`, `edge_color`, `line_width`,
`marker_size`, `hollow`, `alpha`, `bar_width`, `arrow_scale`, `label` (its name in the legend),
`shading("faceted" | "flat" | "interp")` and `lighting` for surfaces, and `opacity`, `threshold` and
`brightest` for volumes.

For the axes: `title`, `grid`, `minor_grid`, `axis_equal`, `axis_off`, `legend([names])`,
`legend_at(place)`, `colorbar(label)`, `colormap(name)`, `clim(low, high)`, `view(azimuth, elevation)`
and `zoom`. Legends go in the emptiest corner unless `place` is `northeast`, `south`, `outside` and
so on. Colour maps are `viridis`, `plasma`, `inferno`, `turbo`, `jet`, `hot`, `cool`, `gray`, `bone`,
`coolwarm` and `hsv`.

For the figure: `subplot(rows, cols, position)`, `subplot_span(rows, cols, first, last)`,
`suptitle`, `name` (the window's title), `dark`, `font_size`, `clf` and `close`.

## Showing and saving

`f.show()` opens a window and waits for it to close. `Plot::show()` does so for every figure at once.
Windows grow to suit the display's scale.

| | |
|---|---|
| Drag | Move a 2D plot, or turn a 3D one |
| Drag with the right button, wheel, `+`, `-` | Zoom |
| Arrow keys | Move or turn |
| `R` | Back to the first view |
| `G` | Grid |
| `S` | Save a PNG in the current folder |
| `Esc` | Close |

`f.save("plot.png")` saves a PNG at twice the figure's size. `f.render(rgb, width, height)` draws into
an array of `width * height * 3` bytes, for showing in a window of your own.

### Dear ImGui

`plot_imgui.mylo` shows figures in one resizable Dear ImGui window instead, with a tab for each and a
toolbar that includes the axis steps:

```javascript
import native "plot_imgui.mylo"

f: Plot::Figure = Plot::figure(800, 600)
f.plot([1, 2, 3], [4, 1, 5], "")
PlotUI::show()
```

### Without a display

Set `MYLO_PLOT_HEADLESS` to a folder, and `show()` saves `figure1.png` and so on there instead of
opening a window. Set it to `1` to draw without saving, as the tests do.

## Making data

* `Plot::linspace(first, last, n)` and `Plot::randn(n)`
* `Plot::exp`, `log`, `log10`, `sqrt`, `abs`, `sin`, `cos`, `tan` and `tanh` take a number or an array.
* `Plot::evaluate(x, y, "f")` calls your function `f` for every point of a grid, ready for `surf` or
  `contour`. `Plot::evaluate3(x, y, z, "f")` does the same for volumes.
* `-`, `*` and `/` work between arrays, but `+` joins them, so use `Plot::add(a, b)`.

## Building a program

`--build` needs the library's sources, and PixelWindow's:

```bash
> ./mylo --build my_plot.mylo
> cc out.c src/{vm,mylolib,utils,debug_adapter,compiler,vm_options}.c \
     modules/plot/mplot.c modules/plot/plot_*.c modules/pixel_window/pixel_window_impl.c \
     -Isrc -Imodules/plot -Imodules/pixel_window -lX11 -lm -o my_plot
```

## How it works

The library is C, in `modules/plot`, and needs only the C library. Figures hold axes, and axes hold
artists such as lines and surfaces. Each is drawn into an RGB array.

| | |
|---|---|
| `plot.mylo` | `Figure`, and the PixelWindow viewer |
| `mplot.c` | The functions Mylo calls, and properties |
| `plot_axis.c` | Limits, steps and labels |
| `plot_data.c` | Turns each kind of plot into artists |
| `plot_draw.c`, `plot_3d.c` | Layout and drawing |
| `plot_raster.c` | Smooth lines, shapes and text, and PNGs |
| `plot_view.c` | The mouse and keys |
| `plot_imgui.cpp` | The Dear ImGui viewer |

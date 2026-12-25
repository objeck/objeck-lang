# Plotting (System.Plot)

**In plain words:** Make charts from your numbers and save them as picture files. New to Objeck? [Start here](../GETTING_STARTED.md).

Draw charts from your program and save them as files: lines, scatters, bars, histograms, box plots, heatmaps and ROC curves. SVG output needs no display, so it works on a server.

| | |
|---|---|
| `use` | `System.Plot` |
| Compile with | `-lib plot,gen_collect` |
| Needs | nothing for SVG; SDL2 for PNG files and windows ([below](#save-a-png-or-open-a-window)) |

## Example

A line and some points on the same axes. The program is [`plot.obs`](../../programs/examples/libraries/plot.obs):

```ruby
use System.Plot;

class PlotExample {
  function : Main(args : String[]) ~ Nil {
    # the numbers to draw: the same x values serve both series
    month := [1.0, 2.0, 3.0, 4.0, 5.0, 6.0];
    forecast := [10.0, 12.0, 14.0, 16.0, 18.0, 20.0];
    actual := [9.5, 12.8, 13.1, 16.9, 17.4, 21.2];

    # a figure is the canvas, in pixels; its axes hold what is drawn
    figure := Figure->New(640, 400);
    axes := figure->GetAxes();
    axes->SetTitle("Sales");
    axes->SetXLabel("month");
    axes->SetYLabel("units");

    # a line for the plan, dots for what happened; named series get a legend
    axes->Plot("forecast", month, forecast);
    axes->Scatter("actual", month, actual);

    # SVG is text, so no display is needed and any browser can open it
    if(figure->Save("chart.svg")) {
      "wrote chart.svg"->PrintLine();
    }
    else {
      "could not write chart.svg"->ErrorLine();
    };
  }
}
```

```text
$ obc -src plot.obs -lib plot,gen_collect
$ obr plot.obe
wrote chart.svg
```

Open `chart.svg` in a browser to see the chart, its title, axis labels and legend.

How it works:

- A `Figure` is the whole picture; its `Axes` is one chart inside it.
- Each drawing call adds a series, and the axis ranges are chosen to fit them all.
- Nothing is rendered until `Save` (or `ToSvg`, which returns the text).

## Several charts in one figure

`Subplots` divides the figure into a grid:

```ruby
use System.Plot;

class Bars {
  function : Main(args : String[]) ~ Nil {
    # two plots side by side: 1 row, 2 columns
    figure := Figure->New(900, 360);
    figure->Subplots(1, 2);

    left := figure->GetAxes(0, 0);
    left->SetTitle("Orders by day");
    left->SetCategories(["Mon", "Tue", "Wed", "Thu", "Fri"]);
    # the name appears in the legend; "" leaves it out
    left->Bar("", [14.0, 22.0, 19.0, 25.0, 31.0]);

    right := figure->GetAxes(0, 1);
    right->SetTitle("Minutes to ship");
    minutes := [12.0, 15.0, 15.0, 18.0, 19.0, 21.0, 22.0, 22.0, 23.0, 25.0, 28.0, 34.0];
    # 6 bins
    right->Hist("", minutes, 6);

    if(figure->Save("orders.svg")) {
      "wrote orders.svg"->PrintLine();
    };
  }
}
```

```text
$ obc -src bars.obs -lib plot,gen_collect
$ obr bars.obe
wrote orders.svg
```

## Save a PNG or open a window

The `@plot` library group adds `plot_sdl`, which draws the same figure with SDL2:

```ruby
use System.Plot, System.Plot.SDL;

class Png {
  function : Main(args : String[]) ~ Nil {
    figure := Figure->New(600, 360);
    axes := figure->GetAxes();
    axes->SetTitle("Squares");
    axes->Plot("", [1.0, 2.0, 3.0, 4.0], [1.0, 4.0, 9.0, 16.0]);

    # drawn off screen: no window and no display needed
    saved := PlotPng->Save(figure, "squares.png");
    "saved: {$saved}"->PrintLine();

    # pass --window to look at it: wheel zooms, drag pans, Escape closes
    if(args->Size() > 0 & args[0]->Equals("--window")) {
      PlotWindow->New(figure, "Squares")->Run();
    };
  }
}
```

```text
$ obc -src png.obs -lib "@plot,gen_collect"
$ obr png.obe
saved: true
```

On Linux this needs the SDL2 packages (`tools/install_deps.sh`).

## Main classes

| Class | What you do with it |
|---|---|
| `Figure` | `New(width, height)`, `Subplots`, `GetAxes`, `Save`, `ToSvg` |
| `Axes` | `Plot`, `Scatter`, `Bar`, `Hist`, `Box`, `Heatmap`, `ConfusionMatrix`, `RocCurve`, `PrCurve`; titles, labels, limits, log scales |
| `PlotPng` (`System.Plot.SDL`) | `Save` a figure as a PNG |
| `PlotWindow` (`System.Plot.SDL`) | `Run` an interactive window with zoom and pan |

## More

- [AI guide: plotting](../AI.md#plotting-systemplot) and the [design notes](../PLOT_DESIGN.md)
- Longer programs: [`plot_demo.obs`](../../programs/examples/ml/plot_demo.obs), [`plot_evaluation.obs`](../../programs/examples/ml/plot_evaluation.obs), [`plot_window.obs`](../../programs/examples/ml/plot_window.obs)
- [API reference: `Figure`](https://www.objeck.org/api/latest/system.plot-figure.html)
- Source: [`plot.obs`](../../core/compiler/lib_src/plot.obs), [`plot_sdl.obs`](../../core/compiler/lib_src/plot_sdl.obs)

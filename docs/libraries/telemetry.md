# Telemetry

**In plain words:** Measure how long parts of your program take. New to Objeck? [Start here](../GETTING_STARTED.md).

Find out how fast your code or model really is: time calls, get the typical and the slow-tail latency, save the measurements and use them later to predict what a call will cost. Memory use stays bounded however long it runs.

| | |
|---|---|
| `use` | `System.Telemetry` |
| Compile with | `-lib telemetry,gen_collect,json` |
| Needs | nothing; `nvidia-smi` only for the optional GPU sampler |

## Example

Statistics of known numbers, then timing of real work. The program is [`telemetry.obs`](../../programs/examples/libraries/telemetry.obs):

```ruby
use System.Telemetry;

class Measure {
  function : Main(args : String[]) ~ Nil {
    # summarize numbers you already have (say, milliseconds); 0 = no warm-up
    stats := SeriesStats->New(0);
    values := [2.0, 4.0, 4.0, 4.0, 5.0, 5.0, 7.0, 9.0];
    each(value in values) {
      stats->Add(value);
    };
    # p50 is the typical call, p95 the slow tail
    "count {$(stats->GetCount())}, mean {$(stats->GetMean()):.1}, p50 {$(stats->GetP50()):.1}, p95 {$(stats->GetP95()):.1}"->PrintLine();

    # or time real work: the first 10 runs are warm-up and are not counted
    recorder := TimingRecorder->New();
    recorder->SetWarmup(10);
    data := Float->New[4096];
    each(run : 100) {
      # a series is named by (model, device, batch); the probe times one call
      probe := recorder->Start("sumsq", "cpu", 4096, "");
      Sum(data);
      probe->Stop();
    };

    # the times differ on every machine, so print only how many were kept
    entry := recorder->GetStore()->GetEntries()->Get(0);
    "{$(entry->GetModel())} on {$(entry->GetDevice())}: {$(entry->GetStats()->GetCount())} samples kept"->PrintLine();
  }

  # the work being measured
  function : Sum(data : Float[]) ~ Float {
    sum := 0.0;
    each(i : data) {
      sum += data[i] * data[i];
    };
    return sum;
  }
}
```

```text
$ obc -src telemetry.obs -lib telemetry,gen_collect,json
$ obr telemetry.obe
count 8, mean 5.0, p50 4.0, p95 9.0
sumsq on cpu: 90 samples kept
```

90 samples are kept from 100 runs because the first 10 were warm-up.

How it works:

- A series is named by model, device and batch size, so different setups are not mixed.
- Times come from a monotonic clock, so changes to the system time do not distort them.
- Percentiles (p50, p95, p99) show the tail that an average hides.

## Time a function

```ruby
use System.Telemetry;

class TimeIt {
  function : Main(args : String[]) ~ Nil {
    # time one call of a function: (model, device, batch, tag, the work)
    ms := Telemetry->Time("fill", "cpu", 1, "", TimeIt->Fill() ~ Nil);
    "took a measurable time: {$(ms >= 0.0)}"->PrintLine();

    # or start and stop around any block of code
    probe := Telemetry->Start("fill", "cpu", "");
    Fill();
    probe->Stop();

    "series recorded: {$(Telemetry->Default()->GetStore()->GetEntries()->Size())}"->PrintLine();
  }

  # the work being measured
  function : Fill() ~ Nil {
    data := Int->New[100000];
    each(i : data) {
      data[i] := i;
    };
  }
}
```

```text
$ obc -src time.obs -lib telemetry,gen_collect,json
$ obr time.obe
took a measurable time: true
series recorded: 1
```

## Save measurements and predict from them

```ruby
use System.Telemetry;

class Profile {
  function : Main(args : String[]) ~ Nil {
    # record a few calls of one model at batch size 8
    recorder := TimingRecorder->New();
    each(run : 20) {
      probe := recorder->Start("embed", "cpu", 8, "");
      Work();
      probe->Stop();
    };

    # keep the measurements in a JSON file, and as CSV for a spreadsheet
    recorder->GetStore()->Save("profile.json");
    recorder->GetStore()->SaveCsv("profile.csv");

    # a later run loads the file and asks what a call is likely to cost
    store := ProfileStore->Load("profile.json");
    known := store->Predict("embed", "cpu", 8) <> Nil;
    "batch 8 known: {$known}"->PrintLine();
    missing := store->Predict("embed", "cpu", 999) = Nil;
    "batch 999 unknown: {$missing}"->PrintLine();
  }

  function : Work() ~ Nil {
    data := Int->New[10000];
    each(i : data) {
      data[i] := i * i;
    };
  }
}
```

```text
$ obc -src profile.obs -lib telemetry,gen_collect,json
$ obr profile.obe
batch 8 known: true
batch 999 unknown: true
```

The program writes `profile.json` and `profile.csv`. A prediction is `Nil` for a setup that was never measured.

## Main classes

| Class | What you do with it |
|---|---|
| `Telemetry` | time with the shared recorder: `Start`, `Time`, `Predict` |
| `TimingRecorder`, `TimingProbe` | your own recorder: `SetWarmup`, `Start`, `Stop` |
| `SeriesStats` | summarize numbers: `Add`, `GetMean`, `GetP50`, `GetP95`, `GetP99` |
| `ProfileStore` | `Save`, `Load`, `SaveCsv`, `Merge`, `Predict` |
| `RuntimeSampler`, `GpuSampler`, `EnergyEstimator` | host memory and collector figures, GPU readings, an energy estimate |

## More

- [AI guide: inference telemetry](../AI.md#inference-telemetry-systemtelemetry)
- Longer programs: [`telemetry_38.obs`](../../programs/deploy/telemetry_38.obs), [`telemetry_demo.obs`](../../programs/examples/telemetry_demo.obs)
- [API reference: `Telemetry`](https://www.objeck.org/api/latest/system.telemetry-telemetry.html)
- Source: [`telemetry.obs`](../../core/compiler/lib_src/telemetry.obs)

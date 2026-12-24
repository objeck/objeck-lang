# MP3 encoding (LAME)

**In plain words:** Turn recorded or generated sound into an MP3 file. New to Objeck? [Start here](../GETTING_STARTED.md).

Turn raw audio samples into MP3 data, to save recordings or generated sound in a small file. The library wraps the [LAME](https://lame.sourceforge.io/) encoder and has one call.

| | |
|---|---|
| `use` | `Game.SDL2.Aux` (the bundle's name; SDL2 is not needed) |
| Compile with | `-lib lame` |
| Needs | nothing on Windows and macOS; on Linux the LAME library (`tools/install_deps.sh`) |

The input format is fixed: **16-bit mono samples at 22050 Hz**, low byte first. Anything else is encoded as if it were that, and plays at the wrong speed or as noise.

## Example

Make one second of a tone and save it as `tone.mp3`. The program is [`lame.obs`](../../programs/examples/libraries/lame.obs):

```ruby
# the MP3 encoder lives in this bundle, although it needs no SDL2
use Game.SDL2.Aux;

class LameExample {
  function : Main(args : String[]) ~ Nil {
    # the encoder reads one format only: 16-bit mono samples at 22050 Hz
    pcm := Tone(440.0, 22050);

    mp3 := Lame->PcmToMp3(pcm);
    if(mp3 = Nil) {
      "encoding failed"->ErrorLine();
      return;
    };

    # the bytes are a complete MP3 stream, ready to be written as they are
    if(System.IO.Filesystem.FileWriter->WriteFile("tone.mp3", mp3)) {
      smaller := mp3->Size() * 4 < pcm->Size();
      "wrote tone.mp3, under a quarter of the raw size: {$smaller}"->PrintLine();
    };
  }

  # one second of a sine wave as raw samples
  function : Tone(hertz : Float, rate : Int) ~ Byte[] {
    # two bytes per sample
    pcm := Byte->New[rate * 2];
    each(i : rate) {
      # 8000 of a possible 32767, so it is not painfully loud
      value := (8000.0 * (2.0 * Float->Pi() * hertz * i->As(Float) / rate->As(Float))->Sin())->As(Int);
      # store the signed number in two bytes, low byte first
      if(value < 0) {
        value += 65536;
      };
      pcm[i * 2] := (value and 255)->As(Byte);
      pcm[i * 2 + 1] := ((value / 256) and 255)->As(Byte);
    };
    return pcm;
  }
}
```

```text
$ obc -src lame.obs -lib lame
$ obr lame.obe
wrote tone.mp3, under a quarter of the raw size: true
```

How it works:

- `Tone` fills a `Byte[]` with two bytes per sample.
- `Lame->PcmToMp3` returns the MP3 bytes, or `Nil` if encoding fails.
- The result is a whole stream, so writing it to a file is all that is left to do.

## Convert a WAV file

A plain WAV file is a short header followed by the same kind of samples:

```ruby
use Game.SDL2.Aux, System.IO.Filesystem;

class WavToMp3 {
  function : Main(args : String[]) ~ Nil {
    wav := FileReader->ReadBinaryFile("speech.wav");
    if(wav = Nil | wav->Size() <= 44) {
      "could not read speech.wav"->ErrorLine();
      return;
    };

    # a plain WAV file is a 44 byte header followed by the samples; it must be
    # 16-bit mono at 22050 Hz, and this program does not check that
    pcm := Byte->New[wav->Size() - 44];
    each(i : pcm) {
      pcm[i] := wav[i + 44];
    };

    mp3 := Lame->PcmToMp3(pcm);
    if(mp3 = Nil) {
      "encoding failed"->ErrorLine();
      return;
    };
    FileWriter->WriteFile("speech.mp3", mp3);
    "wrote speech.mp3 from {$(pcm->Size())} bytes of samples"->PrintLine();
  }
}
```

With a two-second, 22050 Hz mono `speech.wav`:

```text
$ obc -src wav.obs -lib lame
$ obr wav.obe
wrote speech.mp3 from 88200 bytes of samples
```

## Main classes

| Class | What you do with it |
|---|---|
| `Lame` | `PcmToMp3` turns sample bytes into MP3 bytes |

## More

- [SDL2](sdl.md) plays the result
- [API reference: `Lame`](https://www.objeck.org/api/latest/game.sdl2.aux-lame.html)
- Source: [`lame.obs`](../../core/compiler/lib_src/lame.obs)

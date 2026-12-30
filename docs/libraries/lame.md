# MP3 encoding (LAME)

**In plain words:** Turn recorded or generated sound into an MP3 file. New to Objeck? [Start here](../GETTING_STARTED.md).

Turn raw audio samples into MP3 data, to save recordings or generated sound in a small file. The library wraps the [LAME](https://lame.sourceforge.io/) encoder and has one call.

| | |
|---|---|
| `use` | `Game.SDL2.Aux` (the bundle's name; SDL2 is not needed) |
| Compile with | `-lib lame` |
| Needs | nothing on Windows and macOS; on Linux the LAME library (`tools/install_deps.sh`) |

The samples are **signed 16-bit, low byte first**. They do not say how fast to play them, or how many channels they hold, so you pass both:

```ruby
mp3 := Lame->PcmToMp3(pcm, sample_rate, channels);
```

| Parameter | What it takes |
|---|---|
| `pcm` | A `Byte[]` of samples. With two channels they alternate, left then right. Its length is a multiple of 2 (mono) or 4 (stereo) |
| `sample_rate` | Samples per second for each channel, 8000 to 192000. It has to be the rate of the audio: a wrong one plays at the wrong speed. Cloud speech services commonly return 24000 |
| `channels` | 1 for mono, 2 for stereo |

The result is `Nil` if `pcm` is `Nil`, empty or of a length that does not fit, if the rate or channel count is out of range, or if encoding fails. MP3 has no rate above 48000 Hz, so higher ones are resampled.

## Example

Make one second of a tone and save it as `tone.mp3`. The program is [`lame.obs`](../../programs/examples/libraries/lame.obs):

```ruby
# the MP3 encoder lives in this bundle, although it needs no SDL2
use Game.SDL2.Aux;

class LameExample {
  function : Main(args : String[]) ~ Nil {
    # 16-bit samples do not say how fast to play them, so the encoder is told:
    # 24000 a second, the rate cloud speech services commonly return
    rate := 24000;
    pcm := Tone(440.0, rate);

    # one channel
    mp3 := Lame->PcmToMp3(pcm, rate, 1);
    if(mp3 = Nil) {
      "encoding failed"->ErrorLine();
      # a script must not go on as if the file had been written
      Runtime->Exit(1);
    };

    # the bytes are a complete MP3 stream, ready to be written as they are
    if(System.IO.Filesystem.FileWriter->WriteFile("tone.mp3", mp3)) {
      smaller := mp3->Size() * 4 < pcm->Size();
      "wrote tone.mp3, under a quarter of the raw size: {$smaller}"->PrintLine();
    }
    else {
      "could not write tone.mp3"->ErrorLine();
      Runtime->Exit(1);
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
- `Lame->PcmToMp3` takes the samples, their rate and the channel count, and returns the MP3 bytes, or `Nil`.
- The result is a whole stream, so writing it to a file is all that is left to do.

## Convert a WAV file

A plain WAV file is a 44 byte header followed by the same kind of samples, and the header gives the channel count, the rate and the length of the samples:

```ruby
use Game.SDL2.Aux, System.IO.Filesystem;

class WavToMp3 {
  function : Main(args : String[]) ~ Nil {
    wav := FileReader->ReadBinaryFile("speech.wav");
    if(wav = Nil | wav->Size() < 44) {
      "could not read speech.wav"->ErrorLine();
      Runtime->Exit(1);
    };

    # this reads one layout only: a 16 byte "fmt " chunk that says 16-bit PCM,
    # with the "data" chunk straight after it
    if(<>(Named(wav, 0, "RIFF") & Named(wav, 8, "WAVE") & Named(wav, 12, "fmt ") & Named(wav, 36, "data")) |
        Number(wav, 16, 4) <> 16 | Number(wav, 20, 2) <> 1 | Number(wav, 34, 2) <> 16) {
      "speech.wav is not a plain 16-bit PCM WAV file"->ErrorLine();
      Runtime->Exit(1);
    };
    channels := Number(wav, 22, 2);
    rate := Number(wav, 24, 4);

    # take the length the data chunk declares: other chunks may follow the samples.
    # It has to fit both the file and the RIFF chunk, whose length is at 4, and that
    # chunk has to fit the file
    length := Number(wav, 40, 4);
    riff := Number(wav, 4, 4);
    if(length > wav->Size() - 44 | length > riff - 36 | riff > wav->Size() - 8) {
      "speech.wav is cut short, or its lengths do not agree"->ErrorLine();
      Runtime->Exit(1);
    };

    pcm := Byte->New[length];
    each(i : pcm) {
      pcm[i] := wav[i + 44];
    };

    mp3 := Lame->PcmToMp3(pcm, rate, channels);
    if(mp3 = Nil) {
      "encoding failed"->ErrorLine();
      Runtime->Exit(1);
    };
    if(FileWriter->WriteFile("speech.mp3", mp3)) {
      "wrote speech.mp3 from {$(pcm->Size())} bytes of samples, {$rate} Hz, {$channels} channel(s)"->PrintLine();
    }
    else {
      "could not write speech.mp3"->ErrorLine();
      Runtime->Exit(1);
    };
  }

  # whether the four letters of 'name' are at 'at'
  function : Named(bytes : Byte[], at : Int, name : String) ~ Bool {
    for(i := 0; i < 4; i += 1;) {
      if((bytes[at + i]->As(Int) and 255) <> name->Get(i)->As(Int)) {
        return false;
      };
    };
    return true;
  }

  # a number of the header, stored low byte first
  function : Number(bytes : Byte[], at : Int, size : Int) ~ Int {
    value := 0;
    for(i := size - 1; i >= 0; i -= 1;) {
      value := value * 256 + (bytes[at + i]->As(Int) and 255);
    };
    return value;
  }
}
```

With a two-second, 24000 Hz mono `speech.wav`:

```text
$ obc -src wav.obs -lib lame
$ obr wav.obe
wrote speech.mp3 from 96000 bytes of samples, 24000 Hz, 1 channel(s)
```

The program refuses a WAV file laid out another way, such as one with a `LIST` chunk before the samples, which some tools write.

## Main classes

| Class | What you do with it |
|---|---|
| `Lame` | `PcmToMp3` turns sample bytes, their rate and channel count into MP3 bytes |

## More

- [SDL2](sdl.md) plays the result
- [API reference: `Lame`](https://www.objeck.org/api/latest/game.sdl2.aux-lame.html)
- Source: [`lame.obs`](../../core/compiler/lib_src/lame.obs)

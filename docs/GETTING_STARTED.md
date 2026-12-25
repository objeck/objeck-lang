# Start here

This page takes you from nothing to your own running programs. You do not need to have used Objeck before. It
helps to know what a variable and a loop are.

Objeck is a programming language. You write your program in a text file that ends in `.obs`, and two programs
do the rest:

- `obc`, the **compiler**, reads your file and turns it into a `.obe` file the computer can run. If you made a
  mistake it says which line and column.
- `obr`, the **runner**, runs the `.obe` file.

If you only want to try the language, the [Playground](https://playground.objeck.org) runs it in your web
browser with nothing to install.

## 1. Install

Download the file for your computer from the
[latest release](https://github.com/objeck/objeck-lang/releases/latest). `<VERSION>` is the release number.

These pages describe v2026.12.1. If the latest release is older than that, a few things here will not work
yet: [probabilistic programs](libraries/probabilistic.md), for one, do not compile.

| Your computer | Download | Then |
|---|---|---|
| Windows | `objeck-windows-x64_<VERSION>.msi` (`arm64` for an ARM PC) | Double-click it |
| Mac with Apple silicon (M1 or later) | `objeck-macos-arm64_<VERSION>.pkg` | Double-click it |
| Ubuntu or Debian | `objeck-ubuntu24.04-x64_<VERSION>.deb` (`arm64` for ARM) | `sudo apt install ./` followed by the file name |
| Other Linux | `objeck-linux-x64_<VERSION>.tgz` | Unpack it, then run `source ./objeck-lang/env.sh` |

Now open a terminal, which is where you type commands. After an installer (`.msi`, `.pkg` or `.deb`) open a
**new** one, so it picks up the installation. With the `.tgz`, stay in the terminal where you ran `source`: the
setting lasts only in that terminal. To have it in every new one, add the `source` line, with the full path to
`env.sh`, to the end of `~/.bashrc`.

- **Windows:** open the Start menu and type `PowerShell`.
- **Mac:** open the Terminal app.
- **Linux:** open your terminal app.

Check that it worked by typing `obc` and pressing Enter. You should see a list of the compiler's options. If you
see a message that `obc` is not found, close the terminal, open a new one and try again (with the `.tgz`, run
the `source` line in it first).

## 2. Your first program

Make a folder for your programs. In it, create a file named `hello.obs` with any text editor:

```ruby
class Hello {
  function : Main(args : String[]) ~ Nil {
    "Hello World"->PrintLine();
  }
}
```

> **Windows and Notepad:** choose *Save as type: All files*, or you will get `hello.obs.txt`.

In the terminal, go to that folder (`cd` followed by the folder's path). Then compile, and run. Lines that start
with `$` show what to type. Type the part after the `$`; the other lines are what the computer prints back.

```text
$ obc hello
Compiled 1 class.
Linked 16 library classes.
Wrote target file: 'hello.obe'.
$ obr hello
Hello World
```

`obc hello` reads `hello.obs` and writes `hello.obe`. `obr hello` runs `hello.obe`. After you change the
program, compile it again before you run it.

What the program says:

| Code | Meaning |
|---|---|
| `class Hello { ... }` | A class groups code together. Every program has at least one. |
| `function : Main(args : String[]) ~ Nil` | `Main` is where the program starts. `~ Nil` means it gives nothing back. |
| `"Hello World"->PrintLine();` | Take the text and print it on its own line. `->` calls something on the value to its left. |
| `;` | Ends a statement. |

## 3. A program that does something

This is a guessing game. Save it as `guess.obs`.

```ruby
class Guess {
  function : Main(args : String[]) ~ Nil {
    # the number to find, from 1 to 100
    secret := Int->Random(1, 100);
    tries := 0;
    guess := 0;

    "I picked a number from 1 to 100."->PrintLine();
    while(guess <> secret) {
      "Your guess: "->Print();
      guess := System.IO.Console->ReadLine()->ToInt();
      tries += 1;

      if(guess < secret) {
        "Too low."->PrintLine();
      }
      else if(guess > secret) {
        "Too high."->PrintLine();
      };
    };
    "You got it in {$tries} tries."->PrintLine();
  }
}
```

```text
$ obc guess
$ obr guess
I picked a number from 1 to 100.
Your guess: 50
Too high.
Your guess: 25
Too high.
Your guess: 12
You got it in 3 tries.
```

Your game will go differently, because the number is random.

New things here:

- `#` starts a comment, a note for people that the compiler ignores.
- `:=` makes a variable or gives it a new value. `=` compares two values, and `<>` means "not equal".
- `while` repeats a block; `if` and `else` choose one.
- `ReadLine` waits for you to type a line, and `ToInt` turns that text into a number.
- `{$tries}` inside quotes puts the value of `tries` into the text.

## 4. Use a library

A **library** is code someone has already written for you. Objeck comes with many: reading data, talking to web
sites, drawing games, calling AI models. This program reads JSON, a common way of writing data as text. Save it
as `scores.obs`:

```ruby
use Data.JSON;

class Scores {
  function : Main(args : String[]) ~ Nil {
    text := "{\"name\": \"Ada\", \"score\": 95}";
    player := JsonParser->TextToElement(text);
    if(player <> Nil) {
      name := player->Get("name")->GetString();
      score := player->Get("score")->GetInt();
      "{$name} scored {$score}"->PrintLine();
    };
  }
}
```

A library needs two things:

1. `use Data.JSON;` at the top of the file, so you can use its names.
2. `-lib json` when you compile, so the compiler adds its code.

```text
$ obc -src scores.obs -lib json
$ obr scores
Ada scored 95
```

`-src` names your file and `-lib` names the libraries. Some libraries are built on others, and you have to list
those too. Every [library page](libraries/README.md) gives the exact list to copy.

## When something goes wrong

The compiler's messages start with the file, then the line and column, like `scores.obs:(9,38)`. Fix the first
one first: later ones are often caused by it.

Forget `-lib json` and it tells you what to add:

```text
$ obc scores
scores.obs:(1,1): Bundle name 'Data.JSON' not defined in program or linked libraries
	Add it with '-lib json' (or to "libs" in build.json)
```

A "bundle" is the named group of code that `use` asks for. Other common causes of errors:

- A misspelled name: Objeck cares about capital letters, so `printline` is not `PrintLine`.
- A missing `}` or `"`.
- Running `obr` before compiling again, so you run the old program.

## Where next

| If you want to | Go to |
|---|---|
| Learn more of the language | [Language features](FEATURES.md), with an example for each |
| See short programs that each do one thing | [Guide examples](../programs/examples/guides/README.md) |
| Make a game | [2D games with SDL](libraries/sdl.md) |
| Draw charts | [Plotting](libraries/plot.md) |
| Use AI on your own computer, with no account | [Ollama](libraries/ollama.md) |
| Ask a question | [Discussions](https://github.com/objeck/objeck-lang/discussions) |

## Words you will see

| Word | What it means |
|---|---|
| API | The set of calls a library or web service offers you |
| API key | A password that lets your program use a paid online service. Keep it out of your code and never share it. |
| Server, client | A server waits for requests and answers them; a client sends them |
| HTTP, HTTPS | How web browsers and web services talk; HTTPS is the encrypted form |
| JSON, XML, CSV | Ways of writing data as text |
| Model | A file or service that has learned from examples, such as a chat model |
| Token | A piece of a word; language models read and write tokens |
| Embedding | A list of numbers that stands for a text, so similar texts get similar numbers |
| Thread | A part of a program that runs at the same time as other parts |

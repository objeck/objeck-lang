# Example programs

More than 400 programs, from one-screen language examples to games: about 250 in this folder and the rest in the folders below it. Each file is a program you can compile and run.

## Run one

```text
obc -src hello.obs
obr hello.obe
```

When the `-lib` column names libraries, pass them to `obc`:

```text
obc -src cube.obs -lib sdl2,sdl_game,json
obr cube.obe
```

Run from this folder so that programs find their data files. Every program listed below compiles with this release; most were not run to write this list, so descriptions come from reading the source.

## Folders

| Folder | What is in it |
|---|---|
| [`guides/`](guides/) | commented getting-started programs, one topic each |
| [`libraries/`](libraries/) | one short program per library, matching the pages in `docs/libraries` |
| [`ml/`](ml/) | machine learning studies: classifiers, image networks, forecasting, plots |
| [`agent_ui/`](agent_ui/) | an OpenGL window that shows an AI agent at work |
| [`checkers/`](checkers/) | checkers with a learning computer player |
| [`draughts/`](draughts/) | 10x10 draughts in 3D |
| [`let_cord/`](let_cord/) | a tennis game |
| [`lifter_one/`](lifter_one/) | a helicopter rescue game |
| [`tamagotchi/`](tamagotchi/) | a virtual pet (SDL2) |
| [`misc/`](misc/) | JSON and XML sample data |

## Index

[Start here](#start-here), [Language features](#language-features), [Text and strings](#text-and-strings), [Numbers and math](#numbers-and-math), [Sorting, searching and data structures](#sorting-searching-and-data-structures), [Puzzles and classic algorithms](#puzzles-and-classic-algorithms), [Ciphers and encoding](#ciphers-and-encoding), [Files, CSV, JSON and XML](#files-csv-json-and-xml), [Web and networking](#web-and-networking), [Concurrency](#concurrency), [Console games](#console-games), [2D graphics (SDL2)](#2d-graphics-sdl2), [3D graphics (OpenGL)](#3d-graphics-opengl), [AI, agents and telemetry](#ai-agents-and-telemetry)

## Start here

Also see [`guides/`](guides/), the commented getting-started programs, and [`libraries/`](libraries/), one short program per library.

| Program | What it does | `-lib` |
|---|---|---|
| [`hello`](hello.obs) | Print greetings in three scripts. |  |
| [`hello_ext`](hello_ext.obs) | Read a line from the keyboard, then inspect and test the string. |  |
| [`args`](args.obs) | Print the command line arguments. |  |
| [`basic`](basic.obs) | Compile a method to machine code with `native`. |  |
| [`class`](class.obs) | A class with a field and its getter and setter. |  |
| [`array`](array.obs) | Create an array and add its elements. |  |

## Language features

| Program | What it does | `-lib` |
|---|---|---|
| [`anonymous_class`](anonymous_class.obs) | Implement an interface inline, without naming the class. |  |
| [`callback`](callback.obs) | Pass a method to a collection to run on each value. |  |
| [`custom_compare`](custom_compare.obs) | Sort your own objects with `Compare`. |  |
| [`delegate`](delegate.obs) | The delegate pattern: forward a call to another object when one is set. |  |
| [`dispatch`](dispatch.obs) | Call the right override through a base class reference. |  |
| [`dparam`](dparam.obs) | Default parameter values. |  |
| [`each`](each.obs) | `each` over arrays and collections. |  |
| [`for`](for.obs) | A `for` loop. |  |
| [`loop`](loop.obs) | A `while` loop that stops on a condition. |  |
| [`std_in2out`](std_in2out.obs) | Copy typed lines back until a blank line or the end of input. |  |
| [`continue`](continue.obs) | Skip to the next pass of a loop. |  |
| [`input_loop`](input_loop.obs) | Read a file line by line (needs `in.txt`). |  |
| [`int`](int.obs) | Integer arithmetic on two numbers typed at the keyboard. |  |
| [`logic`](logic.obs) | The boolean operators on values typed at the keyboard. |  |
| [`bitwise`](bitwise.obs) | The bit operators on two numbers typed at the keyboard. |  |
| [`inf`](inf.obs) | Interfaces, enums and a class hierarchy of vehicles. |  |
| [`intro`](intro.obs) | Introspection: list a class and its methods at run time. |  |
| [`iter`](iter.obs) | Walk strings and collections with loops. |  |
| [`leaving`](leaving.obs) | `leaving` blocks, which run however a method ends. Optional file argument. |  |
| [`parent`](parent.obs) | Calling the parent constructor and reaching inherited fields. |  |
| [`generics_advanced`](generics_advanced.obs) | Generic type bounds and variance. |  |
| [`func`](func.obs) | Functions as values: compose two of them. |  |
| [`man_or_boy`](man_or_boy.obs) | Knuth's test of closures and recursion. |  |
| [`mutual_recursion`](mutual_recursion.obs) | Two functions that call each other (Hofstadter F and M). |  |
| [`sim_func`](sim_func.obs) | `Map` a function over a collection. |  |
| [`reducer`](reducer.obs) | `Reduce` a collection to a sum, a product and a string. |  |
| [`filter`](filter.obs) | Keep the even values of a collection. |  |
| [`unicode_vars`](unicode_vars.obs) | A variable with a non-ASCII name. |  |
| [`poly`](poly.obs) | Polymorphism with `Point` and `Circle`. |  |
| [`serial`](serial.obs) | A parent and child class that print their fields. |  |

## Text and strings

| Program | What it does | `-lib` |
|---|---|---|
| [`abbre`](abbre.obs) | Shortest abbreviation length that keeps day names distinct (file argument). |  |
| [`abc_cor`](abc_cor.obs) | Find words with equal counts of a, b and c. |  |
| [`abc_words`](abc_words.obs) | Words of a dictionary whose a, b, c appear in order (needs `unixdict.txt`). |  |
| [`brackets`](brackets.obs) | Check that brackets are balanced. |  |
| [`chars`](chars.obs) | Convert between characters and their codes. |  |
| [`concat`](concat.obs) | Append to a string. |  |
| [`count_letters`](count_letters.obs) | Count each letter in a file (needs `filename.txt`). |  |
| [`eertree`](eertree.obs) | Find palindromic substrings with a palindromic tree. |  |
| [`find_ext`](find_ext.obs) | Get the extension of a file name. | `regex` |
| [`jaro_distance`](jaro_distance.obs) | Jaro similarity of two strings. |  |
| [`jewels_stones`](jewels_stones.obs) | Count the characters of one string that occur in another. |  |
| [`levenshtein`](levenshtein.obs) | Edit distance between two words. |  |
| [`mad_lib`](mad_lib.obs) | Fill in the blanks of a story from the keyboard. | `regex` |
| [`matching`](matching.obs) | `StartsWith`, `EndsWith` and `Find`. |  |
| [`palindrome`](palindrome.obs) | Test for palindromes. |  |
| [`pangram`](pangram.obs) | Test whether a sentence uses every letter. |  |
| [`parser`](parser.obs) | Tokenize a source file (file argument). |  |
| [`quib`](quib.obs) | Join a list as English: "ABC, DEF and G". |  |
| [`repeat`](repeat.obs) | Repeat a string or a call. |  |
| [`repstring`](repstring.obs) | Find strings made of one repeated part. |  |
| [`reverse`](reverse.obs) | Reverse the order of words in each line. |  |
| [`replace_globally`](replace_globally.obs) | Replace text in several files. **Rewrites `text1.txt` and `text2.txt`.** |  |
| [`run_length`](run_length.obs) | Run-length encode and decode. | `regex` |
| [`soundex`](soundex.obs) | Soundex codes for names. |  |
| [`ascii_table`](ascii_table.obs) | Print the ASCII table. |  |
| [`fib_word`](fib_word.obs) | Fibonacci words and their entropy. |  |
| [`strip_chars`](strip_chars.obs) | Remove a set of characters from a string. |  |
| [`strip_comment`](strip_comment.obs) | Cut a line at its comment marker. |  |
| [`strip_comments`](strip_comments.obs) | Remove block comments from text. |  |
| [`substr`](substr.obs) | Take substrings. |  |
| [`the`](the.obs) | Find long words containing "the" (file argument). |  |
| [`top_tail`](top_tail.obs) | Drop the first and last characters of a string. |  |
| [`regex`](regex.obs) | Match, find and replace with regular expressions. | `regex` |
| [`uri_text`](uri_text.obs) | Find the URIs in a piece of text. | `regex` |

## Numbers and math

| Program | What it does | `-lib` |
|---|---|---|
| [`accum`](accum.obs) | An accumulator built with a closure. |  |
| [`angle_bearings`](angle_bearings.obs) | Difference between two compass bearings. |  |
| [`anti_primes`](anti_primes.obs) | The first 20 highly composite numbers. |  |
| [`attractive_nums`](attractive_nums.obs) | Numbers whose count of prime factors is prime. |  |
| [`avg_mode`](avg_mode.obs) | The mode of a set of values. |  |
| [`babbage`](babbage.obs) | The smallest number whose square ends in 269696. |  |
| [`beer`](beer.obs) | 99 bottles of beer. |  |
| [`cantor`](cantor.obs) | Draw the Cantor set in text. |  |
| [`carpet`](carpet.obs) | Draw the Sierpinski carpet in text. |  |
| [`cast_nines`](cast_nines.obs) | Casting out nines. |  |
| [`chess960`](chess960.obs) | Generate a Chess960 starting position. |  |
| [`cholesky_decomposition`](cholesky_decomposition.obs) | Cholesky decomposition of a matrix. |  |
| [`compass`](compass.obs) | Name the 32 points of the compass. |  |
| [`dot`](dot.obs) | Dot product of two vectors. |  |
| [`ethiopian_mul`](ethiopian_mul.obs) | Ethiopian (halve and double) multiplication. |  |
| [`euler_method`](euler_method.obs) | Euler's method applied to Newton's law of cooling. |  |
| [`evol`](evol.obs) | Evolve a random string into a target sentence. |  |
| [`expo`](expo.obs) | Integer powers. |  |
| [`fact`](fact.obs) | Factorial. |  |
| [`factor_counting`](factor_counting.obs) | Count in prime factors. |  |
| [`factors`](factors.obs) | All factors of a number you type. |  |
| [`gcd`](gcd.obs) | Greatest common divisor of two numbers you type. |  |
| [`geometric_mean`](geometric_mean.obs) | Geometric mean. |  |
| [`hailstone`](hailstone.obs) | Collatz sequences and the longest one. |  |
| [`happynums`](happynums.obs) | The first 8 happy numbers. |  |
| [`harshad`](harshad.obs) | Harshad (Niven) numbers. |  |
| [`haversine`](haversine.obs) | Great-circle distance between two places. |  |
| [`hofcon`](hofcon.obs) | The Hofstadter-Conway sequence. |  |
| [`horizontal_sundial`](horizontal_sundial.obs) | Hour lines of a sundial for a location you type. |  |
| [`horner`](horner.obs) | Evaluate a polynomial by Horner's rule. |  |
| [`identity_matrix`](identity_matrix.obs) | Print identity matrices. |  |
| [`iter_sqr`](iter_sqr.obs) | Count numbers whose digit-square chain reaches 89. |  |
| [`jensen`](jensen.obs) | Jensen's device: a sum that evaluates its term each pass. |  |
| [`lcm`](lcm.obs) | Least common multiple. |  |
| [`leap`](leap.obs) | Leap years. |  |
| [`matrix_mul`](matrix_mul.obs) | Multiply matrices with `System.ML.Matrix2D`. | `ml,csv` |
| [`med`](med.obs) | Median of a list. |  |
| [`mov_avg`](mov_avg.obs) | Simple moving average. |  |
| [`multifact`](multifact.obs) | Multifactorials. |  |
| [`nth`](nth.obs) | Ordinals: 1st, 2nd, 3rd. |  |
| [`nth_root`](nth_root.obs) | nth root by iteration. |  |
| [`num_names`](num_names.obs) | Spell numbers in English words. |  |
| [`odd_square`](odd_square.obs) | Odd squares between 100 and 1000. |  |
| [`pas_tri`](pas_tri.obs) | Pascal's triangle. |  |
| [`perfect`](perfect.obs) | Perfect numbers. |  |
| [`price_fraction`](price_fraction.obs) | Round prices by a lookup table. |  |
| [`primes`](primes.obs) | The AKS primality test. |  |
| [`pythag_means`](pythag_means.obs) | Arithmetic, geometric and harmonic means. |  |
| [`random`](random.obs) | Normally distributed random numbers. |  |
| [`range`](range.obs) | Map a value from one range to another. |  |
| [`range_extraction`](range_extraction.obs) | Write a list of integers as ranges. |  |
| [`recaman_sequence`](recaman_sequence.obs) | The Recaman sequence. |  |
| [`roman`](roman.obs) | Arabic numbers to Roman numerals. |  |
| [`root_mean`](root_mean.obs) | Root mean square. |  |
| [`roots`](roots.obs) | Find the roots of a polynomial numerically. |  |
| [`runge_kutta_method`](runge_kutta_method.obs) | Solve a differential equation by Runge-Kutta. |  |
| [`semi_prime`](semi_prime.obs) | Semiprimes. |  |
| [`series`](series.obs) | Sum a series between limits you type. |  |
| [`smith`](smith.obs) | Smith numbers. |  |
| [`spectralnorm`](spectralnorm.obs) | The spectral-norm benchmark (threads). |  |
| [`sqrsum`](sqrsum.obs) | Sum of squares. |  |
| [`std`](std.obs) | Running standard deviation. |  |
| [`sum_digits`](sum_digits.obs) | Sum the digits of a number. |  |
| [`super_perm`](super_perm.obs) | Superpermutations. |  |
| [`temp`](temp.obs) | Convert a temperature in Kelvin. |  |
| [`vector`](vector.obs) | 2D vector arithmetic. |  |
| [`vector_products`](vector_products.obs) | Dot, cross and triple products. |  |
| [`vander`](vander.obs) | Add two numbers typed on one line. |  |

## Sorting, searching and data structures

| Program | What it does | `-lib` |
|---|---|---|
| [`bin`](bin.obs) | Binary search. |  |
| [`cocktail_sort`](cocktail_sort.obs) | Cocktail shaker sort. |  |
| [`comb`](comb.obs) | Comb sort. |  |
| [`comp_sort`](comp_sort.obs) | Sort entries by a chosen field. |  |
| [`counting_sort`](counting_sort.obs) | Counting sort. |  |
| [`cycle_sort`](cycle_sort.obs) | Cycle sort, counting writes. |  |
| [`insert_sort`](insert_sort.obs) | Insertion sort. |  |
| [`quick_sort`](quick_sort.obs) | Quicksort. |  |
| [`shell`](shell.obs) | Shell sort. |  |
| [`shell_sort`](shell_sort.obs) | Another cocktail shaker sort (the file name notwithstanding). |  |
| [`stooge`](stooge.obs) | Stooge sort. |  |
| [`heap`](heap.obs) | Heap sort. |  |
| [`sleep_sort`](sleep_sort.obs) | Sort by sleeping one thread per value. |  |
| [`search`](search.obs) | Find a value in a list. |  |
| [`queue`](queue.obs) | A queue built from linked nodes. |  |
| [`double_list`](double_list.obs) | Walk a list forwards and backwards. |  |
| [`hash`](hash.obs) | Store and read values in a `Hash`. |  |
| [`array_concat`](array_concat.obs) | Join two arrays. |  |
| [`two_dim_array`](two_dim_array.obs) | Make and read a two-dimensional array. |  |
| [`mul_array`](mul_array.obs) | Walk several arrays by one index. |  |
| [`prod_array`](prod_array.obs) | Sum and product of an array. |  |
| [`traversal`](traversal.obs) | Tree traversals: pre, in, post and level order. |  |
| [`vlist`](vlist.obs) | The VList data structure. |  |

## Puzzles and classic algorithms

| Program | What it does | `-lib` |
|---|---|---|
| [`damm_algo`](damm_algo.obs) | Damm check digit. |  |
| [`cc_num`](cc_num.obs) | Luhn test for card numbers. |  |
| [`cusip`](cusip.obs) | CUSIP check digit. |  |
| [`digital_filter`](digital_filter.obs) | Apply a digital filter to a signal. |  |
| [`door`](door.obs) | The 100 doors puzzle. |  |
| [`freecell`](freecell.obs) | Deal numbered FreeCell games. |  |
| [`game24`](game24.obs) | Make 24 from four digits you are given (interactive). | `ml,csv` |
| [`hanoi`](hanoi.obs) | Towers of Hanoi. |  |
| [`josephus`](josephus.obs) | The Josephus problem. |  |
| [`ludic`](ludic.obs) | Ludic numbers. |  |
| [`lwz`](lwz.obs) | LZW compression and decompression. |  |
| [`nqueen`](nqueen.obs) | Every solution of the N queens puzzle. |  |
| [`transpose`](transpose.obs) | Transpose a matrix. |  |
| [`row_echelon`](row_echelon.obs) | Reduced row echelon form. |  |
| [`rpn_calc`](rpn_calc.obs) | A reverse Polish calculator. |  |

## Ciphers and encoding

| Program | What it does | `-lib` |
|---|---|---|
| [`base64`](base64.obs) | Base64 encode and decode, written in Objeck. |  |
| [`caesar`](caesar.obs) | Caesar cipher. |  |
| [`chao_cipher`](chao_cipher.obs) | Chaocipher. |  |
| [`cipher`](cipher.obs) | Vigenere cipher. |  |
| [`encrypt`](encrypt.obs) | AES-256 encryption round trip. | `cipher` |
| [`sha_hash`](sha_hash.obs) | SHA-1 digest of a string. | `cipher` |
| [`url_encode_decode`](url_encode_decode.obs) | Percent-encode and decode a URL. | `net,cipher` |

## Files, CSV, JSON and XML

Sample data is in [`misc/json/`](misc/json/) and [`misc/xml/`](misc/xml/).

| Program | What it does | `-lib` |
|---|---|---|
| [`file`](file.obs) | Check a file and copy it (needs `in.txt` and `input.txt`). |  |
| [`dir_walker`](dir_walker.obs) | List files under a folder whose names match a pattern (two arguments). | `regex` |
| [`duplicate`](duplicate.obs) | Find duplicate files by size and MD5 (folder and minimum size). | `cipher` |
| [`date`](date.obs) | Read today's date. |  |
| [`notes`](notes.obs) | Append a dated note to `NOTES.TXT`, or print the file. |  |
| [`create_html`](create_html.obs) | Build an HTML table. |  |
| [`cs-156`](cs-156.obs) | Find flight routes from a file of flights (file argument, airports typed in). |  |
| [`csv_data`](csv_data.obs) | Add a column of row sums to a CSV file (writes `new-csv.csv`). | `csv` |
| [`csv_html`](csv_html.obs) | Turn a CSV file into an HTML table (file argument). | `csv` |
| [`elections`](elections.obs) | Query election results in a CSV file (file argument). | `csv` |
| [`fasta`](fasta.obs) | Read FASTA-format sequences (file argument). | `misc,net,cipher,json` |
| [`json_create`](json_create.obs) | Build a JSON document. | `json` |
| [`json_parser`](json_parser.obs) | Parse a JSON string. | `json` |
| [`json_file`](json_file.obs) | Pull fields out of a JSON file (file argument; try `misc/json/in_3.json`). | `json` |
| [`xml_file`](xml_file.obs) | Total the calories in a food XML file (file argument; try `misc/xml/food.xml`). | `xml` |
| [`xml_in`](xml_in.obs) | Read attributes from XML text. | `xml` |
| [`xml_list`](xml_list.obs) | Collect names from an XML list. | `xml` |
| [`xml_out`](xml_out.obs) | Build an XML document. | `xml` |
| [`xml_path`](xml_path.obs) | Select nodes with XPath. | `xml` |

## Web and networking

Programs that call outside sites need the network, and a site may no longer answer.

| Program | What it does | `-lib` |
|---|---|---|
| [`http`](http.obs) | HTTP requests with cookies (calls httpbin.org). | `net,cipher` |
| [`https`](https.obs) | Fetch a page over HTTPS. | `net,cipher` |
| [`url`](url.obs) | Take URLs apart with `Web.HTTP.Url`. | `net,cipher` |
| [`regex_http`](regex_http.obs) | Extract the links from a web page. | `net,cipher,regex` |
| [`scrape`](scrape.obs) | Scrape a time page (the US Naval Observatory page it names may be gone). | `net,cipher` |
| [`soap_http`](soap_http.obs) | Call a SOAP web service. | `net,cipher,xml` |
| [`json_web`](json_web.obs) | Read a JSON web API. | `json,net,cipher` |
| [`brewery`](brewery.obs) | List breweries from a public JSON API. | `net,cipher,json` |
| [`anagrams`](anagrams.obs) | Download a word list and find the largest anagram sets. | `net,cipher` |
| [`i_b4_e`](i_b4_e.obs) | Test the "i before e" rule against a downloaded word list. | `net,cipher` |
| [`bare_tags`](bare_tags.obs) | Find untagged code blocks on Rosetta Code pages. | `net,cipher,regex` |
| [`rosetta_count`](rosetta_count.obs) | Count solutions for each Rosetta Code task. | `net,cipher,json` |
| [`rosetta_rank`](rosetta_rank.obs) | Rank Rosetta Code languages. | `net,cipher,regex,xml` |
| [`unimpl_tasks`](unimpl_tasks.obs) | List Rosetta Code tasks a language has not solved (language and output file). | `net,cipher,json` |
| [`sock`](sock.obs) | A minimal TCP client (localhost). |  |
| [`server`](server.obs) | A threaded TCP server on port 4660; type `quit` to disconnect. |  |
| [`chat_server`](chat_server.obs) | A multi-user TCP chat server on port 4661. |  |
| [`http_server`](http_server.obs) | The smallest web server: one fixed page on port 8080. |  |
| [`url_shortener`](url_shortener.obs) | A URL shortener on `Web.HTTP.Server` (port argument). | `json,net_server,net,cipher` |
| [`site_server`](site_server.obs) | Serve a folder as a static web site (folder, port, address). | `net,net_server,gen_collect,json,cipher` |

## Concurrency

| Program | What it does | `-lib` |
|---|---|---|
| [`concur`](concur.obs) | Three threads printing at once. |  |
| [`thread`](thread.obs) | Threads that share data. |  |

## Console games

Each reads from the keyboard.

| Program | What it does | `-lib` |
|---|---|---|
| [`2d`](2d.obs) | Read two dimensions and fill a grid. |  |
| [`guess`](guess.obs) | Guess a number. |  |
| [`guess_fb`](guess_fb.obs) | Guess a number, told "high" or "low". |  |
| [`pig`](pig.obs) | The dice game Pig. |  |
| [`twentyone`](twentyone.obs) | The game of 21 against the computer. |  |
| [`tic_tac_toe`](tic_tac_toe.obs) | Tic-tac-toe against a minimax player. |  |

## 2D graphics (SDL2)

These open a window. See the [SDL2 page](../../docs/libraries/sdl.md); [`boing_ball.md`](boing_ball.md) describes the two Boing Ball programs.

| Program | What it does | `-lib` |
|---|---|---|
| [`draw_pixel`](draw_pixel.obs) | Draw circles pixel by pixel. | `sdl2,sdl_game,json` |
| [`draw_pixel_2`](draw_pixel_2.obs) | Draw single pixels. | `sdl2,sdl_game,json` |
| [`vib_recs`](vib_recs.obs) | Vibrating rectangles. | `sdl2,sdl_game,json` |
| [`sierp_tri`](sierp_tri.obs) | Sierpinski triangle. | `sdl2,sdl_game,json` |
| [`sun_fract`](sun_fract.obs) | A sunflower fractal. | `sdl2,sdl_game,json` |
| [`cube`](cube.obs) | A rotating wireframe cube. | `sdl2,sdl_game,json` |
| [`boing_ball`](boing_ball.obs) | The Amiga Boing Ball, with sound and live GC statistics. | `sdl2,sdl_game,json,gen_collect` |
| [`boing_ball_mt`](boing_ball_mt.obs) | Boing Ball with worker threads you add from the keyboard. | `sdl2,sdl_game,json,concurrent,gen_collect` |
| [`space_shooter`](space_shooter.obs) | Starfield Defender, an arcade shooter. | `sdl2,sdl_game,json,gen_collect` |
| [`tamagotchi`](tamagotchi/tamagotchi.obs) | A virtual pet with animated faces and sound (run from `tamagotchi/`). | `sdl2,sdl_game,json` |

## 3D graphics (OpenGL)

These need an OpenGL 3.3 driver; see [docs/opengl.md](../../docs/opengl.md). `run_gl.sh` / `run_gl.cmd` build and run one by name, `play_arena.cmd` builds and plays Rift Arena.

| Program | What it does | `-lib` |
|---|---|---|
| [`gl_clear`](gl_clear.obs) | The minimum: a window filled with one colour. | `sdl2,sdl_gl` |
| [`cube_gl`](cube_gl.obs) | A textured spinning cube. | `sdl2,sdl_gl` |
| [`gl_boing`](gl_boing.obs) | The Boing Ball in 3D. | `sdl2,sdl_gl` |
| [`gl_model`](gl_model.obs) | Load the model in `gl_crystal.obj`. | `sdl2,sdl_gl` |
| [`gl_walkthrough`](gl_walkthrough.obs) | Walk around a room, with collision. | `sdl2,sdl_gl` |
| [`gl_fps`](gl_fps.obs) | A first-person shooting gallery. | `sdl2,sdl_gl` |
| [`gl_arena`](gl_arena.obs) | Rift Arena, a wave-survival shooter. | `sdl2,sdl_gl` |
| [`gl_lantern`](gl_lantern.obs) | Lantern: find four relics in the dark before the lamp dies. | `sdl2,sdl_gl` |

## AI, agents and telemetry

The demos run offline unless the note says otherwise.

| Program | What it does | `-lib` |
|---|---|---|
| [`agent_demo`](agent_demo.obs) | Give a model Objeck functions as tools; scripted fake model by default. | `agent,ai_api,llm_util,regex,net,json,cipher,misc` |
| [`actor_supervision_demo`](actor_supervision_demo.obs) | Actors under a supervisor that restarts a failed one. | `gen_collect,concurrent,actor` |
| [`mcp_server_demo`](mcp_server_demo.obs) | An MCP server (calculator, file reading) for Claude and other clients. | `gen_collect,json,net,net_server,cipher,misc,mcp` |
| [`mcp_canvas`](mcp_canvas.obs) | Two agents paint one canvas over MCP; `--demo` needs no key, live mode needs API keys ([notes](mcp_canvas.md)). | `gen_collect,json,net,net_server,cipher,misc,mcp,ai_api,llm_util,regex,openai,sdl2` |
| [`rag_demo`](rag_demo.obs) | Retrieval-augmented generation with a stand-in model. | `rag,ml_vector,@ai_api` |
| [`telemetry_demo`](telemetry_demo.obs) | Time and compare two implementations of one job. | `telemetry,gen_collect,json` |
| [`telemetry_onnx`](telemetry_onnx.obs) | Profile an ONNX model by device and batch size (needs a model file). | `onnx,models,opencv,cipher,json,gen_collect,telemetry` |

## Other files here

| File | What it is for |
|---|---|
| `run_gl.sh`, `run_gl.cmd` | build and run an OpenGL example against a release build of this repository |
| `play_arena.cmd` | build and play `gl_arena` or another graphics example (Windows) |
| `run_mcp_canvas.cmd` | build and run `mcp_canvas` (Windows) |
| `games.txt` | the games copied into release packages |
| `gl_crystal.obj` | the model `gl_model` loads |
| `boing_ball.md`, `mcp_canvas.md` | notes on those programs |

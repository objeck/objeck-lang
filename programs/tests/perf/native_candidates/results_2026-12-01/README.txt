Raw nc_run.py output, Ubuntu box (32 threads, idle: load 0.3-1.4), master 544f83322 (2026.12.0 bump),
obr/obc from the default Makefile.amd64 build, median of 11 paired (full, fixed) runs, ns per element.
Columns: median, min, max over the 11 pairs, spread = (max-min)/median, then n,repetitions.

res_strings.txt  coll_bench rows. Only the rows through "count" are used by the doc. Two caveats:
                 (1) rows that do ONE call per repetition at small n (the *_64 rows) are invalid: the
                 test-name dispatch chain in Main costs about 7 us per repetition; see res_looped.txt.
                 (2) the rows after "count" (trim .. intref_compare) are the first nc_bench version,
                 which evaluated string literals inside the timed loop (startswith, contains_hay,
                 to_float): superseded by res_nc.txt.
res_nc.txt       nc_bench2: needles hoisted out of the loops. Used by the doc.
res_looped.txt   nc_bench2/3: n calls per repetition, so dispatch is amortised. Used by the doc.
res_coll.txt     collections, sort, csv, base64, regex (nc_bench v1: no literal in those loops).
res_docs.txt     whole-file JSON / XML parse and serialize of the 5 MB documents, ns per parse.
                 The ser rows have 13-30% spread (1-2 iterations per run).
res_alloc.txt    allocation floors (nc_bench3).

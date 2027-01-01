"""Which libraries does a program need, and may the playground supply them?

Users should not have to know that `use Data.JSON;` means `-lib json`, or that
`use Query.Structured;` also needs csv, xml, regex, json, misc, net and cipher
linked. This module works that out from the source.

Source of truth
---------------
`libmap_data.json` is generated (tools/gen_libmap.py) from

  * the `bundle X { ... }` declarations in core/compiler/lib_src/*.obs, which say
    which library provides which bundle and public class, and
  * the `-lib` list each library is built with in core/compiler/build_libs.sh,
    which is its dependency list. obc loads exactly the libraries it is given and
    does not chase a library's own dependencies ("Unable to resolve external
    library class: 'Data.CSV.CsvTable'. Add it with '-lib csv'"), so the playground
    links the whole closure.

The *policy* (what the sandbox permits) lives in app.config and in the tables at
the bottom of this file. Nothing here hard-codes a bundle name.

Libraries come in four kinds:

  default     lang and gen_collect: the compiler always supplies them
  allowed     a program may use them (config.allowed_libs)
  dependency  linked only because an allowed library needs them (config.dependency_libs:
              `net` and `ai_api`); referring to their bundles directly is refused
  blocked     refused with an explanation (config.blocked_libs, or anything unlisted)
"""

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from app.config import settings
from app.services.source_scan import Scanned, interpolations, scan

_DATA = json.loads((Path(__file__).parent / "libmap_data.json").read_text(encoding="utf-8"))

DEFAULT_LIBS: tuple[str, ...] = tuple(_DATA["default_libs"])
LIB_DEPS: dict[str, tuple[str, ...]] = {n: tuple(v["deps"]) for n, v in _DATA["libs"].items()}

# bundle -> libraries that declare it (System.Time is in lang AND misc;
# Web.HTTP is in net, net_h2 and net_quic)
BUNDLE_PROVIDERS: dict[str, list[str]] = {}
# bundle -> {library: class names it contributes}
BUNDLE_CLASSES: dict[str, dict[str, frozenset[str]]] = {}
# class name -> [(bundle, library)]
CLASS_INDEX: dict[str, list[tuple[str, str]]] = {}

for _lib, _info in _DATA["libs"].items():
    for _bundle, _classes in _info["bundles"].items():
        BUNDLE_PROVIDERS.setdefault(_bundle, []).append(_lib)
        BUNDLE_CLASSES.setdefault(_bundle, {})[_lib] = frozenset(_classes)
        for _cls in _classes:
            CLASS_INDEX.setdefault(_cls, []).append((_bundle, _lib))

# Bundles that live inside lang.obl, so no -lib can withhold them. The sandbox
# refuses them by name instead.
LANG_BLOCKED_BUNDLES: dict[str, str] = {
    "System.IO.Filesystem": "it reads and writes files",
    "System.IO.Net": "the sandbox has no network access",
    "System.API": "it loads native libraries",
}

# Why each blocked library is refused. Shown to the user, so write for them.
_BLOCK_REASONS: dict[str, str] = {}
for _libs, _reason in (
    (("net", "net_h2", "net_quic", "net_server", "web_server", "json_rpc", "rss",
      "query_server", "ai_hub"), "the sandbox has no network access"),
    (("openai", "gemini", "ollama", "agent", "ai_api", "actor_agents", "rag_adapters", "inference"), "it needs network access to a hosted model"),
    (("mcp",), "it serves and calls other programs over the network"),
    (("models", "onnx", "opencv", "query_vision", "query_vision_local"), "it needs model files and native vision libraries"),
    (("local_models", "ai_api_local"), "it needs a model file and the ONNX runtime"),
    (("ml_cnn",), "it reads image files through OpenCV and trains on many threads"),
    (("ml_clip",), "it reads image files through OpenCV and needs a CLIP model file and the ONNX runtime"),
    (("odbc", "query_odbc"), "it needs a database driver and network access"),
    (("sdl2", "sdl_game", "sdl_gl", "plot_sdl", "lame"), "it needs a display or audio device"),
    (("json_stream",), "it streams from files"),
    (("telemetry",), "it starts the nvidia-smi program and reads the host's resource counters"),
):
    for _l in _libs:
        _BLOCK_REASONS[_l] = _reason


def canonical_lib(name: str) -> str:
    """The name obc knows a library by: no `.obl`, `collect` is `gen_collect`."""
    name = name.strip().lower()
    if name.endswith(".obl"):
        name = name[:-4]
    return {"collect": "gen_collect"}.get(name, name)


def lib_status(lib: str) -> str:
    """default | allowed | dependency | blocked."""
    if lib in DEFAULT_LIBS:
        return "default"
    if lib in settings.blocked_libs:
        return "blocked"
    if lib in settings.allowed_libs:
        return "allowed"
    if lib in settings.dependency_libs:
        return "dependency"
    return "blocked"


def block_reason(lib: str) -> str:
    return _BLOCK_REASONS.get(lib, "it is not part of the playground")


def link_order(libs: list[str]) -> list[str]:
    """`libs` plus everything they depend on, dependencies first, defaults dropped."""
    ordered: list[str] = []

    def visit(lib: str) -> None:
        if lib in ordered or lib in DEFAULT_LIBS:
            return
        for dep in LIB_DEPS.get(lib, ()):
            visit(dep)
        ordered.append(lib)

    for lib in libs:
        visit(lib)
    return ordered


@dataclass
class Refusal:
    """Something the sandbox will not provide."""
    what: str      # the bundle, class or call as the user wrote it
    reason: str    # short, user-facing
    line: int = 0

    def message(self) -> str:
        where = f" (line {self.line})" if self.line else ""
        return f"{self.what} isn't available in the playground{where}: {self.reason}."


@dataclass
class Analysis:
    bundles: list[str] = field(default_factory=list)      # known bundles the program names
    libs: list[str] = field(default_factory=list)         # non-default libraries it needs
    link_libs: list[str] = field(default_factory=list)    # libs plus dependencies, link order
    refusals: list[Refusal] = field(default_factory=list)
    unknown_bundles: list[str] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return not self.refusals


# ---------------------------------------------------------------- detection

_UNREAD_USE = ("the playground cannot read it. Separate the names with ',' as in "
               "`use Data.JSON, Data.XML;`")

# obc reads `use` statements with its parser (parser.cpp, ParseBundle), and so
# does this: a statement is read whole, the way obc reads it, or the program is
# refused. `use` is a reserved word, so wherever it stands outside a string or a
# comment it starts a statement. The source is read with comments and literals
# blanked, so that a string such as "use Data.JSON;" imports nothing.
_ID = r"(?:[^\W\d]|@)[\w@$]*"
_NAME = rf"{_ID}(?:\s*\.\s*{_ID})*"
# a word as obc's scanner cuts it (a letter or '@', then letters, digits, '_' and
# '@'), a number, or any other single character
_TOKEN = re.compile(r"(?:[^\W\d_]|@)[\w@]*|\d\w*|\S")
# obc's reserved words (scanner.cpp, LoadKeywords): none can be part of a name
_KEYWORDS = frozenset((
    "and not or xor virtual if else do while break continue use bundle native static public "
    "private class record interface alias readonly implements function method select other "
    "enum consts for each in reverse label return leaving Byte Int Parent from Float Char "
    "Bool true false New Nil As TypeOf critical").split())
_TYPE_WORDS = frozenset(("Byte", "Char", "Int", "Float", "Bool"))
# what may follow the `use` statements: the end, another one, or a declaration
_AFTER_USE = frozenset(("", "use", "bundle", "class", "record", "enum", "consts", "interface",
                        "alias", "agent", "model"))
# obc counts `bundle X {` as a `use X` for the whole file
_BUNDLE_DECL = re.compile(rf"(?<![\w.$])bundle(?![\w$@])\s*({_NAME})\s*\{{")
_WORD = re.compile(r"[A-Za-z_]\w*")


# A dotted name such as Data.JSON.JsonParser or System.IO.Net.TCPSocket, and the
# same written with blanks around the '.'s, which is looked for outside literals
_DOTTED = re.compile(r"(?<![\w.$])[A-Za-z_]\w*(?:\.[A-Za-z_]\w*)+")
_SPACED = re.compile(r"(?<![\w.$])[A-Za-z_]\w*(?:\s*\.\s*[A-Za-z_]\w*)+")


def _joined(name: str) -> str:
    return re.sub(r"\s+", "", name)


def _qualified_bundle(token: str) -> str | None:
    """The bundle a fully qualified name refers to: its longest proper prefix that
    is a bundle. `Data.JSON.Scheme.Type` -> Data.JSON.Scheme; `Data.JSON` itself,
    being a bundle name and not a class in one, -> None."""
    parts = token.split(".")
    for end in range(len(parts) - 1, 0, -1):
        prefix = ".".join(parts[:end])
        if prefix in BUNDLE_PROVIDERS:
            return prefix
    return None


def _is_name(word: str) -> bool:
    return bool(word) and (word[0].isalpha() or word[0] == "@") and word not in _KEYWORDS


def _use_statement(words: list[str], at: int) -> tuple[list[str], int] | None:
    """Reads the statement that starts with the `use` at `words[at]`: the bundles
    it imports and where it ends, or None when it is not one obc's parser reads.

    `words` ends with "" entries, so looking a few words ahead needs no bounds."""
    at += 1
    if words[at] == "use":
        return [], at  # nothing of its own; the next statement follows

    def dotted(start: int) -> tuple[str, int] | None:
        parts = [words[start]]
        start += 1
        while words[start] == ".":
            if not _is_name(words[start + 1]):
                return None
            parts.append(words[start + 1])
            start += 2
        # names are separated by ','; a second name right after one is an error
        return None if _is_name(words[start]) else (".".join(parts), start)

    names: list[str] = []
    if words[at] == "class":
        # `use class` imports functions, not bundles: a qualified name in it is
        # found like any other reference
        at += 1
        types = 0
        while True:
            if words[at] in _TYPE_WORDS:
                at += 1
            elif _is_name(words[at]):
                read = dotted(at)
                if read is None:
                    return None
                at = read[1]
            elif words[at] == ",":
                if not (words[at + 1] in _TYPE_WORDS or _is_name(words[at + 1])):
                    return None
                at += 1
                continue
            else:
                break
            types += 1
        if not types:
            return None
    else:
        if words[at] == "bundle":
            at += 1
        while _is_name(words[at]):
            read = dotted(at)
            if read is None:
                return None
            names.append(read[0])
            at = read[1]
            if words[at] == ",":
                if words[at + 1] == ";":
                    return None
                at += 1
        # obc lets a later `use bundle` name nothing; that is not worth reading
        if not names:
            return None

    if words[at] == ";":
        at += 1
    return (names, at) if words[at] in _AFTER_USE else None


def referenced_bundles(scanned: Scanned, bare: Scanned) -> tuple[dict[str, int], list[str], list[int]]:
    """Bundles the source names (bundle -> first line), `use` targets nobody
    provides, and the lines of `use` statements that could not be read.

    `scanned` keeps the literals, `bare` has them blanked; offsets agree."""
    found: dict[str, int] = {}
    unknown: list[str] = []

    declared: set[str] = set()
    for m in _BUNDLE_DECL.finditer(bare.code):
        name = _joined(m.group(1))
        declared.add(name)
        if name in BUNDLE_PROVIDERS:
            found.setdefault(name, bare.line_of(m.start(1)))

    use_spans: list[tuple[int, int]] = []
    unread: list[int] = []
    tokens = list(_TOKEN.finditer(bare.code))
    words = [t.group(0) for t in tokens] + ["", "", ""]
    for at, word in enumerate(words):
        if word != "use":
            continue
        line = bare.line_of(tokens[at].start())
        read = _use_statement(words, at)
        if read is None:
            unread.append(line)
            continue
        names, end = read
        if names:
            use_spans.append((tokens[at].start(), tokens[end - 1].end()))
        for name in names:
            if name in BUNDLE_PROVIDERS:
                found.setdefault(name, line)
            elif name not in declared and not any(d.startswith(name + ".") for d in declared):
                if name not in unknown:
                    unknown.append(name)

    # `Bundle.Class` anywhere: a fully qualified reference needs no `use` line.
    # The kept literals are searched for the sake of "{$ ... }" interpolations
    # Inside an interpolation too, a name may have blanks or comments between its parts
    views = [(_SPACED, bare.code, 1), (_DOTTED, scanned.code, 1),
             *((_SPACED, code, line) for line, code in interpolations(scanned))]
    for pattern, code, first in views:
        for m in pattern.finditer(code):
            if first == 1 and any(a <= m.start() < b for a, b in use_spans):
                continue  # the names a `use` statement lists are imports, not qualified references
            bundle = _qualified_bundle(_joined(m.group(0)))
            if bundle and bundle not in found:
                found[bundle] = first + code.count("\n", 0, m.start())

    return found, unknown, unread


def analyze(code: str, extra_libs: list[str] | None = None) -> Analysis:
    """Work out the libraries a program needs and what in it the sandbox refuses.

    `extra_libs` are libraries the user asked for by hand (the advanced override).
    """
    scanned = scan(code)
    result = Analysis()
    words = set(_WORD.findall(scanned.code))
    bundles, result.unknown_bundles, unread = referenced_bundles(scanned, scan(code, blank_literals=True))
    result.bundles = list(bundles)
    for line in unread:
        result.refusals.append(Refusal("This `use` statement", _UNREAD_USE, line))

    needed: list[str] = []
    for bundle, line in bundles.items():
        providers = BUNDLE_PROVIDERS[bundle]
        if bundle in LANG_BLOCKED_BUNDLES:
            result.refusals.append(Refusal(bundle, LANG_BLOCKED_BUNDLES[bundle], line))
            continue

        # A bundle several libraries contribute to (System.Time: lang has Date and
        # Timer, misc adds DateUtility) needs the extra library only when the
        # program names one of the classes it contributes.
        wanted: list[str] = []
        for lib in providers:
            if lib in DEFAULT_LIBS:
                continue
            if len(providers) == 1 or words & BUNDLE_CLASSES[bundle][lib]:
                wanted.append(lib)
        if not wanted and not any(p in DEFAULT_LIBS for p in providers):
            wanted = providers[:1]

        for lib in wanted:
            status = lib_status(lib)
            if status == "allowed":
                if lib not in needed:
                    needed.append(lib)
            else:
                result.refusals.append(Refusal(bundle, block_reason(lib), line))

    for lib in extra_libs or []:
        lib = canonical_lib(lib)
        if lib_status(lib) == "allowed" and lib not in needed:
            needed.append(lib)

    result.link_libs = link_order(needed)

    # gen_collect is linked by default, so it never needs a -lib; it is still
    # listed as "used" so the UI can say the program relies on Collections.
    if any("gen_collect" in BUNDLE_PROVIDERS[b] for b in bundles):
        needed.insert(0, "gen_collect")
    result.libs = needed
    return result


# ---------------------------------------------------------------- display names

# What the UI calls each user-selectable library. Used for the "libraries used"
# note and the optional advanced override; test_policy.py insists every allowed
# library has an entry.
LIB_INFO: dict[str, tuple[str, str]] = {
    "gen_collect": ("Collections", "Vector, Map, List, Hash and other generic collections"),
    "json": ("JSON", "Parse and build JSON"),
    "xml": ("XML", "Parse XML and query it"),
    "regex": ("RegEx", "Regular expressions"),
    "cipher": ("Cipher", "Hashing, AES and Base64"),
    "csv": ("CSV", "Read and write delimited text"),
    "query": ("Query", "In-memory tables queried with SQL"),
    "query_ml": ("Query ML", "Models as query sources"),
    "ml": ("ML", "Machine learning and matrix math"),
    "ml_lab": ("ML Lab", "Stratified splits, imbalance resampling, parameter sweeps, result tables and SVG charts"),
    "ml_boost": ("Gradient Boosting", "Gradient boosted trees for regression and classification: squared, absolute and Huber loss, logistic and softmax, early stopping, importances and a histogram split finder"),
    "rag": ("Retrieval (RAG)", "Retrieval-augmented generation kit: chunking, a local vector index, grounded prompts with citations and a pipeline, offline with a toy embedder"),
    "ml_vector": ("Vector Search", "A local vector index: exact cosine, dot and L2 nearest-neighbour search over embeddings"),
    "ml_verify": ("Verification", "False acceptance and rejection rates, the equal error rate, ROC and DET points and cosine similarity for a matching system such as face verification"),
    "ml_timeseries": ("Time Series", "Forecasting: baselines, exponential smoothing, ARIMA with automatic selection, prediction intervals, and rolling-origin evaluation"),
    "ml_report": ("Reports", "Replicate statistics (mean, deviation, t interval, paired test) and a report builder that writes Markdown or one printable HTML file"),
    "stats": ("Statistics", "t-tests with confidence intervals and effect sizes, Pearson correlation, and an OLS regression summary with p-values"),
    "plot": ("Plot", "Scatter, histogram, line and bar charts and subplots as standalone SVG, no display needed"),
    "nlp": ("NLP", "Tokenizing, stemming and sentiment"),
    "nlp_topics": ("Topic Models", "LDA topic modeling: a BSON reader, dictionary, coherence metrics and an SVG topic report"),
    "ai": ("AI", "Search, games, optimization and reinforcement learning"),
    "math": ("Math", "Exact arithmetic"),
    "misc": ("Utilities", "Dates, parsing and formatting helpers"),
    "diags": ("Diagnostics", "Parse and analyze Objeck code"),
    "concurrent": ("Concurrency", "Tasks, semaphores and latches"),
    "actor": ("Actors", "Actors with mailboxes, links, monitors, supervisors and restart policies, on threads"),
    "llm_util": ("LLM Utilities", "Prompt templates, token estimates, JSON extraction and JSON Schema validation for chat models"),
}


def library_catalog() -> list[dict]:
    """The libraries a program may use, for GET /api/libs."""
    result = []
    for lib in sorted(settings.allowed_libs):
        if lib in DEFAULT_LIBS:
            continue  # always linked; nothing for a user to choose
        name, description = LIB_INFO.get(lib, (lib, ""))
        bundles = sorted(b for b, libs in BUNDLE_PROVIDERS.items() if lib in libs)
        result.append({"id": lib, "name": name, "description": description, "bundles": bundles})
    return result


# ------------------------------------------------------------------- hints

def missing_bundle_hint(output: str, analysis: Analysis) -> str:
    """Turn an obc 'Undefined class' / 'Bundle ... not defined' into advice.

    obc cannot suggest a bundle for a class in a library that was not linked,
    which is exactly the case when a program forgot its `use` line.
    """
    import difflib

    hints: list[str] = []
    seen: set[str] = set()

    for name in re.findall(r"Undefined class: '([\w.$]+)'", output):
        if name in seen:
            continue
        seen.add(name)
        short = name.split(".")[-1]
        options = CLASS_INDEX.get(short, [])
        if not options:
            close = difflib.get_close_matches(short, list(CLASS_INDEX), n=1, cutoff=0.8)
            if close and close[0] != short:
                hints.append(f"'{short}' is not a known class. Did you mean '{close[0]}'?")
            continue
        for bundle, lib in options:
            if bundle in analysis.bundles:
                continue
            if bundle in LANG_BLOCKED_BUNDLES:
                hints.append(Refusal(f"{short} ({bundle})", LANG_BLOCKED_BUNDLES[bundle]).message())
            elif lib_status(lib) in ("allowed", "default"):
                hints.append(f"'{short}' is in bundle {bundle}. Add `use {bundle};` at the top of your program.")
            else:
                hints.append(Refusal(f"{short} ({bundle})", block_reason(lib)).message())
            break

    for name in re.findall(r"Bundle name '([\w.]+)' not defined", output):
        close = difflib.get_close_matches(name, list(BUNDLE_PROVIDERS), n=1, cutoff=0.6)
        if close:
            hints.append(f"No library provides bundle '{name}'. Did you mean '{close[0]}'?")
        else:
            hints.append(f"No library provides bundle '{name}'. Check the spelling of your `use` line.")

    return "\n".join(hints[:4])

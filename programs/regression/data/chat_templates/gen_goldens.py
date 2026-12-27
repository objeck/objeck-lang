"""Makes goldens.json for local_models_chat_template.obs from the reference: transformers'
own chat template renderer (render_jinja_template, what apply_chat_template runs) with
jinja2. Nothing in goldens.json is written by hand.

    python -I -X utf8 gen_goldens.py --models <folder> [--models <folder> ...]

<folder> holds one directory per model with its tokenizer_config.json (and
chat_template.json where the model has one). Only the config files are read. The templates
are copied beside this script as <name>.jinja; see NOTICE.txt for whose they are. Only the
templates of models whose licence allows it are committed (Phi, Qwen, SmolVLM and SmolLM2).
--extra --out <folder> also renders a few others, to check locally.

strftime_now is pinned to DATE so the text does not change with the day.
"""

import argparse
import datetime
import json
import os
import sys

import jinja2
import transformers
from transformers.utils import chat_template_utils

HERE = os.path.dirname(os.path.abspath(__file__))
DATE = (2026, 7, 4)

# name -> (model directory, where the template is, the repository it is published in)
TEMPLATES = {
    "phi3_mini": (["phi3-mini-cpu-int4"], "tokenizer_config.json", "microsoft/Phi-3-mini-4k-instruct"),
    "phi3_5_mini": (["Phi-3.5-mini-instruct"], "tokenizer_config.json", "microsoft/Phi-3.5-mini-instruct"),
    "phi3_vision": (["Phi-3-vision-128k-instruct"], "tokenizer_config.json", "microsoft/Phi-3-vision-128k-instruct"),
    "qwen2_5": (["qwen2.5-0.5b-instruct-q4"], "tokenizer_config.json", "Qwen/Qwen2.5-0.5B-Instruct"),
    "qwen3": (["Qwen3-0.6B"], "tokenizer_config.json", "Qwen/Qwen3-0.6B"),
    "smollm2": (["SmolLM2-135M-Instruct"], "tokenizer_config.json", "HuggingFaceTB/SmolLM2-135M-Instruct"),
    "smolvlm": (["SmolVLM-256M-Instruct"], "chat_template.json", "HuggingFaceTB/SmolVLM-256M-Instruct"),
}

# rendered and compared with --extra, but not committed: give --out a folder of your own
EXTRA = {
    "deepseek_r1": (["DeepSeek-R1-Distill-Qwen-1.5B"], "tokenizer_config.json",
                    "deepseek-ai/DeepSeek-R1-Distill-Qwen-1.5B"),
    "zephyr": (["zephyr-7b-beta"], "tokenizer_config.json", "HuggingFaceH4/zephyr-7b-beta"),
    "tinyllama": (["TinyLlama-1.1B-Chat-v1.0"], "tokenizer_config.json", "TinyLlama/TinyLlama-1.1B-Chat-v1.0"),
}

SPECIAL_NAMES = ["bos_token", "eos_token", "unk_token", "sep_token", "pad_token", "cls_token", "mask_token"]

SYSTEM = {"role": "system", "content": "Answer in one sentence."}
QUESTION = {"role": "user", "content": "What is 17 times 23?"}
ANSWER = {"role": "assistant", "content": "17 times 23 is 391."}
FOLLOW = {"role": "user", "content": "And 391 divided by 17?"}
ODD = {"role": "user", "content": "h\u00e9llo \u4e16\u754c \U0001F44D <|end|> {{ x }} <b>&\"'\\\n\n  padded  "}

WEATHER = {
    "type": "function",
    "function": {
        "name": "weather",
        "description": "Today's weather in a city: \u00b0C & <wind>.",
        "parameters": {"type": "object", "properties": {"city": {"type": "string", "description": "e.g. Paris"}},
                       "required": ["city"]},
    },
}
CALL = {"role": "assistant", "content": "", "tool_calls": [
    {"type": "function", "function": {"name": "weather", "arguments": {"city": "Paris", "days": 1.5, "rain": None, "hourly": True}}}]}
RESULT = {"role": "tool", "content": "{\"temperature\": 21}"}
IMAGE = {"role": "user", "content": [{"type": "image"}, {"type": "text", "text": "Describe this image."}]}

CONVERSATIONS = {
    "question": {"messages": [QUESTION]},
    "system": {"messages": [SYSTEM, QUESTION]},
    "turns": {"messages": [SYSTEM, QUESTION, ANSWER, FOLLOW]},
    "no_system_turns": {"messages": [QUESTION, ANSWER, FOLLOW]},
    "odd_text": {"messages": [ODD]},
    "empty": {"messages": [{"role": "user", "content": ""}]},
    "system_only": {"messages": [SYSTEM]},
    "answer_first": {"messages": [ANSWER, FOLLOW]},
    "tools": {"messages": [QUESTION], "tools": [WEATHER]},
    "tool_round": {"messages": [SYSTEM, {"role": "user", "content": "Weather in Paris?"}, CALL, RESULT, RESULT],
                   "tools": [WEATHER]},
    "reasoning": {"messages": [QUESTION, {"role": "assistant", "content": "391.", "reasoning_content": "17*23=391"}, FOLLOW]},
    "thinking_tags": {"messages": [QUESTION, {"role": "assistant", "content": "<think>\nhmm\n</think>\n\n391."}, FOLLOW]},
    "no_thinking": {"messages": [QUESTION], "enable_thinking": False},
    "image": {"messages": [IMAGE]},
    "no_messages": {"messages": []},
}

# small templates of our own: (name, source, context)
OWN = [
    ("whitespace_blocks", "a\n  {% if true %}\n b\n  {% endif %}\n c\n", {}),
    ("whitespace_minus", "a  \n\n  {%- if true -%}  \n b  \n  {{- 'x' -}}  \n  {%- endif %}  c  {{ 'y' }}  \n", {}),
    ("whitespace_plus", "a\n  {%+ if true +%}\nb\n  {% endif +%}\nc", {}),
    ("whitespace_comment", "a\n  {# one\ntwo #}\nb\n{#- three -#}\n\n c {# x #} d", {}),
    ("whitespace_inline", "x {% if true %} y {% endif %} z\n  {{ 1 }}\n  {% set a = 1 %} q", {}),
    ("newlines", "a\r\nb\rc\n\n", {}),
    ("raw", "a\n  {% raw %}\n {{ x }} {% if %}\n  {% endraw %}\nb{%- raw -%} {#y#} {%- endraw -%} c", {}),
    ("literals", "{{ 1 }} {{ 1_000 }} {{ 2.5 }} {{ 1e3 }} {{ 1.0 }} {{ 100.0 }} {{ 0.00001 }} {{ 1e16 }} {{ -3 }} "
                 "{{ true }} {{ False }} {{ none }} {{ 'a' 'b' }} {{ \"q\\\"\\'\\\\\\n\\t\\x41\\u00e9\\U0001F600\\101\\q\" }}", {}),
    ("math", "{% for a in [7, -7] %}{% for b in [2, -2] %}{{ a // b }},{{ a % b }},{{ a / b }};{% endfor %}{% endfor %}"
             "{{ 7.5 // 2 }} {{ -7.5 % 2 }} {{ 2 + 3 * 4 - 1 }} {{ (2 + 3) * 4 }} {{ -x + +x }} {{ true + 2 }} "
             "{{ 'ab' * 3 }} {{ ([1] * 2) | tojson }} {{ ([1] + [2]) | tojson }} {{ 'a' ~ 1 ~ none ~ true ~ 2.0 ~ missing }} {{ 'x' ~ 3 * 2 }}{{ 1 + 2 ~ '' if false }}",
     {"x": 5}),
    ("compare", "{{ 1 < 2 < 3 }} {{ 1 < 2 > 3 }} {{ 1 == 1.0 }} {{ true == 1 }} {{ 'a' < 'b' }} {{ 'Z' < 'a' }} "
                "{{ [1, 2] == [1, 2] }} {{ [1] == (1,) }} {{ {'a': 1, 'b': 2} == {'b': 2, 'a': 1} }} {{ none == none }} "
                "{{ 'b' in 'abc' }} {{ 'd' not in 'abc' }} {{ 2 in [1, 2] }} {{ 'k' in {'k': 0} }} {{ 'x' in missing }} "
                "{{ [1, 2] < [1, 3] }} {{ 1 != 2 }} {{ 1 >= 1 }} {{ missing == other }} {{ missing != 1 }}", {}),
    ("logic", "{{ 0 or 'a' }} {{ 1 and 'b' }} {{ ('' or []) | tojson }} {{ not '' }} {{ not [0] }} {{ none or 0.0 or 'z' }} "
              "{{ 'a' if x else 'b' }} {{ 'a' if not x }}|{{ 1 if false else 2 if false else 3 }}", {"x": True}),
    ("subscripts", "{{ s[0] }}{{ s[-1] }}{{ s[1:3] }}{{ s[::-1] }}{{ s[::2] }}{{ s[5:] }}{{ s[-3:] }}{{ s[:-3] }}{{ s[10:] }}|"
                   "{{ l[0] }}{{ l[-1] }}{{ l[1:] | tojson }}{{ l[::-1] | tojson }}{{ l[99] }}|{{ d['a'] }}{{ d.a }}{{ d.missing }}{{ d['missing'] }}"
                   "{{ d[0] }}|{{ l.0 }}{{ d.b.c }}{{ d['b']['c'] }}{{ (1, 2, 3)[1:] | tojson }}|{{ s | length }} {{ s[3] }}",
     {"s": "ab\U0001F600cdef", "l": [1, 2, 3, 4], "d": {"a": 1, "b": {"c": "see"}}}),
    ("for_loop", "{% for x in items %}{{ loop.index }}{{ loop.index0 }}{{ loop.first }}{{ loop.last }}{{ loop.length }}"
                 "{{ loop.revindex }}{{ loop.revindex0 }}[{{ loop.previtem }}|{{ x }}|{{ loop.nextitem }}]"
                 "{{ loop.cycle('o', 'e') }}\n{% else %}none\n{% endfor %}{% for x in [] %}{{ x }}{% else %}empty{% endfor %}"
                 "{% for x in missing %}{% else %}undefined{% endfor %}{% for c in 'ab' %}({{ c }}){% endfor %}"
                 "{% for k in {'b': 1, 'a': 2} %}{{ k }}{% endfor %}", {"items": ["a", "b", "c"]}),
    ("for_filter", "{% for x in [1, 2, 3, 4, 5] if x % 2 %}{{ loop.index }}:{{ x }}/{{ loop.length }} "
                   "{% else %}no{% endfor %}{% for k, v in d.items() %}{{ k }}={{ v }};{% endfor %}"
                   "{% for (k, v) in d | items %}{{ k }}{% endfor %}{% for a, b in [[1, 2], (3, 4)] %}{{ a + b }}{% endfor %}",
     {"d": {"z": 1, "a": 2}}),
    # a loop's filter is run as the loop goes, one item ahead only when the body looks there
    ("for_filter_lazy", "{% set ns = namespace(go=true) %}{% for x in [1, 2] if ns.go %}{{ x }}{% set ns.go = false %}{% endfor %}|"
                        "{% set ns.go = true %}{% for x in [1, 2, 3] if ns.go %}{{ x }}{% if loop.last %}L{% endif %}{% set ns.go = false %}{% endfor %}|"
                        "{% set ns.go = true %}{% for x in [1, 2, 3] if ns.go %}{% set ns.go = false %}{{ x }}{% if loop.last %}L{% endif %}{% endfor %}|"
                        "{% set ns.go = true %}{% for x in [1, 2, 3] if ns.go %}{{ x }}{{ loop.length }}{% set ns.go = false %}{% endfor %}|"
                        "{% set ns.go = true %}{% for x in [1, 2, 3] if ns.go %}{{ x }}{{ loop.revindex }}{% set ns.go = false %}{% endfor %}|"
                        "{% set ns.go = true %}{% for x in [1, 2, 3] if ns.go %}{{ x }}{{ loop.nextitem }}{% set ns.go = false %}{% endfor %}|"
                        "{% set ns.go = true %}{% for x in [1, 2, 3] if ns.go %}{{ x }}{{ loop | length }}{% set ns.go = false %}{% endfor %}", {}),
    ("for_filter_state", "{% set ns = namespace(n=0) %}{% for x in [1, 2, 3, 4] if ns.n < 2 %}{{ x }}{% set ns.n = ns.n + 1 %}{% endfor %}|"
                         "{% set ns.n = 0 %}{% for x in [1, 2, 3, 4] if ns.n < 2 %}{% set ns.n = ns.n + 1 %}{{ x }}{% continue %}{% endfor %}|"
                         "{% set ns.n = 0 %}{% for x in [1, 0, 3] if 6 // x > ns.n %}{{ x }}{% break %}{% endfor %}|"
                         "{% set ns.n = 9 %}{% for x in [1, 2] if x > ns.n %}{{ x }}{% else %}none{% endfor %}", {}),
    ("break_continue", "{% for x in range(10) %}{% if x == 2 %}{% continue %}{% endif %}{% if x == 5 %}{% break %}{% endif %}"
                       "{{ x }}{% endfor %}|{% for i in range(3) %}{% for j in range(3) %}{% if j > i %}{% break %}{% endif %}"
                       "{{ i }}{{ j }} {% endfor %}{% endfor %}", {}),
    ("scope_for", "{% set x = 'o' %}{% for i in range(3) %}{{ x }}{% set x = i %}{{ x }} {% endfor %}{{ x }}", {}),
    ("scope_if", "{% if true %}{% set y = 1 %}{% endif %}{{ y }}{% set ns = namespace(n=0, last='') %}"
                 "{% for i in range(4) %}{% set ns.n = ns.n + i %}{% set ns.last = i %}{% endfor %}{{ ns.n }} {{ ns.last }} "
                 "{{ ns.other }}|{{ ns['n'] }}", {}),
    ("scope_loop_var", "{% set i = 'keep' %}{% for i in range(2) %}{{ i }}{% endfor %}{{ i }}", {}),
    ("set_block", "{% set t %}a{% for i in range(3) %}{{ i }}{% endfor %}b{% endset %}[{{ t }}]{{ t | length }}"
                  "{% set u | trim | upper %}  hi  {% endset %}[{{ u }}]{% set v = 1, 2 %}{{ v[1] }}{% set a, b = 3, 4 %}{{ a }}{{ b }}", {}),
    ("set_block_scope", "{% set z = 1 %}{% set t %}{% set z = 2 %}{{ z }}{% endset %}{{ t }}{{ z }}", {}),
    ("macro", "{% macro m(a, b='B', c=a ~ b) %}<{{ a }},{{ b }},{{ c }}>{% endmacro %}{{ m() }}{{ m(1) }}{{ m(1, 2) }}"
              "{{ m(1, 2, 3) }}{{ m(c=9, a=8) }}{{ m(1, c=7) }}{% set r = m(1) %}{{ r | length }}", {}),
    ("macro_scope", "{% set g = 'G' %}{% macro m() %}{{ g }}{{ later }}{% set g = 'local' %}{{ g }}{% endmacro %}"
                    "{{ m() }}{% set later = 'L' %}{{ m() }}{{ g }}", {}),
    ("macro_loop", "{% macro m(x) %}{{ x }}{{ loop }}{% endmacro %}{% for i in range(2) %}{{ m(i) }}{% endfor %}"
                   "{% macro f(n) %}{% if n > 0 %}{{ n }}{{ f(n - 1) }}{% endif %}{% endmacro %}{{ f(5) }}", {}),
    ("macro_args", "{% macro show(m) %}{{ m.role }}: {{ m.content | trim }}\n{% endmacro %}{% for m in messages %}{{ show(m) }}{% endfor %}",
     {"messages": [QUESTION, ANSWER]}),
    ("generation", "{% for m in messages %}{% if m.role == 'assistant' %}{% generation %}\n{{ m.content }}\n{% endgeneration %}\n"
                   "{% else %}{{ m.content }}{% endif %}{% endfor %}", {"messages": [QUESTION, ANSWER]}),
    ("strings", "{% set s = '  Hello, World  ' %}[{{ s.strip() }}][{{ s.lstrip() }}][{{ s.rstrip() }}][{{ s.strip(' H') }}]"
                "{{ 'xxhixx'.strip('x') }} {{ s.split() | tojson }} {{ 'a,b,,c'.split(',') | tojson }} {{ 'a b c'.split(' ', 1) | tojson }} "
                "{{ ' a  b '.split(none) | tojson }} {{ 'a<t>b</t>c'.split('</t>')[-1] }} {{ s.upper() }} {{ s.lower() }} "
                "{{ s.startswith('  H') }} {{ s.endswith(' ') }} {{ 'abc'.startswith(('x', 'a')) }} "
                "{{ 'aaa'.replace('a', 'bb', 2) }} {{ 'abc'.replace('', '-') }} {{ 'aaaaaaaaaaaaab'.replace('aaaaaaaaab', 'X') }}", {}),
    ("string_filters", "[{{ '  t  ' | trim }}][{{ 'xtx' | trim('x') }}] {{ 'mIxEd' | upper }} {{ 'mIxEd' | lower }} "
                       "{{ 'hELLO wORLD' | capitalize }} {{ 'stra\u00dfe \u0130 \u03a3\u039f\u03a3 \ufb01' | upper }} "
                       "{{ 'STRA\u1e9eE \u0130 \u039f\u0394\u039f\u03a3 \u03a3' | lower }} {{ '\ufb01ne' | capitalize }} "
                       "{{ '\u01c6' | capitalize }} {{ 'ab' | replace('a', 'x') }} {{ 12 | string | length }} {{ 'abc' | list | tojson }} "
                       "{{ 'abc' | reverse }} {{ 'ab' | first }}{{ 'ab' | last }} {{ 'abc' | length }} {{ 'abc' | count }}", {}),
    ("list_filters", "{{ l | join }} {{ l | join(', ') }} {{ m | join(',', attribute='role') }} {{ l | first }} {{ l | last }} "
                     "{{ l | length }} {{ l | reverse | list | tojson }} {{ e | first }}|{{ e | last }}|{{ e | join(',') }}|"
                     "{% for x in l | reverse %}{{ x }}{% endfor %} {{ m | map(attribute='role') | list | tojson }} "
                     "{{ m | map(attribute='name', default='-') | join }} {{ ['a', 'b'] | map('upper') | join }} "
                     "{{ [' a ', 'b '] | map('trim') | list | tojson }} {{ ['x-y'] | map('replace', '-', '+') | list | tojson }} "
                     "{{ m | selectattr('role', 'equalto', 'user') | list | length }} {{ m | rejectattr('role', 'eq', 'user') | map(attribute='content') | join }} "
                     "{{ m | selectattr('name', 'defined') | list | length }} {{ m | selectattr('content') | list | length }} "
                     "{{ [0, 1, '', 'a', none] | select | list | tojson }} {{ [0, 1, '', 'a', none] | reject | list | tojson }} "
                     "{{ [1, 'a', 2.5] | select('number') | list | tojson }} {{ [1, 2, 3] | reject('equalto', 2) | list | tojson }}",
     {"l": [3, 1, 2], "e": [], "m": [QUESTION, ANSWER]}),
    ("default_int", "{{ missing | default('d') }} {{ '' | default('e') }}| {{ '' | default('f', true) }} {{ 0 | d('g', boolean=true) }} "
                    "{{ none | default('h') }} {{ missing | default }}|{{ '12' | int }} {{ ' -3 ' | int }} {{ 'x' | int }} "
                    "{{ 'x' | int(7) }} {{ '2.9' | int }} {{ -2.9 | int }} {{ '1_000' | int }} {{ true | int }} {{ none | int(5) }} "
                    "{{ '1e3' | int }}", {}),
    ("tests", "{% for v in [1, 2.5, true, none, 'a', [], {}, missing] %}"
              "{{ v is defined }}{{ v is undefined }}{{ v is none }}{{ v is string }}{{ v is mapping }}{{ v is sequence }}"
              "{{ v is iterable }}{{ v is number }}{{ v is integer }}{{ v is float }}{{ v is boolean }}{{ v is true }}"
              "{{ v is false }}\n{% endfor %}{{ 1 is equalto 1 }} {{ 'a' is eq('a') }} {{ x is not defined }} {{ 1 is not none }} "
              "{{ nothing is defined or 2 }} {{ 1 is defined and 3 }}", {}),
    ("tojson", "{{ v | tojson }}\n{{ v | tojson(indent=4) }}\n{{ v | tojson(indent=2, sort_keys=true) }}\n"
               "{{ v | tojson(ensure_ascii=true) }}\n{{ v | tojson(separators=(',', ':')) }}\n{{ v | tojson(indent=0) }}\n"
               "{{ v | tojson(indent=none) }} {{ v | tojson(true) }} {{ 'a<>&\\'\\\"' | tojson }} {{ {} | tojson(indent=2) }} "
               "{{ [] | tojson(indent=2) }} {{ 1.5 | tojson }} {{ 100.0 | tojson }} {{ -1e20 | tojson }} {{ {1: 2, true: 3, none: 4} | tojson }}",
     {"v": {"z": 1, "a": [1.5, True, None, "\u00e9\U0001F600\u0001\t\n\"\\/\u007f\u2028"], "m": {"y": {}, "x": []}}}),
    ("tojson_in_text", "{% for t in tools %}\n{{ t | tojson }}\n{%- endfor %}", {"tools": [WEATHER]}),
    ("maps", "{{ d.get('a') }} {{ d.get('q') }} {{ d.get('q', 7) }} {{ d.keys() | list | tojson }} {{ d.values() | list | tojson }} "
             "{% for k, v in d.items() %}{{ k }}{{ v }}{% endfor %} {{ d | length }} {{ d | list | tojson }} {{ d['items'] }} "
             "{{ {'items': 1}['items'] }} {{ {'k': [1, {'j': 2}]}['k'][1].j }} {{ {1: 'one', 'b': 2}[1] }} "
             "{{ (d.get('a') or 'x') }} {{ {'a': 1, 'a': 2}['a'] }} {{ {'b': 1, 'a': 2} | tojson }}",
     {"d": {"a": 1, "b": 2, "items": 3}}),
    ("namespace_map", "{% set ns = namespace({'a': 1}, b=2) %}{{ ns.a }}{{ ns.b }}{% if ns %}y{% endif %}{% set n = namespace() %}"
                      "{% set n.x = [] %}{% set n.x = n.x + [1] %}{% set n.x = n.x + [2] %}{{ n.x | join }}{{ n.x | tojson }}", {}),
    ("strftime", "{{ strftime_now('%d %m %Y %y %B %b %A %a %H %M %S %j %% x') }} {{ strftime_now('%-') if false }}"
                 "{% if strftime_now is defined %}{{ strftime_now('%d %B %Y') }}{% endif %}", {}),
    ("undefined", "[{{ a }}{{ d.a }}{{ d['a'] }}{{ l[9] }}]{% if not a %}n{% endif %}{% for x in a %}{% endfor %}"
                  "{{ a | length }} {{ a | default(1) }} {{ a is defined }} {{ none.x is defined }} {{ 'x'.y is defined }} {{ (1).z }}|",
     {"d": {}, "l": []}),
    ("safe", "{{ '<' | safe + '>' }} {{ '<' + ('>' | safe) }} {{ ('a<' | safe).replace('a', '&') }} {{ ['<', '>' | safe] | join('&' | safe) }} "
             "{{ '<' ~ ('>' | safe) }} {{ '<b>' | safe | upper }} {{ ('<' | safe)[0] + '&' }} {{ ('<>' | safe)[1:] + '&' }} "
             "{{ (['<', '>'] | join('&' | safe)) + '<' }} {{ ('<a b>' | safe).split()[0] + '<' }} {{ ('<' | safe | trim) + '<' }} "
             "{{ ('<' | safe | string) + '<' }} {{ ('<' | safe) == '<' }}", {}),
    ("views", "{% set k = d.keys() %}{{ k | length }}{{ k | list | tojson }}{{ k | list | tojson }}{{ 'a' in k }}{{ k is sequence }}"
              "{{ k is iterable }}{% if d.items() %}y{% endif %}{% if e.values() %}y{% else %}n{% endif %}{{ d.values() | first }}"
              "{{ d.values() | last }}{{ d.items() | map('first') | join }}", {"d": {"a": 1, "b": 2}, "e": {}}),
    ("generators", "{% set g = l | map('upper') %}{{ g is iterable }}{% for x in g %}{{ x }}{% endfor %}|{% for x in g %}{{ x }}{% else %}read{% endfor %}"
                   "{% set h = l | map('upper') %}{{ 'B' in h }}{{ h | list | tojson }}{% if l | select('none') %}truthy{% endif %}",
     {"l": ["a", "b", "c"]}),
    ("own_names", "{% for x in [1] %}[{{ s }}{{ t }}{{ u }}]{% endfor %}{% macro m() %}({{ s }}{{ u }}){% endmacro %}{{ m() }}"
                  "{% set s = 'set' %}{{ m() }}{% if true %}{% set t = 'if' %}{% endif %}{{ t }}{% for x in [1] %}{{ u }}{% set u = 'in' %}{{ u }}{% endfor %}{{ u }}"
                  "{% set v %}{{ w }}{% set w = 1 %}{{ w }}{% endset %}{{ v }}{{ w }}",
     {"s": "S", "t": "T", "u": "U", "w": "W"}),
    ("loop_names", "{% for a in [1, 2] %}{% macro m() %}{% for b in [] %}{% else %}{{ a }}{% endfor %}{% set a = 5 %}{{ a }}{% endmacro %}{{ m() }}"
                   "{% for i in [0] %}{% for j in [0] %}{{ a }}{% endfor %}{% set a = 7 %}{{ a }}{% endfor %}{% endfor %}", {}),
    ("generation_scope", "{% set a = 1 %}{% generation %}{% set a = 2 %}{% set b = 3 %}{{ a }}{{ b }}{% endgeneration %}{{ a }}{{ b }}", {"b": "B"}),
    ("negative_zero", "{{ -(0 * 2.5) }} {{ 0.0 * -1 }} {{ -0.0 }} {% set z = 0.0 %}{{ -z }} {{ -(z | tojson | length) }}", {}),
    ("bare_tuple", "{% for a in 1, 2 %}{{ a }}{% endfor %}{% set t = 3, 4 %}{{ t | tojson }}{{ t | length }}", {}),
    ("filter_chain", "{{ ' a b ' | trim | upper | replace(' ', '_') | lower }} {{ -1 | string }} {{ (l | first) + 1 }} "
                     "{{ l | length * 2 }} {{ l | length > 1 }} {{ 'a' if l | length == 3 else 'b' }}", {"l": [1, 2, 3]}),
]

# templates that fail when they run: both must refuse
FAILS = [
    ("raise", "{{ raise_exception('System role not supported') }}", {}),
    ("undefined_attribute", "{{ a.b }}", {}),
    ("undefined_math", "{{ a + 1 }}", {}),
    ("mixed_add", "{{ 'a' + 1 }}", {}),
    ("divide_by_zero", "{{ 1 // 0 }}", {}),
    ("unknown_method", "{{ 'a'.nothing() }}", {}),
    ("append", "{% set l = [] %}{{ l.append(1) }}", {}),
    ("dunder", "{{ ''.__class__ }}{{ ''.__class__.__mro__ }}", {}),
    ("not_iterable", "{% for x in 5 %}{% endfor %}", {}),
    ("filter_later_item", "{% for x in [1, 0] if 6 // x > 0 %}{{ x }}{% endfor %}", {}),
    ("filter_reads_its_loop", "{% set ns = namespace(l=none) %}{% for x in [1, 2] if ns.l is none or ns.l.length %}{{ x }}"
                              "{% set ns.l = loop %}{% endfor %}", {}),
    ("unclosed", "{% if true %}", {}),
    ("unclosed_tag", "{{ 1 ", {}),
    ("unclosed_string", "{{ 'a }}", {}),
    ("bad_token", "{{ a ? b }}", {}),
    ("unbalanced", "{{ (1] }}", {}),
    ("wrong_end", "{% for x in [] %}{% endif %}", {}),
    ("unpack", "{% set a, b = [1] %}", {}),
    ("set_on_value", "{% set x = 1 %}{% set x.y = 2 %}", {}),
    ("many_arguments", "{% macro m(a) %}{% endmacro %}{{ m(1, 2) }}", {}),
    ("unknown_argument", "{% macro m(a) %}{% endmacro %}{{ m(b=2) }}", {}),
    ("range_too_large", "{{ range(100001) | list }}", {}),
    ("unhashable", "{{ {[1]: 2} }}", {}),
    ("strip_number", "{{ 'a'.strip(1) }}", {}),
    ("slice_number", "{% set n = 1 %}{{ n[1:] }}", {}),
    ("slice_dict_view", "{{ {}.keys()[0:] }}", {}),
    ("view_tojson", "{{ {'a': 1}.items() | tojson }}", {}),
    ("generator_length", "{{ [1] | map('int') | length }}", {}),
    ("order_mixed", "{{ 1 < 'a' }}", {}),
    ("tojson_macro", "{% macro m() %}{% endmacro %}{{ m | tojson }}", {}),
]


def template_of(folders, name):
    directory, where, _ = TEMPLATES[name] if name in TEMPLATES else EXTRA[name]
    for folder in folders:
        for sub in directory:
            path = os.path.join(folder, sub, where)
            if os.path.isfile(path):
                with open(path, encoding="utf-8") as handle:
                    config = json.load(handle)
                template = config["chat_template"]
                if isinstance(template, list):
                    template = {t["name"]: t["template"] for t in template}["default"]
                specials = {}
                base = os.path.dirname(path)
                for source in ("special_tokens_map.json", "tokenizer_config.json"):
                    other = os.path.join(base, source)
                    if not os.path.isfile(other):
                        continue
                    with open(other, encoding="utf-8") as handle:
                        data = json.load(handle)
                    for token in SPECIAL_NAMES:
                        value = data.get(token)
                        if isinstance(value, dict):
                            value = value.get("content")
                        if value is not None:
                            specials[token] = value
                return template, specials
    sys.exit(f"{name}: no {where} under {folders}")


def render(source, context):
    context = dict(context)
    messages = context.pop("messages", None)
    tools = context.pop("tools", None)
    documents = context.pop("documents", None)
    add_generation_prompt = context.pop("add_generation_prompt", False)
    if messages is None:
        messages = []
    rendered, _ = chat_template_utils.render_jinja_template(
        conversations=[messages], tools=tools, documents=documents, chat_template=source,
        add_generation_prompt=add_generation_prompt, **context)
    return rendered[0]


def case(name, template, context, source):
    entry = {"name": name, "template": template, "context": json.dumps(context, ensure_ascii=False)}
    try:
        entry["expected"] = render(source, context)
    except Exception as error:  # a template that refuses, or cannot run
        entry["fails"] = type(error).__name__
    return entry


class FixedDate(datetime.datetime):
    @classmethod
    def now(cls, tz=None):
        return cls(*DATE, tzinfo=tz)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--models", action="append", required=True)
    parser.add_argument("--out", default=HERE)
    parser.add_argument("--extra", action="store_true")
    args = parser.parse_args()
    if args.extra and os.path.abspath(args.out) == HERE:
        sys.exit("--extra needs --out: those templates are not committed")
    names = list(TEMPLATES) + (list(EXTRA) if args.extra else [])
    chat_template_utils.datetime = FixedDate

    cases = []
    for name in names:
        source, specials = template_of(args.models, name)
        with open(os.path.join(args.out, name + ".jinja"), "w", encoding="utf-8", newline="") as handle:
            handle.write(source)
        for label, conversation in CONVERSATIONS.items():
            for add in (False, True):
                context = {**specials, **conversation, "add_generation_prompt": add}
                cases.append(case(f"{name}/{label}/{int(add)}", name + ".jinja", context, source))

    for name, source, context in OWN:
        entry = case("own/" + name, "", context, source)
        entry["source"] = source
        if "expected" not in entry:
            sys.exit(f"own/{name}: the reference fails: {entry['fails']}")
        cases.append(entry)

    for name, source, context in FAILS:
        entry = case("fails/" + name, "", context, source)
        entry["source"] = source
        if "fails" not in entry:
            sys.exit(f"fails/{name}: the reference renders {entry['expected']!r}")
        cases.append(entry)

    goldens = {
        "made_by": f"gen_goldens.py with transformers {transformers.__version__}, jinja2 {jinja2.__version__}",
        "date": list(DATE),
        "cases": cases,
    }
    with open(os.path.join(args.out, "goldens.json"), "w", encoding="utf-8", newline="\n") as handle:
        json.dump(goldens, handle, ensure_ascii=False, indent=1)
        handle.write("\n")

    failed = sum("fails" in entry for entry in cases)
    print(f"{len(cases)} cases, {failed} that the reference refuses")


if __name__ == "__main__":
    main()

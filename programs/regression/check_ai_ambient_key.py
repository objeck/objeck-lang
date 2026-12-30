#!/usr/bin/env python3
"""
An API key the program did not pass goes to the provider's own host and nowhere else.

Usage: check_ai_ambient_key.py <bin_dir>

The models and embedders of API.AI follow one rule. A model (AnthropicModel, OpenAIChatModel, GeminiModel, OllamaModel) used to take a key from the
environment or a key file for any https address, so a program that pointed a model at a gateway, or at a
mistyped host, sent the provider's key there. The key is now looked up only when the address is the
provider's own: https, that host exactly (in any case), the default port. For any other address the
program passes the key itself; with none the call fails with kind CONFIG and nothing is sent. A program
that gives a credential header of its own gets no key looked up either.

Nothing is contacted. Every child runs with OBJECK_TLS_INSECURE_SKIP_VERIFY=1 and without
OBJECK_TLS_INSECURE_ALLOW_API_KEYS, so a key that is found is refused before anything is sent ("refusing
to use an API key"), and a key that is not found is "no API key". The probe also asks Redactor to scrub a
line that holds the dummy key: a key that was looked up is registered and comes back masked, one that was
never read comes back as it is. The keys are dummies, set in the child's environment only, and the key
files are written into a temporary working directory.
"""
import os, subprocess, sys, tempfile

EXE = ".exe" if os.name == "nt" else ""
SOURCE = """use API.AI;

class AmbientKeyProbe {
\tfunction : Main(args : String[]) ~ Nil {
\t\twhich := args[0];
\t\taddress := args[1];
\t\tsecret := args[2];
\t\tif(which->EndsWith("-embed")) {
\t\t\tEmbed(which, address, secret, args);
\t\t\treturn;
\t\t};
\t\tmodel : AiModel;
\t\tif(which->Equals("anthropic")) {
\t\t\tmodel := AnthropicModel->New("m", Nil);
\t\t}
\t\telse if(which->Equals("openai")) {
\t\t\tmodel := OpenAIChatModel->New("m", Nil);
\t\t}
\t\telse if(which->Equals("gemini")) {
\t\t\tmodel := GeminiModel->New("m", Nil);
\t\t}
\t\telse {
\t\t\tmodel := OllamaModel->New("m");
\t\t};
\t\tif(<>address->Equals("default")) {
\t\t\tendpoint := AiEndpoint->New(address);
\t\t\tif(args->Size() > 4) {
\t\t\t\tendpoint->AddHeader(args[3], args[4]);
\t\t\t};
\t\t\tmodel->SetEndpoint(endpoint);
\t\t};
\t\treply := model->Generate("hi");
\t\tkind := reply->GetKindName();
\t\tattempts := reply->GetAttempts();
\t\tscrubbed := Redactor->Scrub("probe {$secret} probe");
\t\tread := scrubbed->Has(secret) ? "unread" : "read";
\t\t"{$kind}|{$attempts}|{$read}|{$(reply->GetError())}"->PrintLine();
\t}

\tfunction : Embed(which : String, address : String, secret : String, args : String[]) ~ Nil {
\t\tembedder : AiEmbedder;
\t\tif(which->Equals("openai-embed")) {
\t\t\tembedder := OpenAIEmbedder->New("m", Nil);
\t\t}
\t\telse if(which->Equals("gemini-embed")) {
\t\t\tembedder := GeminiEmbedder->New("m", Nil);
\t\t}
\t\telse {
\t\t\tembedder := OllamaEmbedder->New("m");
\t\t};
\t\tif(<>address->Equals("default")) {
\t\t\tendpoint := AiEndpoint->New(address);
\t\t\tif(args->Size() > 4) {
\t\t\t\tendpoint->AddHeader(args[3], args[4]);
\t\t\t};
\t\t\tembedder->SetEndpoint(endpoint);
\t\t};
\t\tmade := embedder->Embed(["hi"]);
\t\tkind := made->GetKindName();
\t\tattempts := made->GetAttempts();
\t\tscrubbed := Redactor->Scrub("probe {$secret} probe");
\t\tread := scrubbed->Has(secret) ? "unread" : "read";
\t\t"{$kind}|{$attempts}|{$read}|{$(made->GetError())}"->PrintLine();
\t}
}
"""

KEYS = ["ANTHROPIC_API_KEY", "OPENAI_API_KEY", "GOOGLE_API_KEY", "GEMINI_API_KEY", "OLLAMA_API_KEY"]
DUMMY = "dummy-ambient-key-7f3a91c2"

# provider, the variable it reads, its key file, its own host and path
PROVIDERS = [
    ("anthropic", "ANTHROPIC_API_KEY", "anthropic_api_key.dat", "api.anthropic.com", "/v1"),
    ("openai", "OPENAI_API_KEY", "openai_api_key.dat", "api.openai.com", "/v1"),
    ("gemini", "GOOGLE_API_KEY", "gemini_api_key.dat", "generativelanguage.googleapis.com", "/v1beta"),
    ("gemini", "GEMINI_API_KEY", "gemini_api_key.dat", "generativelanguage.googleapis.com", "/v1beta"),
]

# the providers that embed: their embedders look keys up as their models do
EMBEDDERS = [(p[0] + "-embed",) + p[1:] for p in PROVIDERS if p[0] != "anthropic"]


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    failures = []

    def check(name, cond, detail=""):
        print("  [%s] %s%s" % ("PASS" if cond else "FAIL", name, "" if cond else "\n         " + detail[-400:]))
        if not cond:
            failures.append(name)

    base = dict(os.environ)
    for name in KEYS + ["OBJECK_TLS_INSECURE_ALLOW_API_KEYS"]:
        base.pop(name, None)
    base["OBJECK_TLS_INSECURE_SKIP_VERIFY"] = "1"
    if "OBJECK_LIB_PATH" not in base:
        base["OBJECK_LIB_PATH"] = os.path.join(os.path.dirname(bin_dir), "lib")

    with tempfile.TemporaryDirectory(prefix="ai-ambient-key-") as top:
        src = os.path.join(top, "probe.obs")
        with open(src, "w", newline="\n") as handle:
            handle.write(SOURCE)
        dest = os.path.join(top, "probe.obe")
        built = subprocess.run([obc, "-src", src, "-lib", "ai_api,llm_util,regex,net,json,cipher,misc", "-dest", dest],
                               cwd=top, env=base, capture_output=True, timeout=300)
        out = (built.stdout + built.stderr).decode("utf-8", "replace")
        check("the probe compiles", built.returncode == 0 and os.path.isfile(dest), out)
        if failures:
            print("\n%d failure(s)" % len(failures))
            return 1

        def probe(which, address, env, cwd, header=None):
            cmd = [obr, dest, which, address, DUMMY] + (list(header) if header else [])
            done = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, timeout=120)
            text = (done.stdout + done.stderr).decode("utf-8", "replace").strip()
            parts = text.split("|", 3)
            return (parts if len(parts) == 4 else ["?", "?", "?", text]), text

        def found(parts):
            return parts[0] == "CONFIG" and parts[1] == "0" and parts[2] == "read" and "refusing to use an API key" in parts[3]

        def none(parts):
            return parts[0] == "CONFIG" and parts[1] == "0" and parts[2] == "unread" and "no API key" in parts[3]

        empty = os.path.join(top, "empty")
        os.makedirs(empty)
        for which, variable, key_file, host, path in PROVIDERS + EMBEDDERS:
            env = dict(base)
            env[variable] = DUMMY
            label = "%s, %s" % (which, variable)

            own = ["default", "https://%s%s" % (host, path), "https://%s%s" % (host.upper(), path),
                   "https://%s:443%s" % (host, path), "HTTPS://%s%s" % (host, path),
                   # the host ends at the first '/', '?' or '#', so a ':' after one is no port
                   "https://%s?region=us:8443" % host, "https://%s#part:8443" % host]
            for address in own:
                parts, text = probe(which, address, env, empty)
                check("%s: found for the provider's own host (%s)" % (label, address), found(parts), text)

            others = ["https://gateway.example.invalid%s" % path,
                      "https://%s.example.invalid%s" % (host, path),
                      "https://%s@other.example.invalid%s" % (host, path),
                      "https://user:%s@other.example.invalid%s" % (host, path),
                      "https://%s:8443%s" % (host, path),
                      "https://x%s%s" % (host, path),
                      "https://other.example.invalid/%s%s" % (host, path),
                      "https://other.example.invalid%s?host=%s" % (path, host),
                      "https://%s.%s" % (host, path),
                      # another host that only mentions the provider's after the '?' or '#'
                      "https://other.example.invalid?user:pass@%s" % host,
                      "https://other.example.invalid#@%s" % host,
                      "https://%s:0443%s" % (host, path),
                      "https://%s:%s" % (host, path),
                      "https://localhost:1%s" % path]
            for address in others:
                parts, text = probe(which, address, env, empty)
                check("%s: not looked up for %s" % (label, address), none(parts), text)
                if which == "openai" and address == others[0]:
                    check("the message says why and how to pass a key",
                          variable in parts[3] and host in parts[3] and "SetKey" in parts[3], text)

            # blanks and a line end around the variable's value are no part of the key
            padded = dict(base)
            padded[variable] = "  %s \r\n" % DUMMY
            parts, text = probe(which, "default", padded, empty)
            check("%s: found with blanks and a line end around it" % label, found(parts), text)

            # a header of the program's that carries the provider's authentication: no key is looked up
            for name in ["Authorization", "x-api-key", "X-Goog-Api-Key", "api-key"]:
                parts, text = probe(which, "https://%s%s" % (host, path), env, empty, (name, "gateway-credential-0001"))
                check("%s: not looked up beside the program's own %s header" % (label, name),
                      parts[0] == "CONFIG" and parts[1] == "0" and parts[2] == "unread", text)
            # a header that only sounds like a credential authenticates nothing: the key is still looked up
            for name in ["Idempotency-Key", "X-Session-Token"]:
                parts, text = probe(which, "https://%s%s" % (host, path), env, empty, (name, "request-0001"))
                check("%s: still found beside an %s header" % (label, name), found(parts), text)
                # and with no key to find, the header does not stand for one on the provider's own host
                parts, text = probe(which, "https://%s%s" % (host, path), base, empty, (name, "request-0001"))
                check("%s: no key and an %s header is no API key" % (label, name), none(parts), text)
            # at another address a gateway's header stands for the key, and none is looked up
            parts, text = probe(which, "https://gateway.example.invalid%s" % path, env, empty, ("X-Auth-Token", "gateway-credential-0002"))
            check("%s: a gateway's X-Auth-Token stands for the key there, and none is looked up" % label,
                  parts[0] == "CONFIG" and parts[1] == "0" and parts[2] == "unread" and "refusing to use an API key" in parts[3], text)

        # a key file in the working directory follows the same rule
        for which, variable, key_file, host, path in PROVIDERS[:3] + EMBEDDERS[:2]:
            held = os.path.join(top, "files-" + which)
            os.makedirs(held)
            with open(os.path.join(held, key_file), "w", newline="\n") as handle:
                handle.write(DUMMY + "\n")
            parts, text = probe(which, "default", base, held)
            check("%s: the key file is read for the provider's own host" % which, found(parts), text)
            # as some editors write it: a byte order mark, blanks, CR LF and a second line
            with open(os.path.join(held, key_file), "wb") as handle:
                handle.write(b"\xef\xbb\xbf  " + DUMMY.encode() + b" \r\nanother line\r\n")
            parts, text = probe(which, "default", base, held)
            check("%s: the key is read without the mark, the blanks and the line end around it" % which, found(parts), text)
            parts, text = probe(which, "https://gateway.example.invalid%s" % path, base, held)
            check("%s: the key file is not read for another host" % which, none(parts), text)
            parts, text = probe(which, "https://%s.example.invalid%s" % (host, path), base, held)
            check("%s: nor for a host that starts like the provider's" % which, none(parts), text)

        # Ollama: a key is wanted by Ollama Cloud alone, and OLLAMA_API_KEY goes nowhere else
        for which in ["ollama", "ollama-embed"]:
            env = dict(base)
            env["OLLAMA_API_KEY"] = DUMMY
            for address in ["https://ollama.com", "https://OLLAMA.com", "https://ollama.com:443", "https://ollama.com/",
                            "https://ollama.com?region=us:8443", "https://ollama.com#part:8443"]:
                parts, text = probe(which, address, env, empty)
                check("%s: found for Ollama Cloud (%s)" % (which, address), found(parts), text)
            # Ollama wants no key, so a call to another host would go out. A header that is a credential is refused
            # before anything is sent while TLS checking is off, which is how these stay local: the key is found for
            # Ollama Cloud beside such a header, and is never read for a host that only looks like it
            header = ("X-Gateway-Token", "gateway-credential-0003")
            parts, text = probe(which, "https://ollama.com", env, empty, header)
            check("%s: found for Ollama Cloud beside a gateway header" % which, found(parts), text)
            for address in ["https://ollama.com.example.invalid", "https://xollama.com", "https://ollama.com:8443",
                            "https://ollama.com@other.example.invalid", "https://other.example.invalid/ollama.com",
                            "https://other.example.invalid?user:pass@ollama.com", "https://other.example.invalid#@ollama.com",
                            "https://ollama.com.", "https://gateway.example.invalid"]:
                parts, text = probe(which, address, env, empty, header)
                check("%s: not looked up for %s" % (which, address),
                      parts[0] == "CONFIG" and parts[1] == "0" and parts[2] == "unread", text)

    print("\n%d failure(s)" % len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

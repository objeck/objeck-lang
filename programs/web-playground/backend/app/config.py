from pydantic_settings import BaseSettings


class Settings(BaseSettings):
    # Local dev mode: runs obc/obr directly (no Docker needed)
    local_dev: bool = False
    obc_path: str = ""
    obr_path: str = ""
    objeck_lib_path: str = ""

    # Docker
    sandbox_image: str = "objeck-sandbox:latest"
    max_execution_time: int = 10
    max_code_size: int = 65536
    max_output_size: int = 65536
    # obc linking the Query.Structured closure (query, net, regex, csv, xml, json,
    # misc, cipher) peaks near 60 MB, and 64m left no room for it. Four runs at
    # once is 512 MB, within the 1 GB host.
    container_memory: str = "128m"
    container_cpus: float = 0.5
    container_pids_limit: int = 32
    tmpfs_size: str = "10m"
    host_tmp_dir: str = "/tmp/playground"

    # obc used to run unbounded inside the container; only obr was wrapped in
    # `timeout`. A source that made the compiler spin ran past container.wait().
    compile_timeout: int = 15

    # Total containers in flight across all callers. The rate limit is per-IP and
    # per-process, so it does not bound this.
    max_concurrent_runs: int = 4

    # Version (displayed in frontend header)
    objeck_version: str = "v2026.12.1"

    # Rate limiting
    rate_limit: str = "10/minute"

    # CORS
    allowed_origins: list[str] = [
        "https://www.objeck.org",
        "https://objeck.org",
        "https://playground.objeck.org",
        "http://localhost:8080",
        "http://localhost:3000",
        "http://127.0.0.1:8080",
    ]

    # Share links
    share_db_path: str = "./data/shares.db"

    # Library policy (server-side enforcement). Users never name libraries: the
    # server reads them off the program's `use` lines (services/libmap.py), checks
    # them against these sets, and links their dependencies.
    #
    # allowed: a program may use these. Each is computation in memory with no OS
    # access. cipher, diags and ml also need their native library in the sandbox
    # image (docker/build-sandbox.sh copies it).
    allowed_libs: set[str] = {
        "gen_collect", "json", "xml", "regex", "cipher", "csv",
        "query", "query_ml", "ml", "ml_lab", "ml_boost", "rag", "ml_vector", "ml_report", "ml_verify", "ml_timeseries", "stats", "plot", "nlp", "nlp_topics", "ai", "math", "misc", "diags",
        "concurrent", "actor", "llm_util",
    }

    # dependency: linked only because an allowed library was built against it.
    # query and misc need net (and net needs cipher), so net.obl must be in the
    # image. A program that names Web.HTTP is still refused, and the container
    # has no network. rag is built over API.AI's embedder and model classes, so
    # ai_api.obl is there too: a program that names API.AI is refused, which
    # leaves it the pipeline with the offline embedder and stub model.
    dependency_libs: set[str] = {"net", "ai_api"}

    # blocked: refused with an explanation. A library in none of the sets is
    # blocked as well, so a new .obl is unavailable until someone decides.
    blocked_libs: set[str] = {
        "net_h2", "net_quic", "net_server", "web_server", "odbc", "query_odbc",
        "query_server", "query_vision", "query_vision_local", "sdl2", "sdl_game", "sdl_gl", "plot_sdl", "lame",
        "json_rpc", "json_stream", "rss", "gemini", "ollama", "openai", "mcp", "mcp_agent", "agent_json", "agent", "actor_agents", "rag_adapters",
        "ai_api_local",
        "inference", "models", "onnx", "opencv", "local_models", "ai_hub", "ml_cnn", "ml_clip", "telemetry",
    }

    model_config = {"env_prefix": "PLAYGROUND_"}


settings = Settings()

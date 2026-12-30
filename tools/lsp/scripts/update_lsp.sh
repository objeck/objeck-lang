#!/bin/bash
set -e

# ============================================================
#  Objeck LSP - Update Script (Linux / macOS)
#
#  Refreshes the self-contained LSP deployment at ~/.objeck-lsp/
#  with updated runtime and server files.
#
#  Usage: ./update_lsp.sh <objeck_install_dir> [lsp_server_dir]
#    objeck_install_dir  Path to Objeck installation
#    lsp_server_dir      Path to LSP server files (default: ../server)
# ============================================================

if [ -z "$1" ]; then
    echo ""
    echo "  Usage: ./update_lsp.sh <objeck_install_dir> [lsp_server_dir]"
    echo ""
    echo "  Arguments:"
    echo "    objeck_install_dir  Path to Objeck installation"
    echo "    lsp_server_dir      Path to LSP server files (default: ../server)"
    echo ""
    echo "  Examples:"
    echo "    User install:    ./update_lsp.sh ~/objeck"
    echo "    System install:  ./update_lsp.sh /usr/local/objeck"
    echo ""
    exit 1
fi

OBJECK_DIR="$1"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SERVER_DIR="${2:-$(dirname "$SCRIPT_DIR")/server}"
LSP_HOME="$HOME/.objeck-lsp"

# validate inputs
if [ ! -f "$OBJECK_DIR/bin/obr" ]; then
    echo "ERROR: Cannot find obr in $OBJECK_DIR/bin/"
    exit 1
fi

if [ ! -f "$SERVER_DIR/objeck_lsp.obe" ]; then
    echo "ERROR: Cannot find objeck_lsp.obe in $SERVER_DIR/"
    exit 1
fi

if [ ! -d "$LSP_HOME" ]; then
    echo "ERROR: $LSP_HOME does not exist. Run install.sh first."
    exit 1
fi

echo ""
echo "========================================"
echo " Objeck LSP - Update"
echo "========================================"
echo ""

# copy the files that exist: a pattern that matches none is not an error (a tree has
# .so or .dylib files, not both, and may have no .pem or .ini), a failed copy still is
copy_if_any() {
    local dest="$1" f
    shift
    for f in "$@"; do
        if [ -f "$f" ]; then replace_file "$f" "$dest"; fi
    done
}

# a running server holds obr and the native libraries: macOS kills a process whose code is
# written over, and Linux refuses to write a running program. It reads the libraries and its
# index too, and must not find one half written. So each new file is copied beside
# the old and renamed over it, which leaves the old file to the server until it ends. It is
# copied into a folder of this run's own: with a name that two runs share, one could rename
# into place what the other was still copying
replace_file() {
    local src="$1" dest="$2${1##*/}" held
    held=$(mktemp -d "$2.update.XXXXXX") || return 1
    if ! cp "$src" "$held/${1##*/}" || ! mv -f "$held/${1##*/}" "$dest"; then
        rm -rf "$held"
        return 1
    fi
    rmdir "$held"
}

# update runtime
echo "[1/3] Updating runtime from $OBJECK_DIR..."
replace_file "$OBJECK_DIR/bin/obr" "$LSP_HOME/bin/"
chmod +x "$LSP_HOME/bin/obr"
if [ -f "$OBJECK_DIR/bin/obd" ]; then
    replace_file "$OBJECK_DIR/bin/obd" "$LSP_HOME/bin/"
    chmod +x "$LSP_HOME/bin/obd"
fi
for f in "$OBJECK_DIR"/lib/*.obl; do replace_file "$f" "$LSP_HOME/lib/"; done
copy_if_any "$LSP_HOME/lib/" "$OBJECK_DIR"/lib/*.pem
copy_if_any "$LSP_HOME/lib/" "$OBJECK_DIR"/lib/*.ini
echo "   Done."

# update native libraries (includes libobjk_diags which has the compiler)
echo "[2/3] Updating native libraries from $OBJECK_DIR..."
if [ -d "$OBJECK_DIR/lib/native" ]; then
    mkdir -p "$LSP_HOME/lib/native"
    for f in "$OBJECK_DIR"/lib/native/*.so "$OBJECK_DIR"/lib/native/*.dylib; do
        if [ -f "$f" ]; then replace_file "$f" "$LSP_HOME/lib/native/"; fi
    done
    echo "   Done."
else
    echo "   Skipped (no native directory found)."
fi

# update server
echo "[3/3] Updating LSP server from $SERVER_DIR..."
replace_file "$SERVER_DIR/objeck_lsp.obe" "$LSP_HOME/"
replace_file "$SERVER_DIR/objk_apis.json" "$LSP_HOME/"
echo "   Done."

echo ""
echo "========================================"
echo " Update complete"
echo "========================================"
echo ""
echo " LSP home: $LSP_HOME"
echo ""

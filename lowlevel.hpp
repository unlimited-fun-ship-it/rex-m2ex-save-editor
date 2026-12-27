#pragma once

// P2-12 low-level inspection for the M2EX/REX save editor.
//
// This module is deliberately independent of the browser transport and of
// main.cpp's CLI code so the Lead can wire it in with a small patch. It reads
// a save, never writes one, and implements the honest subset of m2sav's
// low-level commands that the editor's parsed model can support without a
// full field-level layout catalogue:
//
//   tree       every ranged integrity marker (a "chunk") under the world
//              payload, nested by marker range, with m2sav-compatible
//              offsets/sizes/child counts, --depth/--at/--all and the same
//              collapsing of long runs of childless siblings.
//   decode     offset or /tree-path -> chunk class + the fields the parser
//              actually records at an exact offset. Classes not decoded by
//              the parser are reported as UNKNOWN; raw bytes remain available
//              through the existing --hex command.
//   links      pointer targets grouped by class for the pointer fields the
//              parsed model retains (14 of the 44 pointer fields m2sav reports on the
//              baseline; see work/phase2/lowlevel.md for the omissions).
//   roundtrip  identity check through the no-op save_format edit plus an
//              in-memory 16-byte structural insertion probe that rebases every
//              ranged marker and recomputes the world checksum. The parser is
//              not a field-level serialiser, so this is NOT m2sav's
//              "re-serialise the decoded model"; the output says so.
//
// M2EX ranged-marker saves are supported. REX saves use the legacy single-word
// marker style and are refused with an explicit message rather than guessed.
//
// Nothing here is reachable from the web UI; the only intended caller is the
// CLI dispatch added to main.cpp.

#include <string>

namespace savedit {
namespace lowlevel {

struct CliOptions {
    std::string mode;        // "tree" | "decode" | "roundtrip" | "links"
    std::string path;        // save file
    std::string target;      // decode: offset (0x.. or decimal) or /tree/path
    std::string at;          // tree/roundtrip: optional offset or /tree/path
    std::string class_name;  // decode: expected class (--class)
    long depth = -1;         // tree: levels below the selected node; -1 = 1
    bool all = false;        // tree: list every sibling instead of collapsing
    bool family = false;     // links: accepted for m2sav compatibility (not implemented)
};

// Runs one low-level command, printing to stdout/stderr. Returns the process
// exit code (0 success, 2 bad input/unsupported, 1 verification failure).
// The caller wraps this in its usual try/catch; argument/format errors are
// thrown as std::runtime_error.
int run_cli(const CliOptions& options);

}  // namespace lowlevel
}  // namespace savedit

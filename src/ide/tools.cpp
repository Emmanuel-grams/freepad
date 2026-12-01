#include "tools.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSettings>
#include <QStandardPaths>

namespace tools {
namespace {
QSettings* store = nullptr;
QHash<QString, QString> found;

// languages (;) | tool | command. The first line whose tool is installed is used. {tool} {file} {name} {dir} {exe} {out}
const char* RUN = R"~(
Python|py|{tool} -u {file}
Python|python|{tool} -u {file}
Python|python3|{tool} -u {file}
JavaScript;JavaScript React (JSX)|node|{tool} {file}
JavaScript;JavaScript React (JSX)|bun|{tool} {file}
JavaScript;JavaScript React (JSX)|deno|{tool} run -A {file}
TypeScript;TypeScript React (TSX)|bun|{tool} {file}
TypeScript;TypeScript React (TSX)|deno|{tool} run -A {file}
TypeScript;TypeScript React (TSX)|tsx|{tool} {file}
TypeScript;TypeScript React (TSX)|node|{tool} --experimental-strip-types {file}
PowerShell|pwsh|{tool} -NoProfile -ExecutionPolicy Bypass -File {file}
PowerShell|powershell|{tool} -NoProfile -ExecutionPolicy Bypass -File {file}
MS-DOS Batch|cmd|{tool} /c {file}
Bash;Zsh;Ion Shell|bash|{tool} {file}
Zsh|zsh|{tool} {file}
Fish|fish|{tool} {file}
Nushell|nu|{tool} {file}
Elvish|elvish|{tool} {file}
Xonsh|xonsh|{tool} {file}
Tcsh|tcsh|{tool} {file}
C;ANSI C89|gcc|{tool} {file} -o {exe} -lm && {exe}
C;ANSI C89|clang|{tool} {file} -o {exe} && {exe}
C;ANSI C89|cl|{tool} /nologo {file} /Fe:{exe} && {exe}
C;ANSI C89|tcc|{tool} -run {file}
C;ANSI C89|zig|{tool} cc {file} -o {exe} && {exe}
C++;ISO C++|g++|{tool} -std=c++20 {file} -o {exe} && {exe}
C++;ISO C++|clang++|{tool} -std=c++20 {file} -o {exe} && {exe}
C++;ISO C++|cl|{tool} /nologo /std:c++20 /EHsc {file} /Fe:{exe} && {exe}
C++;ISO C++|zig|{tool} c++ -std=c++20 {file} -o {exe} && {exe}
Objective-C;Objective-C++|clang|{tool} {file} -o {exe} && {exe}
CUDA|nvcc|{tool} {file} -o {exe} && {exe}
ISPC|ispc|{tool} {file} -o {out}.obj
C#|dotnet|{tool} run {file}
C#|csc|{tool} /nologo /out:{exe} {file} && {exe}
FSharp|dotnet|{tool} fsi {file}
Visual Basic .NET|vbc|{tool} /nologo /out:{exe} {file} && {exe}
VBScript|cscript|{tool} //nologo {file}
Java|java|{tool} {file}
Kotlin|kotlinc|{tool} {file} -include-runtime -d {out}.jar && java -jar {out}.jar
Kotlin|kotlin|{tool} {file}
Scala|scala|{tool} {file}
Scala|scala-cli|{tool} run {file}
Groovy|groovy|{tool} {file}
Clojure|clojure|{tool} -M {file}
Clojure|bb|{tool} {file}
Go|go|{tool} run {file}
Rust|rustc|{tool} {file} -o {exe} && {exe}
Swift|swift|{tool} {file}
Dart|dart|{tool} run {file}
Ruby|ruby|{tool} {file}
PHP (HTML);PHP/PHP|php|{tool} {file}
Perl|perl|{tool} {file}
Raku|raku|{tool} {file}
Lua|lua|{tool} {file}
Lua|luajit|{tool} {file}
Lua|lua54|{tool} {file}
Luau|luau|{tool} {file}
Luau|lune|{tool} run {file}
Teal|tl|{tool} run {file}
MoonScript|moon|{tool} {file}
Fennel|fennel|{tool} {file}
R Script|Rscript|{tool} {file}
R Markdown;Quarto|quarto|{tool} render {file}
Julia|julia|{tool} {file}
Matlab|matlab|{tool} -batch "run('{path}')"
Matlab;Octave|octave|{tool} --no-gui {file}
Haskell|runghc|{tool} {file}
Haskell|stack|{tool} runghc {file}
Objective Caml|ocaml|{tool} {file}
ReScript|rescript|{tool}
Reason|refmt|{tool} {file}
SML|sml|{tool} {file}
SML|poly|{tool} --script {file}
Elixir|elixir|{tool} {file}
Erlang|escript|{tool} {file}
Gleam|gleam|{tool} run
Elm|elm|{tool} make {file} --output={out}.html
PureScript|spago|{tool} run
Idris;Idris 2|idris2|{tool} --exec main {file}
Agda|agda|{tool} {file}
Lean|lean|{tool} --run {file}
Coq|coqc|{tool} {file}
Isabelle|isabelle|{tool} process -T {name}
Dafny|dafny|{tool} run {file}
F*|fstar|{tool} {file}
SMT-LIB|z3|{tool} {file}
SMT-LIB|cvc5|{tool} {file}
TLA+|tlc|{tool} {file}
Promela|spin|{tool} {file}
Alloy|alloy|{tool} exec {file}
Common Lisp|sbcl|{tool} --script {file}
Common Lisp|clisp|{tool} {file}
Scheme|guile|{tool} {file}
Scheme|chez|{tool} --script {file}
Scheme|gosh|{tool} {file}
Racket|racket|{tool} {file}
Hy|hy|{tool} {file}
Janet|janet|{tool} {file}
Prolog|swipl|{tool} -g halt {file}
Logtalk|swilgt|{tool} {file}
Mercury|mmc|{tool} --make {name} && {name}
Curry|pakcs|{tool} :load {name} :eval main :quit
Zig|zig|{tool} run {file}
Nim|nim|{tool} compile --run --hints:off -o:{exe} {file}
Crystal|crystal|{tool} run {file}
V|v|{tool} run {file}
Odin|odin|{tool} run {file} -file
D|rdmd|{tool} {file}
D|dmd|{tool} -run {file}
D|ldc2|{tool} -run {file}
Mojo|mojo|{tool} run {file}
Hare|hare|{tool} run {file}
C3|c3c|{tool} compile-run {file}
Jai|jai|{tool} {file}
Beef|BeefBuild|{tool} -run
Carbon|carbon|{tool} compile {file}
Vale|valec|{tool} build {file}
Roc|roc|{tool} run {file}
Koka|koka|{tool} -e {file}
Grain|grain|{tool} {file}
Inko|inko|{tool} run {file}
Lobster|lobster|{tool} {file}
Bend|bend|{tool} run {file}
Kind|kind|{tool} run {file}
Flix|flix|{tool} run {file}
Pony|ponyc|{tool} . && {name}
Vala|vala|{tool} {file}
Haxe|haxe|{tool} --main {name} --interp
Chapel|chpl|{tool} {file} -o {exe} && {exe}
Ballerina|bal|{tool} run {file}
Motoko|moc|{tool} -r {file}
Wren|wren_cli|{tool} {file}
Squirrel|sq|{tool} {file}
Ring|ring|{tool} {file}
Golo|golo|{tool} golo --files {file}
Io|io|{tool} {file}
Factor|factor|{tool} {file}
Smalltalk|gst|{tool} {file}
Red|red|{tool} {file}
Rebol|r3|{tool} {file}
APL|dyalogscript|{tool} {file}
APL|apl|{tool} --script -f {file}
BQN|bqn|{tool} {file}
BQN|cbqn|{tool} {file}
Uiua|uiua|{tool} run {file}
J|jconsole|{tool} {file}
k;q|q|{tool} {file}
Brainfuck|bf|{tool} {file}
Befunge|befunge|{tool} {file}
Whitespace|wspace|{tool} {file}
LOLCODE|lci|{tool} {file}
Ada|gnatmake|{tool} {file} -o {exe} && {exe}
Fortran (Free Format);Fortran (Fixed Format)|gfortran|{tool} {file} -o {exe} && {exe}
COBOL|cobc|{tool} -x -j {file}
Pascal|fpc|{tool} -o{exe} {file} && {exe}
FreeBASIC|fbc|{tool} -x {exe} {file} && {exe}
PureBasic|pbcompiler|{tool} {file} /EXE {exe} && {exe}
Modula-2|gm2|{tool} {file} -o {exe} && {exe}
Eiffel|ec|{tool} {file}
Simula|cim|{tool} {file}
ALGOL 68|a68g|{tool} {file}
SNOBOL|snobol4|{tool} {file}
Icon|icont|{tool} {file} -x
REXX|rexx|{tool} {file}
ABAP|abap|{tool} {file}
ANS-Forth94|gforth|{tool} {file} -e bye
Tcl/Tk|tclsh|{tool} {file}
Expect|expect|{tool} {file}
AWK|gawk|{tool} -f {file}
AWK|awk|{tool} -f {file}
sed|sed|{tool} -f {file}
CoffeeScript|coffee|{tool} {file}
AutoHotKey|AutoHotkey|{tool} {file}
AutoHotKey|AutoHotkey64|{tool} {file}
Godot|godot|{tool} --headless --script {file}
GameMaker Language|igor|{tool} {file}
Processing|processing|{tool} cli --sketch={dir} --run
Arduino|arduino-cli|{tool} compile {dir}
SuperCollider|sclang|{tool} {file}
ChucK|chuck|{tool} {file}
Csound|csound|{tool} {file}
Faust|faust|{tool} {file}
LilyPond|lilypond|{tool} {file}
Intel x86 (NASM)|nasm|{tool} -f win64 {file} -o {out}.obj && gcc {out}.obj -o {exe} && {exe}
GNU Assembler|gcc|{tool} {file} -o {exe} && {exe}
WebAssembly Text|wasmtime|{tool} {file}
WebAssembly Text|wat2wasm|{tool} {file} -o {out}.wasm
LLVM|lli|{tool} {file}
Verilog;SystemVerilog|iverilog|{tool} -g2012 -o {out}.vvp {file} && vvp {out}.vvp
VHDL|ghdl|{tool} -c {file} -e {name}
Spice|ngspice|{tool} -b {file}
Bluespec|bsc|{tool} -verilog {file}
GLSL|glslangValidator|{tool} {file}
HLSL|dxc|{tool} -T lib_6_3 {file}
WGSL|naga|{tool} {file}
Solidity|solc|{tool} --bin {file}
Vyper;Viper|vyper|{tool} {file}
Move|aptos|{tool} move compile
Cairo|scarb|{tool} build
SQL|sqlite3|{tool} :memory: ".read {path}"
SQL (PostgreSQL)|psql|{tool} -f {file}
SQL (MySQL)|mysql|{tool} -e "source {path}"
SQL|duckdb|{tool} -c ".read {path}"
PRQL|prqlc|{tool} compile {file}
Makefile|make|{tool} -f {file}
Makefile|mingw32-make|{tool} -f {file}
CMake|cmake|{tool} -P {file}
Ninja|ninja|{tool} -f {file}
Meson|meson|{tool} setup build
Just|just|{tool} --justfile {file}
Dockerfile|docker|{tool} build -f {file} {dir}
Earthfile|earthly|{tool} +all
Terraform|terraform|{tool} -chdir={dir} validate
Bicep|bicep|{tool} build {file}
HCL|packer|{tool} validate {file}
Nix|nix-instantiate|{tool} --eval {file}
Jsonnet|jsonnet|{tool} {file}
Dhall|dhall|{tool} --file {file}
Pkl|pkl|{tool} eval {file}
Nickel|nickel|{tool} export {file}
CUE|cue|{tool} eval {file}
Rego|opa|{tool} eval -d {file} data
Starlark|starlark|{tool} {file}
Snakemake|snakemake|{tool} -s {file} -c1
Nextflow|nextflow|{tool} run {file}
WDL|miniwdl|{tool} check {file}
Robot|robot|{tool} {file}
NSIS|makensis|{tool} {file}
InnoSetup|ISCC|{tool} {file}
LaTeX|tectonic|{tool} {file}
LaTeX|pdflatex|{tool} -interaction=nonstopmode {file}
Typst|typst|{tool} compile {file}
AsciiDoc|asciidoctor|{tool} {file}
reStructuredText|rst2html|{tool} {file} {out}.html && start "" {out}.html
dot|dot|{tool} -Tpng {file} -o {out}.png && start "" {out}.png
D2|d2|{tool} {file} {out}.svg && start "" {out}.svg
Mermaid|mmdc|{tool} -i {file} -o {out}.svg && start "" {out}.svg
Gnuplot|gnuplot|{tool} -p {file}
PostScript|gswin64c|{tool} {file}
OpenSCAD|openscad|{tool} {file}
POV-Ray|povray|{tool} {file}
Metapost/Metafont|mpost|{tool} {file}
Mathematica|wolframscript|{tool} -file {file}
Maxima|maxima|{tool} -b {file}
GAP|gap|{tool} {file}
Stan|stanc|{tool} {file}
SAS|sas|{tool} {file}
Stata|stata|{tool} -b do {file}
scilab|scilab-cli|{tool} -f {file} -quit
Lex/Flex|flex|{tool} {file}
Yacc/Bison|bison|{tool} {file}
ANTLR|antlr4|{tool} {file}
Protobuf|protoc|{tool} --proto_path={dir} --descriptor_set_out={out}.pb {file}
Thrift|thrift|{tool} --gen py -o {dir} {file}
GraphQL|graphql|{tool} {file}
YARA|yara|{tool} -C {file}
Zeek|zeek|{tool} {file}
OpenQASM|qiskit|{tool} {file}
Q#|qsc|{tool} {file}
QML|qml|{tool} {file}
Slint|slint-viewer|{tool} {file}
Vue;Svelte;Astro|npm|{tool} run dev
)~";

// languages (;) | program and arguments | LSP language id (optional)
const char* LSP = R"~(
Python|basedpyright-langserver --stdio|python
Python|pyright-langserver --stdio|python
Python|pylsp|python
Python|jedi-language-server|python
Python|ruff server|python
JavaScript|typescript-language-server --stdio|javascript
JavaScript React (JSX)|typescript-language-server --stdio|javascriptreact
TypeScript|typescript-language-server --stdio|typescript
TypeScript React (TSX)|typescript-language-server --stdio|typescriptreact
JavaScript;TypeScript|vtsls --stdio|typescript
JavaScript;TypeScript|deno lsp|typescript
C;ANSI C89|clangd|c
C++;ISO C++|clangd|cpp
CUDA|clangd|cuda
Objective-C|clangd|objective-c
Objective-C++|clangd|objective-cpp
Rust|rust-analyzer|rust
Go|gopls|go
Java|jdtls|java
Kotlin|kotlin-lsp --stdio|kotlin
Kotlin|kotlin-language-server|kotlin
Scala|metals|scala
Groovy|groovy-language-server|groovy
Clojure|clojure-lsp|clojure
C#|csharp-ls|csharp
C#|roslyn-language-server --stdio|csharp
C#|OmniSharp -lsp|csharp
FSharp|fsautocomplete|fsharp
Ruby|ruby-lsp|ruby
Ruby|solargraph stdio|ruby
PHP (HTML);PHP/PHP|intelephense --stdio|php
PHP (HTML);PHP/PHP|phpactor language-server|php
Perl|perlnavigator --stdio|perl
Lua|lua-language-server|lua
Luau|luau-lsp lsp|luau
Teal|teal-language-server|teal
Fennel|fennel-ls|fennel
Bash;Zsh|bash-language-server start|shellscript
Fish|fish-lsp start|fish
Nushell|nu --lsp|nushell
HTML|vscode-html-language-server --stdio|html
CSS|vscode-css-language-server --stdio|css
SCSS|vscode-css-language-server --stdio|scss
LESSCSS|vscode-css-language-server --stdio|less
JSON;JSONC|vscode-json-language-server --stdio|json
YAML|yaml-language-server --stdio|yaml
TOML|taplo lsp stdio|toml
XML|lemminx|xml
Markdown|marksman server|markdown
Vue|vue-language-server --stdio|vue
Svelte|svelteserver --stdio|svelte
Astro|astro-ls --stdio|astro
GraphQL|graphql-lsp server -m stream|graphql
SQL;SQL (PostgreSQL);SQL (MySQL)|sqls|sql
SQL|sql-language-server up --method stdio|sql
Dockerfile|docker-langserver --stdio|dockerfile
Terraform;HCL|terraform-ls serve|terraform
Bicep|bicep-langserver|bicep
Nix|nil|nix
Nix|nixd|nix
CMake|cmake-language-server|cmake
CMake|neocmakelsp stdio|cmake
Makefile|autotools-language-server|makefile
Meson|mesonlsp --lsp|meson
Haskell|haskell-language-server-wrapper --lsp|haskell
Objective Caml|ocamllsp|ocaml
ReScript|rescript-language-server --stdio|rescript
Elixir|elixir-ls|elixir
Elixir|expert --stdio|elixir
Erlang|elp server|erlang
Erlang|erlang_ls|erlang
Gleam|gleam lsp|gleam
Elm|elm-language-server|elm
PureScript|purescript-language-server --stdio|purescript
Idris;Idris 2|idris2-lsp|idris2
Lean|lake serve|lean4
Coq|coq-lsp|coq
Dafny|dafny server|dafny
Zig|zls|zig
Nim|nimlangserver|nim
Crystal|crystalline|crystal
V|v-analyzer|v
Odin|ols|odin
D|serve-d|d
Mojo|mojo-lsp-server|mojo
Swift|sourcekit-lsp|swift
Dart|dart language-server|dart
Julia|julia --startup-file=no -e "using LanguageServer; runserver()"|julia
R Script;R Markdown|R --no-echo -e languageserver::run()|r
Matlab|matlab-language-server --stdio|matlab
Fortran (Free Format);Fortran (Fixed Format)|fortls|fortran
Ada|ada_language_server|ada
Pascal|pasls|pascal
COBOL|cobol-language-support|cobol
Common Lisp|cl-lsp|lisp
Racket|racket -l racket-langserver|racket
Prolog|swipl -g use_module(library(lsp_server)). -g main -t halt -- stdio|prolog
Vala|vala-language-server|vala
Haxe|haxe-language-server|haxe
Ballerina|bal start-language-server|ballerina
Solidity|nomicfoundation-solidity-language-server --stdio|solidity
Solidity|solc --lsp|solidity
Cairo|scarb cairo-language-server|cairo
Move|move-analyzer|move
Motoko|motoko-lsp|motoko
GLSL|glsl_analyzer|glsl
WGSL|wgsl-analyzer|wgsl
HLSL|shader-language-server --stdio|hlsl
Verilog;SystemVerilog|verible-verilog-ls|systemverilog
VHDL|vhdl_ls|vhdl
Intel x86 (NASM);GNU Assembler|asm-lsp|asm
LaTeX;BibTeX|texlab|latex
Typst|tinymist|typst
Protobuf|buf beta lsp|proto
Thrift|thriftls|thrift
Jsonnet|jsonnet-language-server|jsonnet
Pkl|pkl-lsp|pkl
CUE|cue lsp|cue
Rego|regols|rego
Nickel|nls|nickel
Starlark|starpls server|starlark
QML|qmlls|qml
Slint|slint-lsp|slint
Koka|koka --language-server|koka
Roc|roc_language_server|roc
Grain|grain lsp|grain
Flix|flix lsp|flix
Uiua|uiua lsp|uiua
Just|just-lsp|just
Robot|robotframework_ls|robotframework
AWK|awk-language-server|awk
Helm|helm_ls serve|helm
Ansible|ansible-language-server --stdio|yaml.ansible
Perl|pls|perl
Raku|raku-navigator --stdio|raku
)~";

const QHash<QString, QString>& hints() {
    static const QHash<QString, QString> h = {
        {"py", "winget install Python.Python.3.13"}, {"python", "winget install Python.Python.3.13"}, {"node", "winget install OpenJS.NodeJS.LTS"},
        {"bun", "winget install Oven-sh.Bun"}, {"deno", "winget install DenoLand.Deno"}, {"npm", "winget install OpenJS.NodeJS.LTS"},
        {"gcc", "winget install BrechtSanders.WinLibs.POSIX.UCRT"}, {"g++", "winget install BrechtSanders.WinLibs.POSIX.UCRT"}, {"gfortran", "winget install BrechtSanders.WinLibs.POSIX.UCRT"},
        {"clang", "winget install LLVM.LLVM"}, {"clang++", "winget install LLVM.LLVM"}, {"clangd", "winget install LLVM.clangd"}, {"dotnet", "winget install Microsoft.DotNet.SDK.10"},
        {"java", "winget install EclipseAdoptium.Temurin.21.JDK"}, {"go", "winget install GoLang.Go"}, {"rustc", "winget install Rustlang.Rustup"}, {"ruby", "winget install RubyInstallerTeam.RubyWithDevKit.3.4"},
        {"php", "winget install PHP.PHP.8.4"}, {"perl", "winget install StrawberryPerl.StrawberryPerl"}, {"lua", "winget install DEVCOM.Lua"}, {"Rscript", "winget install RProject.R"},
        {"julia", "winget install Julialang.Julia"}, {"swift", "winget install Swift.Toolchain"}, {"dart", "winget install Google.DartSDK"}, {"zig", "winget install zig.zig"},
        {"nim", "winget install nim.nim"}, {"elixir", "winget install Elixir.Elixir"}, {"racket", "winget install Racket.Racket"}, {"swipl", "winget install SWI-Prolog.SWI-Prolog"},
        {"nu", "winget install Nushell.Nushell"}, {"pwsh", "winget install Microsoft.PowerShell"}, {"sqlite3", "winget install SQLite.SQLite"}, {"duckdb", "winget install DuckDB.cli"},
        {"octave", "winget install GNU.Octave"}, {"godot", "winget install GodotEngine.GodotEngine"}, {"terraform", "winget install Hashicorp.Terraform"}, {"docker", "winget install Docker.DockerDesktop"},
        {"cmake", "winget install Kitware.CMake"}, {"ninja", "winget install Ninja-build.Ninja"}, {"make", "winget install ezwinports.make"}, {"typst", "winget install Typst.Typst"},
        {"dot", "winget install Graphviz.Graphviz"}, {"nasm", "winget install NASM.NASM"}, {"ghc", "winget install Haskell.GHCup"}, {"runghc", "winget install Haskell.GHCup"},
        {"AutoHotkey", "winget install AutoHotkey.AutoHotkey"}, {"gnuplot", "winget install gnuplot.gnuplot"}, {"openscad", "winget install OpenSCAD.OpenSCAD"}, {"just", "winget install Casey.Just"},
        {"fpc", "winget install FreePascal.FreePascalCompiler"}, {"crystal", "winget install CrystalLang.Crystal"}, {"gleam", "winget install Gleam.Gleam"}, {"groovy", "winget install Apache.Groovy.4"},
        {"basedpyright-langserver", "pip install basedpyright"}, {"pyright-langserver", "pip install pyright"}, {"pylsp", "pip install python-lsp-server"},
        {"typescript-language-server", "npm install -g typescript typescript-language-server"}, {"rust-analyzer", "rustup component add rust-analyzer"}, {"gopls", "go install golang.org/x/tools/gopls@latest"},
        {"csharp-ls", "dotnet tool install -g csharp-ls"}, {"fsautocomplete", "dotnet tool install -g fsautocomplete"}, {"ruby-lsp", "gem install ruby-lsp"}, {"intelephense", "npm install -g intelephense"},
        {"lua-language-server", "winget install LuaLS.lua-language-server"}, {"bash-language-server", "npm install -g bash-language-server"}, {"vscode-html-language-server", "npm install -g vscode-langservers-extracted"},
        {"vscode-css-language-server", "npm install -g vscode-langservers-extracted"}, {"vscode-json-language-server", "npm install -g vscode-langservers-extracted"}, {"yaml-language-server", "npm install -g yaml-language-server"},
        {"taplo", "cargo install taplo-cli --features lsp"}, {"marksman", "winget install Artempyanykh.Marksman"}, {"vue-language-server", "npm install -g @vue/language-server"}, {"svelteserver", "npm install -g svelte-language-server"},
        {"zls", "winget install zigtools.zls"}, {"texlab", "cargo install texlab"}, {"cmake-language-server", "pip install cmake-language-server"}, {"fortls", "pip install fortls"}, {"docker-langserver", "npm install -g dockerfile-language-server-nodejs"},
        {"ocamllsp", "opam install ocaml-lsp-server"}, {"haskell-language-server-wrapper", "ghcup install hls"}, {"jdtls", "scoop install jdtls"}, {"terraform-ls", "winget install Hashicorp.TerraformLS"}};
    return h;
}

struct RunRow {
    QString tool, cmd;
};

const QHash<QString, QVector<RunRow>>& runTable() {
    static const QHash<QString, QVector<RunRow>> t = [] {
        QHash<QString, QVector<RunRow>> h;
        for (const QString& line : QString::fromUtf8(RUN).split('\n', Qt::SkipEmptyParts)) {
            const QStringList p = line.split('|');
            if (p.size() < 3) continue;
            for (const QString& l : p[0].split(';')) h[l].append({p[1], p.mid(2).join('|')});
        }
        return h;
    }();
    return t;
}

struct LspRow {
    QString cmd, id;
};

const QHash<QString, QVector<LspRow>>& lspTable() {
    static const QHash<QString, QVector<LspRow>> t = [] {
        QHash<QString, QVector<LspRow>> h;
        for (const QString& line : QString::fromUtf8(LSP).split('\n', Qt::SkipEmptyParts)) {
            const QStringList p = line.split('|');
            if (p.size() < 2) continue;
            for (const QString& l : p[0].split(';')) h[l].append({p[1], p.value(2)});
        }
        return h;
    }();
    return t;
}

QString q(const QString& s) { return s.contains(' ') || s.contains('&') || s.contains('(') ? "\"" + s + "\"" : s; }

QString expand(QString cmd, const QString& tool, const QString& file) {
    const QFileInfo fi(file);
    const QString tmp = QDir::tempPath() + "/Freepad";
    QDir().mkpath(tmp);
    const QString out = QDir::toNativeSeparators(tmp + "/" + fi.completeBaseName());
    cmd.replace("{tool}", q(QDir::toNativeSeparators(tool)));
    cmd.replace("{file}", q(QDir::toNativeSeparators(file)));
    cmd.replace("{path}", QDir::fromNativeSeparators(file));
    cmd.replace("{name}", fi.completeBaseName());
    cmd.replace("{dir}", q(QDir::toNativeSeparators(fi.absolutePath())));
    cmd.replace("{exe}", q(out + ".exe"));
    cmd.replace("{out}", q(out));
    return cmd;
}
}  // namespace

void setSettings(QSettings* qs) { store = qs; }

QString custom(const QString& kind, const QString& lang) {
    return store ? store->value(kind + "/" + QString(lang).replace('/', '_')).toString() : QString();
}

void setCustom(const QString& kind, const QString& lang, const QString& value) {
    if (!store) return;
    const QString key = kind + "/" + QString(lang).replace('/', '_');
    if (value.trimmed().isEmpty()) store->remove(key);
    else store->setValue(key, value.trimmed());
}

void forget() { found.clear(); }

QString find(const QString& exe) {
    auto it = found.constFind(exe);
    if (it != found.constEnd()) return *it;
    const QString home = QDir::homePath();
    static const QStringList extra = [] {
        const QString h = QDir::homePath(), la = qEnvironmentVariable("LOCALAPPDATA"), ad = qEnvironmentVariable("APPDATA"), pf = qEnvironmentVariable("ProgramFiles");
        QStringList l = {ad + "/npm", h + "/.cargo/bin", h + "/go/bin", h + "/.dotnet/tools", h + "/scoop/shims", h + "/.bun/bin", h + "/.deno/bin", h + "/.local/bin",
                         la + "/Microsoft/WinGet/Links", pf + "/LLVM/bin", pf + "/Git/cmd", pf + "/Git/bin", pf + "/nodejs", pf + "/Go/bin", pf + "/Inno Setup 6", la + "/Programs/Inno Setup 7"};
        for (const QString& base : {la + "/Programs/Python", ad + "/Python"})
            for (const QString& d : QDir(base).entryList({"Python*"}, QDir::Dirs)) l << base + "/" + d << base + "/" + d + "/Scripts";
        return l;
    }();
    QString p = QStandardPaths::findExecutable(exe);
    // Windows' placeholder "python" that only opens the Store
    if (p.contains("WindowsApps", Qt::CaseInsensitive) && QFileInfo(p).size() == 0) p.clear();
    if (p.isEmpty()) p = QStandardPaths::findExecutable(exe, extra);
    found.insert(exe, p);
    return p;
}

QString installHint(const QString& tool) { return hints().value(tool); }

bool canRun(const QString& lang) {
    if (lang == "HTML" || lang == "XHTML" || lang == "SVG" || !custom("run", lang).isEmpty()) return true;
    return runTable().contains(lang);
}

QString runTemplate(const QString& lang) {
    const QString c = custom("run", lang);
    if (!c.isEmpty()) return c;
    const auto rows = runTable().value(lang);
    for (auto& r : rows)
        if (!find(r.tool).isEmpty()) return QString(r.cmd).replace("{tool}", r.tool);
    return rows.isEmpty() ? QString() : QString(rows.first().cmd).replace("{tool}", rows.first().tool);
}

Run runFor(const QString& lang, const QString& file) {
    Run r;
    const QString c = custom("run", lang);
    if (!c.isEmpty()) {
        r.command = expand(c, {}, file);
        r.custom = r.known = true;
        return r;
    }
    if (lang == "HTML" || lang == "XHTML") {
        r.openInBrowser = r.known = true;
        return r;
    }
    const auto rows = runTable().value(lang);
    r.known = !rows.isEmpty();
    for (auto& row : rows) {
        const QString tool = find(row.tool);
        if (tool.isEmpty()) continue;
        r.tool = row.tool;
        r.command = expand(row.cmd, tool, file);
        return r;
    }
    if (!rows.isEmpty()) r.tool = rows.first().tool;
    return r;
}

Server serverFor(const QString& lang) {
    Server s;
    auto split = [](const QString& cmd) {
        QStringList out;
        QString cur;
        bool quoted = false;
        for (QChar c : cmd) {
            if (c == '"') quoted = !quoted;
            else if (c == ' ' && !quoted) {
                if (!cur.isEmpty()) out << cur;
                cur.clear();
            } else cur += c;
        }
        if (!cur.isEmpty()) out << cur;
        return out;
    };
    const QString c = custom("lsp", lang);
    if (c == "off") return s;
    QStringList commands;
    if (!c.isEmpty()) commands << c;
    else
        for (auto& r : lspTable().value(lang)) commands << r.cmd;
    for (auto& cmd : commands) {
        QStringList parts = split(cmd);
        if (parts.isEmpty()) continue;
        const QString p = QFileInfo(parts[0]).isAbsolute() ? (QFileInfo::exists(parts[0]) ? parts[0] : QString()) : find(parts[0]);
        if (p.isEmpty()) continue;
        s.name = QFileInfo(parts[0]).completeBaseName();
        s.program = p;
        s.args = parts.mid(1);
        // npm's wrappers are batch files
        if (p.endsWith(".cmd", Qt::CaseInsensitive) || p.endsWith(".bat", Qt::CaseInsensitive)) {
            s.args.prepend(p);
            s.args.prepend("/c");
            s.program = "cmd.exe";
        }
        return s;
    }
    if (!commands.isEmpty()) s.missing = split(commands.first()).value(0);
    return s;
}

QString languageId(const QString& lang) {
    const auto rows = lspTable().value(lang);
    if (!rows.isEmpty() && !rows.first().id.isEmpty()) return rows.first().id;
    return lang.toLower().remove(' ');
}
}  // namespace tools

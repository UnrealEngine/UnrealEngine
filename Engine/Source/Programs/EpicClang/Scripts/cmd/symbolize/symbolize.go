// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// symbolize turns an EpicClang crash backtrace into human-readable function
// names and source locations, using the PDBs in the intermediate build
// directory.
//
// The compiler binaries deployed to P4 ship without debug symbols, so when
// EpicClang-cl.exe crashes it prints only a list of module offsets:
//
//	0x00007FF7014EFFBD, ...\EpicClang-cl.exe(0x00007FF6FEC40000) + 0x28AFFBD byte(s)
//
// Because the toolchain is built reproducibly, the binary in the intermediate
// build tree is byte-identical to the deployed one, so its PDB describes the
// same addresses. This tool reads each frame's module offset, adds the object
// file's preferred image base to recover the virtual address, and feeds the
// result to llvm-symbolizer.
//
// Usage:
//
//	symbolize.bat [flags] [crash-file]    (or ./symbolize.sh on Linux/macOS)
//
// The crash text is read from crash-file, or from stdin when no file is given.
// Lines that are not stack frames (headers, the exception code, the final
// error line) are passed through unchanged.
package main

import (
	"bufio"
	"bytes"
	"debug/pe"
	"encoding/json"
	"flag"
	"fmt"
	"os"
	"os/exec"
	"path"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"

	"epicgames.com/epicclang/Scripts/utils/fs"
	"epicgames.com/epicclang/Scripts/utils/platform"
	"epicgames.com/epicclang/Scripts/utils/term"
	"epicgames.com/epicclang/Scripts/utils/uepaths"
)

// frameRe matches a single crash backtrace line of the form:
//
//	0x<addr>, <module path>(0x<base>) + 0x<offset> byte(s)[, <trailer>]
//
// The trailer, when present, is the crash reporter's own best-effort symbol
// (available for system DLLs such as KERNEL32); it is preserved verbatim.
var frameRe = regexp.MustCompile(`^(0x[0-9A-Fa-f]+), (.+?)\((0x[0-9A-Fa-f]+)\) \+ (0x[0-9A-Fa-f]+) byte\(s\)(.*)$`)

// moduleArchRe pulls the LLVM version and host architecture out of a deployed
// module path such as ".../Engine/Binaries/Win64/EpicClang/23/bin/x64/EpicClang-cl.exe".
var moduleArchRe = regexp.MustCompile(`(?i)/EpicClang/(\d+)/bin/([^/]+)/`)

// deployedToBuildBinary maps a deployed compiler binary name to the name of the
// binary in the intermediate clang build tree whose PDB describes it. The
// deployed EpicClang-cl.exe is a byte-identical copy of clang.exe, which is the
// binary the clang.pdb belongs to, so it symbolizes against clang.exe. The same
// holds for the LLVM tool aliases: llvm-strip.exe is a copy of llvm-objcopy.exe
// and llvm-readelf.exe a copy of llvm-readobj.exe, and only the originals have
// a PDB of their own.
var deployedToBuildBinary = map[string]string{
	"EpicClang-cl.exe":    "clang.exe",
	"EpicClangd.exe":      "clangd.exe",
	"ld.lld.exe":          "ld.lld.exe",
	"lld-link.exe":        "lld-link.exe",
	"llvm-ar.exe":         "llvm-ar.exe",
	"llvm-cov.exe":        "llvm-cov.exe",
	"llvm-dwp.exe":        "llvm-dwp.exe",
	"llvm-objcopy.exe":    "llvm-objcopy.exe",
	"llvm-objdump.exe":    "llvm-objdump.exe",
	"llvm-pdbutil.exe":    "llvm-pdbutil.exe",
	"llvm-profdata.exe":   "llvm-profdata.exe",
	"llvm-readelf.exe":    "llvm-readobj.exe",
	"llvm-readobj.exe":    "llvm-readobj.exe",
	"llvm-strip.exe":      "llvm-objcopy.exe",
	"llvm-symbolizer.exe": "llvm-symbolizer.exe",
}

func main() {
	term.EnableColors()
	if err := run(); err != nil {
		fmt.Fprintln(os.Stderr, term.Paint(term.Red, "error: "+err.Error()))
		os.Exit(1)
	}
}

func run() error {
	flag.Usage = func() {
		fmt.Fprint(flag.CommandLine.Output(), `EpicClang crash symbolizer

usage:

  symbolize.bat [flags] [crash-file]    (or ./symbolize.sh)

Reads an EpicClang crash backtrace (from crash-file, or stdin if omitted) and
prints it with each frame resolved to a function and source location, using the
PDBs in the intermediate build directory. The intermediate build must be the
one that produced the crashing binary (same source), or the resolved locations
will be wrong.

flags:

`)
		flag.PrintDefaults()
	}
	versionFlag := flag.Int("version", 0, "LLVM version to symbolize against (0 = detect from the crash)")
	flavorFlag := flag.String("flavor", "", "build flavor, e.g. windows-x64 (empty = detect from the crash)")
	buildType := flag.String("build-type", "release", "cmake build type the intermediate tree was built with")
	objFlag := flag.String("obj", "", "override the object file to symbolize against (its PDB must sit beside it)")
	symbolizerFlag := flag.String("symbolizer", "", "override the path to llvm-symbolizer")
	flag.Parse()

	root, err := uepaths.ProjectRoot()
	if err != nil {
		return err
	}

	// Read the crash text.
	var input []byte
	switch flag.NArg() {
	case 0:
		if input, err = readAll(os.Stdin); err != nil {
			return fmt.Errorf("failed to read crash text from stdin: %w", err)
		}
	case 1:
		if input, err = os.ReadFile(flag.Arg(0)); err != nil {
			return fmt.Errorf("failed to read crash file: %w", err)
		}
	default:
		flag.Usage()
		return fmt.Errorf("expected at most one crash-file argument, got %d", flag.NArg())
	}

	lines := strings.Split(strings.ReplaceAll(string(input), "\r\n", "\n"), "\n")

	// First pass: parse frames and detect the flavor/version from the module
	// paths, unless overridden on the command line.
	frames := make([]*frame, len(lines))
	version := *versionFlag
	flavor := *flavorFlag
	for i, line := range lines {
		f := parseFrame(line)
		frames[i] = f
		if f == nil || !f.isEpicClang() {
			continue
		}
		if version == 0 {
			if v, ok := f.detectVersion(); ok {
				version = v
			}
		}
		if flavor == "" {
			if fl, ok := f.detectFlavor(); ok {
				flavor = fl
			}
		}
	}

	if version == 0 {
		version = 23
		logf("could not detect the LLVM version from the crash; assuming %d (override with --version)", version)
	}
	if flavor == "" {
		flavor = "windows-x64"
		logf("could not detect the build flavor from the crash; assuming %s (override with --flavor)", flavor)
	}
	if !strings.HasPrefix(flavor, "windows-") {
		return fmt.Errorf("flavor %q is not supported: this tool symbolizes Windows (PE/PDB) builds only", flavor)
	}

	sym, err := findSymbolizer(root, version, *buildType, *symbolizerFlag)
	if err != nil {
		return err
	}

	// Same reasoning as findSymbolizer: take the first build tree present for this
	// version, whichever sysroot it was built against.
	buildBin := ""
	for _, tree := range uepaths.TargetTrees(root, version, "clang", *buildType) {
		if candidate := path.Join(tree, "build", flavor, "bin"); fs.IsDir(candidate) {
			buildBin = candidate
			break
		}
	}

	logf("project root:  %s", root)
	logf("build tree:    %s", buildBin)
	logf("symbolizer:    %s", sym)
	logf("target:        llvm-%d %s (%s)", version, flavor, *buildType)
	fmt.Fprintln(os.Stderr)

	// Resolve, per object file, its on-disk path and image base. objResolver
	// caches so each object is opened and validated once.
	objects := newObjResolver(root, buildBin, *objFlag)

	// Second pass: assign each symbolizable frame its object and virtual
	// address, grouped by object so we can batch the symbolizer calls.
	byObject := map[string][]*frame{}
	epicFrames := 0
	for _, f := range frames {
		if f == nil || !f.isEpicClang() {
			continue
		}
		epicFrames++
		objPath, base, err := objects.resolve(f.moduleBase())
		if err != nil {
			f.note = err.Error()
			continue
		}
		f.objPath = objPath
		f.va = fmt.Sprintf("0x%x", base+f.offset)
		byObject[objPath] = append(byObject[objPath], f)
	}

	// Symbolize each object's addresses in one batch and attach the results.
	resolved := 0
	for objPath, group := range byObject {
		vas := make([]string, len(group))
		for i, f := range group {
			vas[i] = f.va
		}
		results, err := symbolize(sym, objPath, vas)
		if err != nil {
			logf("warning: llvm-symbolizer failed for %s: %v", filepath.Base(objPath), err)
			continue
		}
		for i, f := range group {
			if i < len(results) {
				f.syms = results[i].Symbol
				if len(f.syms) > 0 && isResolved(f.syms[0]) {
					resolved++
				}
			}
		}
	}

	// Render the annotated backtrace.
	out := bufio.NewWriter(os.Stdout)
	defer out.Flush()
	frameNum := 0
	for i := 0; i < len(lines); i++ {
		if i == len(lines)-1 && lines[i] == "" {
			continue // trailing newline artifact
		}
		f := frames[i]
		num := -1
		if f.isFrame {
			num = frameNum
			frameNum++
		}
		f.render(out, num, root)
	}
	out.Flush()

	if epicFrames > 0 && resolved == 0 {
		fmt.Fprintln(os.Stderr)
		logf("%s", term.Paint(term.Red,
			"no EpicClang frames resolved to a symbol. The intermediate build most "+
				"likely does not match the crashing binary (wrong branch or a rebuild "+
				"since deploy). Rebuild the matching revision, or point --obj at the "+
				"correct clang.exe + clang.pdb."))
	}
	return nil
}

// frame is one parsed crash line. When isFrame is false the line was not a
// recognized backtrace line and is rendered verbatim.
type frame struct {
	raw        string // the original line
	addr       string // runtime address column, e.g. 0x00007FF7014EFFBD
	modulePath string // module path as printed in the crash
	base       string // module base column (unused for lookup; offset is enough)
	offset     uint64 // byte offset from the module base
	trailer    string // any text after "byte(s)" (crash reporter's own symbol)
	isFrame    bool   // matched the frame regex

	objPath string     // resolved object file, once assigned
	va      string     // virtual address fed to the symbolizer
	syms    []frameSym // symbolizer result (innermost inlined frame first)
	note    string     // reason this frame could not be symbolized
}

// parseFrame parses one crash line into a frame. Lines that are not backtrace
// frames still return a frame value (with isFrame false) so that the original
// line ordering is preserved when rendering.
func parseFrame(line string) *frame {
	m := frameRe.FindStringSubmatch(line)
	if m == nil {
		if strings.TrimSpace(line) == "" {
			return &frame{raw: line} // blank line, rendered as-is
		}
		return &frame{raw: line} // non-frame line, rendered as-is
	}
	offset, _ := strconv.ParseUint(strings.TrimPrefix(m[4], "0x"), 16, 64)
	return &frame{
		raw:        line,
		addr:       m[1],
		modulePath: strings.TrimSpace(m[2]),
		base:       m[3],
		offset:     offset,
		trailer:    m[5],
		isFrame:    true,
	}
}

// moduleBase returns the module file's basename (e.g. "EpicClang-cl.exe").
func (f *frame) moduleBase() string {
	return path.Base(filepath.ToSlash(f.modulePath))
}

// isEpicClang reports whether this frame is one of the EpicClang binaries we
// can symbolize (as opposed to a system DLL or a non-frame line).
func (f *frame) isEpicClang() bool {
	if !f.isFrame {
		return false
	}
	_, ok := deployedToBuildBinary[f.moduleBase()]
	return ok
}

// detectVersion extracts the LLVM version from the module path if present.
func (f *frame) detectVersion() (int, bool) {
	m := moduleArchRe.FindStringSubmatch(filepath.ToSlash(f.modulePath))
	if m == nil {
		return 0, false
	}
	v, err := strconv.Atoi(m[1])
	return v, err == nil
}

// detectFlavor derives the build flavor (e.g. "windows-x64") from the module
// path's OS root and architecture segment.
func (f *frame) detectFlavor() (string, bool) {
	p := filepath.ToSlash(f.modulePath)
	m := moduleArchRe.FindStringSubmatch(p)
	if m == nil {
		return "", false
	}
	arch := strings.ToLower(m[2])
	osName := "windows"
	if strings.Contains(strings.ToLower(p), "/binaries/linux/") {
		osName = "linux"
	}
	return osName + "-" + arch, true
}

// render writes this frame to out. Non-frame lines are echoed verbatim; system
// frames keep the crash reporter's own trailer; EpicClang frames show the
// resolved function(s) and source location(s).
func (f *frame) render(out *bufio.Writer, num int, root string) {
	if !f.isFrame {
		fmt.Fprintln(out, f.raw)
		return
	}

	header := fmt.Sprintf("#%-3d", num)
	if !f.isEpicClang() {
		// System / unknown module: show module+offset plus any trailer symbol.
		fmt.Fprintf(out, "%s %s + %s%s\n",
			term.Paint(term.Faint, header), f.moduleBase(),
			term.Paint(term.Faint, fmt.Sprintf("0x%x", f.offset)), f.trailer)
		return
	}

	if len(f.syms) == 0 || !isResolved(f.syms[0]) {
		reason := f.note
		if reason == "" {
			reason = "no symbol found"
		}
		fmt.Fprintf(out, "%s %s + %s   %s\n",
			term.Paint(term.Faint, header), f.moduleBase(),
			term.Paint(term.Faint, fmt.Sprintf("0x%x", f.offset)),
			term.Paint(term.Faint, "("+reason+")"))
		return
	}

	// syms[0] is the innermost (the code the PC is in); syms[1:] are the
	// functions it was inlined into, outermost last.
	fmt.Fprintf(out, "%s %s\n", term.Paint(term.Faint, header), term.Paint(term.Green, f.syms[0].FunctionName))
	fmt.Fprintf(out, "       %s\n", term.Paint(term.Blue, sourceLocation(root, f.syms[0])))
	for _, s := range f.syms[1:] {
		fmt.Fprintf(out, "       %s %s\n", term.Paint(term.Faint, "(inlined into)"), s.FunctionName)
		fmt.Fprintf(out, "       %s\n", term.Paint(term.Blue, sourceLocation(root, s)))
	}
}

// frameSym is one symbolizer result entry. llvm-symbolizer returns one per
// inlined frame at an address.
type frameSym struct {
	FunctionName string
	FileName     string
	Line         int
	Column       int
}

// symbolizerResult is one JSON object emitted by "llvm-symbolizer --output-style=JSON",
// one per input address.
type symbolizerResult struct {
	Address    string
	ModuleName string
	Symbol     []frameSym
}

// isResolved reports whether a symbolizer entry names a real function (rather
// than the "??" placeholder llvm-symbolizer emits when it has no information).
func isResolved(s frameSym) bool {
	return s.FunctionName != "" && s.FunctionName != "??"
}

// sourceLocation formats a symbolizer entry's file and line, rewriting the
// substDrive prefix baked into the PDB back to the real project root so the
// path is a real, clickable location.
func sourceLocation(root string, s frameSym) string {
	file := s.FileName
	if file == "" || file == "??" {
		return "<unknown source>"
	}
	if len(file) >= 2 && strings.EqualFold(file[:2], uepaths.SubstDrive) {
		file = path.Join(root, filepath.ToSlash(file[2:]))
	} else {
		file = filepath.ToSlash(file)
	}
	if s.Line > 0 {
		return fmt.Sprintf("%s:%d", file, s.Line)
	}
	return file
}

// objResolver locates and validates the object file (and its image base) that
// a given crash module symbolizes against, caching each result.
type objResolver struct {
	root     string
	buildBin string
	override string
	cache    map[string]objInfo
}

type objInfo struct {
	path string
	base uint64
	err  error
}

func newObjResolver(root, buildBin, override string) *objResolver {
	return &objResolver{root: root, buildBin: buildBin, override: override, cache: map[string]objInfo{}}
}

// resolve returns the object path and image base for a deployed module name.
func (r *objResolver) resolve(moduleName string) (string, uint64, error) {
	if info, ok := r.cache[moduleName]; ok {
		return info.path, info.base, info.err
	}
	info := r.lookup(moduleName)
	r.cache[moduleName] = info
	return info.path, info.base, info.err
}

func (r *objResolver) lookup(moduleName string) objInfo {
	objPath := r.override
	if objPath == "" {
		// Without a build tree the joined path would be relative and resolve
		// against the working directory, which could pick up an unrelated binary.
		if r.buildBin == "" {
			return objInfo{err: fmt.Errorf("no intermediate build tree found for %q; build the toolchain or pass -obj", moduleName)}
		}
		buildName, ok := deployedToBuildBinary[moduleName]
		if !ok {
			return objInfo{err: fmt.Errorf("no known intermediate binary for %q", moduleName)}
		}
		objPath = path.Join(r.buildBin, buildName)
	}
	if !fs.IsFile(objPath) {
		return objInfo{err: fmt.Errorf("object file not found: %s (has the toolchain been built?)", objPath)}
	}
	base, err := imageBase(objPath)
	if err != nil {
		return objInfo{err: err}
	}
	return objInfo{path: objPath, base: base}
}

// imageBase returns a PE file's preferred image base. llvm-symbolizer expects a
// virtual address, so each crash offset is added to this value before lookup.
func imageBase(objPath string) (uint64, error) {
	f, err := pe.Open(objPath)
	if err != nil {
		return 0, fmt.Errorf("failed to read PE headers of %s: %w", objPath, err)
	}
	defer f.Close()
	switch oh := f.OptionalHeader.(type) {
	case *pe.OptionalHeader64:
		return oh.ImageBase, nil
	case *pe.OptionalHeader32:
		return uint64(oh.ImageBase), nil
	default:
		return 0, fmt.Errorf("%s has no optional header (cannot determine image base)", objPath)
	}
}

// findSymbolizer locates a native llvm-symbolizer.exe of the same LLVM version
// as the crash. It prefers the deployed toolchain, which any synced workspace
// has, and falls back to the intermediate build and install trees so that a
// locally built toolchain that has not been deployed still works. PATH is the
// last resort. The symbolizer always runs on the Windows x64 host regardless of
// which flavor is being symbolized.
func findSymbolizer(root string, version int, buildType, override string) (string, error) {
	if override != "" {
		if !fs.IsFile(override) {
			return "", fmt.Errorf("llvm-symbolizer not found at %s", override)
		}
		return override, nil
	}
	candidates := []string{
		path.Join(uepaths.DeployBinDir(root, platform.Windows, version, platform.X64), "llvm-symbolizer.exe"),
	}
	// One LLVM version can have a build tree per sysroot generation, but
	// llvm-symbolizer is a host tool and the sysroot only affects Linux-target
	// output, so take whichever tree is on disk.
	for _, tree := range uepaths.TargetTrees(root, version, "clang", buildType) {
		candidates = append(candidates,
			path.Join(tree, "build", "windows-x64", "bin", "llvm-symbolizer.exe"),
			path.Join(tree, "install", "windows-x64", "bin", "llvm-symbolizer.exe"))
	}
	for _, c := range candidates {
		if fs.IsFile(c) {
			return c, nil
		}
	}
	if p, err := exec.LookPath("llvm-symbolizer"); err == nil {
		return p, nil
	}
	return "", fmt.Errorf("could not find llvm-symbolizer.exe (looked in the deployed toolchain, the intermediate build tree and on PATH; override with --symbolizer)")
}

// symbolize runs llvm-symbolizer once for a batch of virtual addresses against
// one object file, returning one result per address in input order.
func symbolize(symbolizer, objPath string, vas []string) ([]symbolizerResult, error) {
	cmd := exec.Command(symbolizer, "--obj="+objPath, "--output-style=JSON")
	cmd.Stdin = strings.NewReader(strings.Join(vas, "\n") + "\n")
	var stdout, stderr bytes.Buffer
	cmd.Stdout = &stdout
	cmd.Stderr = &stderr
	if err := cmd.Run(); err != nil {
		return nil, fmt.Errorf("%w\n%s", err, strings.TrimSpace(stderr.String()))
	}

	var results []symbolizerResult
	sc := bufio.NewScanner(&stdout)
	sc.Buffer(make([]byte, 0, 1024*1024), 16*1024*1024)
	for sc.Scan() {
		line := strings.TrimSpace(sc.Text())
		if line == "" {
			continue
		}
		var r symbolizerResult
		if err := json.Unmarshal([]byte(line), &r); err != nil {
			return nil, fmt.Errorf("failed to parse llvm-symbolizer output %q: %w", line, err)
		}
		results = append(results, r)
	}
	return results, sc.Err()
}

// readAll reads all bytes from f (used for stdin).
func readAll(f *os.File) ([]byte, error) {
	var buf bytes.Buffer
	if _, err := buf.ReadFrom(f); err != nil {
		return nil, err
	}
	return buf.Bytes(), nil
}

// logf prints a progress/diagnostic line to stderr so it does not pollute the
// symbolized backtrace on stdout.
func logf(format string, args ...any) {
	fmt.Fprintf(os.Stderr, format+"\n", args...)
}

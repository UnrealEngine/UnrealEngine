// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Assembly of distributable toolchain bundles.
//
// The shipped toolchain is two independently-versioned artifacts, a sysroot
// tagged by distro and a compiler tagged by LLVM version. This file puts them
// back together in the layout downstream consumers expect, so Unix.cmake,
// LinuxToolChain.cs, SetupToolchain.sh and InstallerScript.nsi need no changes.
package main

import (
	"archive/tar"
	"archive/zip"
	"bytes"
	"compress/gzip"
	"debug/elf"
	"fmt"
	"io"
	"os"
	"os/user"
	"path"
	"path/filepath"
	"runtime"
	"sort"
	"strings"
	"time"

	"epicgames.com/epicclang/Scripts/utils/fs"
	"epicgames.com/epicclang/Scripts/utils/platform"
)

// compilerToolsFromClang lists the binaries Unix.cmake resolves from
// ${CMAKE_SYSROOT}/bin that come from the clang install rather than the sysroot.
// Unix.cmake hardcodes these plain names, so the bundle cannot use the
// EpicClang-cl names the P4 deploy uses.
var compilerToolsFromClang = []string{
	"clang",
	"clang++",
	"llvm-ar",
	"llvm-ranlib",
	"llvm-objcopy",
	"llvm-symbolizer",
	"llvm-profdata",
	"llvm-cov",
	"lld",
	"ld.lld",
}

// extraWindowsBinFiles are copied verbatim (no executable suffix appended) when
// the host is Windows. LTO.dll is the LLVM LTO library the Windows-hosted clang
// loads at link time, and the shipped bundle carries it.
var extraWindowsBinFiles = []string{
	"LTO.dll",
}

// assembleBundle merges the sysroot, clang and libc++ into a single toolchain
// tree in the shipped layout and returns its root directory.
func (b *Builder) assembleBundle(llvmVersion LLVMVersion, host HostType) (string, error) {
	if host.arch != platform.X64 {
		return "", fmt.Errorf("bundling is only supported for x64 hosts, got %v: "+
			"arm64 hosts require the sysroot producer to emit an arm64-hosted tree "+
			"and UBT to treat arm64 as a Linux architecture rather than a platform", host)
	}

	// The sysroot can be staged from its archive or from a tree someone already
	// unpacked. The archive is preferred, and on Windows it is required: see
	// stageSysroot for why an already-unpacked tree is lossy there.
	sysroot := b.sysrootHostDir(llvmVersion, host)
	archive := b.sysrootArchive(llvmVersion, host)
	if !fs.IsFile(archive) && !fs.IsDir(sysroot) {
		return "", fmt.Errorf("sysroot for host %v not found.\n"+
			"Looked for the archive at '%v'\n"+
			"and for an unpacked tree at '%v'.\n"+
			"Produce it with Engine/Build/BatchFiles/Linux/Toolchain/RunMe.sh, then place\n"+
			"sysroot-%v-%v.zip in '%v/%v/'.",
			host, archive, sysroot,
			llvmVersion.sysrootTag, host.sysrootDirName(),
			b.paths.SysrootsRoot, llvmVersion.sysrootTag)
	}
	if runtime.GOOS == "windows" && !fs.IsFile(archive) {
		return "", fmt.Errorf("sysroot archive for host %v not found at '%v'.\n"+
			"An already-unpacked sysroot cannot be used on Windows: the sysroot contains\n"+
			"headers whose names differ only in case (linux/netfilter/xt_MARK.h and\n"+
			"xt_mark.h, and seven more pairs per target), and unpacking it on a\n"+
			"case-insensitive filesystem silently keeps only one of each pair.\n"+
			"Staging straight from the archive into a case-sensitive directory is the\n"+
			"only way to get a complete tree here.",
			host, archive)
	}

	clangInstall := b.realInstallDir(llvmVersion, clang,
		ClangBuildConfig{Version: llvmVersion, Host: host}.flavor())
	if !fs.IsDir(clangInstall) {
		return "", fmt.Errorf("clang install for host %v not found at '%v'; run 'build.bat build' first", host, clangInstall)
	}

	root := b.bundleStageDir(llvmVersion, host)
	if err := os.RemoveAll(root); err != nil {
		return "", fmt.Errorf("failed to clear bundle staging dir '%v': %v", root, err)
	}
	// The colliding headers sit several levels down, so marking the root is not
	// sufficient on its own; extractSysrootTarget marks the directories that
	// actually need it. This is here so the root itself is right.
	if err := b.mkdirCaseSensitive(root); err != nil {
		return "", err
	}

	for _, triple := range []string{tripleLinuxX64, tripleLinuxArm64} {
		if err := b.assembleBundleTarget(llvmVersion, host, root, triple, sysroot, archive, clangInstall); err != nil {
			return "", err
		}
	}

	// build/ holds the sysroot's provenance and sits at the bundle root where
	// licensees look for it. It rides in the sysroot archive because it
	// describes the sysroot, not the compiler. Required rather than
	// best-effort: an archive without it has to be regenerated, and shipping a
	// toolchain with no record of its sources should stop a build.
	if err := b.stageSysrootProvenance(archive, sysroot, root); err != nil {
		return "", err
	}

	// ToolchainVersion.txt is how LinuxToolChain.cs and the Horde publishing
	// jobs identify an installed toolchain. It contains the version string and
	// a newline, and nothing else.
	versionFile := path.Join(root, "ToolchainVersion.txt")
	if err := os.WriteFile(versionFile, []byte(llvmVersion.toolchainVersion()+"\n"), 0644); err != nil {
		return "", fmt.Errorf("failed to write '%v': %v", versionFile, err)
	}

	return root, nil
}

// stageSysrootProvenance copies the sysroot's build/ directory, holding its
// upstream tarballs and build scripts, to the bundle root. Like the sysroot
// itself it comes from the archive when there is one, and otherwise from the
// build/ beside an unpacked tree. There is no LLVM source snapshot, since
// EpicClang's source reaches licensees through Perforce.
func (b *Builder) stageSysrootProvenance(archive, sysroot, root string) error {
	dst := path.Join(root, "build")
	if fs.IsFile(archive) {
		if err := b.extractArchiveSubtree(archive, "build/", dst); err != nil {
			return fmt.Errorf("failed to stage build/ provenance from '%v': %w\n"+
				"Regenerate the archive with Engine/Build/BatchFiles/Linux/Toolchain/RunMe.sh,\n"+
				"deleting the emit-sysroot.done stamp first or the emit step is skipped.",
				archive, err)
		}
		return nil
	}
	unpacked := path.Join(path.Dir(sysroot), "build")
	if !fs.IsDir(unpacked) {
		return fmt.Errorf("cannot stage build/ provenance: found neither the sysroot archive '%v' nor '%v'", archive, unpacked)
	}
	return fs.CopyDir(dst, unpacked)
}

// sysrootArchive returns the path to the per-host sysroot archive produced by
// Engine/Build/BatchFiles/Linux/Toolchain/build_linux_toolchain.sh, which names
// it sysroot-<tag>-<HostLinux|HostWin64>.zip and stores paths relative to the
// host directory, i.e. entries look like "HostWin64/<triple>/usr/include/...".
func (b *Builder) sysrootArchive(llvmVersion LLVMVersion, host HostType) string {
	return path.Join(b.paths.SysrootsRoot, llvmVersion.sysrootTag,
		fmt.Sprintf("sysroot-%v-%v.zip", llvmVersion.sysrootTag, host.sysrootDirName()))
}

// mkdirCaseSensitive creates dir and, on Windows, marks it case sensitive.
//
// The sysroot holds eight netfilter header pairs per target whose names differ
// only in case, such as linux/netfilter/xt_MARK.h against xt_mark.h. NTFS is
// case insensitive by default and keeps only whichever is written last, which
// leaves the Linux bundle incomplete on the case-sensitive filesystem that
// consumes it.
//
// NTFS supports per-directory case sensitivity from Windows 10 1803. A
// directory inherits the flag when it is created inside one already marked,
// and fsutil refuses to mark a directory that is not empty. Callers therefore
// mark each destination while it is still empty, and everything extracted
// beneath it inherits the flag. Setting the flag needs the delete-child right
// on the directory. Its owner can grant that right without elevation.
//
// Do not trust fsutil's exit code. It exits 0 when it refuses, and handed a
// forward-slash path it prints usage and exits 0 without touching the
// directory. The probe below is the real check, and it is fatal.
func (b *Builder) mkdirCaseSensitive(dir string) error {
	if err := fs.Mkdir(dir); err != nil {
		return err
	}
	if runtime.GOOS != "windows" {
		return nil // already case sensitive
	}
	// Native separators: everything else here composes paths with path.Join, so
	// dir arrives with forward slashes, and fsutil does not reliably accept them.
	native := filepath.FromSlash(dir)
	current, err := user.Current()
	if err != nil {
		return fmt.Errorf("failed to resolve the current user for '%v': %w", dir, err)
	}
	// On Windows Uid is the SID; the '*' makes icacls resolve it as a SID
	// rather than a name, avoiding local/domain account-name ambiguity.
	if _, err := b.invoke("icacls", path.Dir(dir), native, "/grant", "*"+current.Uid+":(DC)"); err != nil {
		return fmt.Errorf("failed to grant the current user delete-child access to '%v': %w", dir, err)
	}
	if _, err := b.invoke("fsutil", path.Dir(dir), "file", "setCaseSensitiveInfo", native, "enable"); err != nil {
		return fmt.Errorf("failed to mark '%v' case sensitive: %w\n"+
			"The sysroot contains headers whose names differ only in case, so staging it\n"+
			"into a case-insensitive directory would silently drop some of them.\n"+
			"'fsutil file setCaseSensitiveInfo' requires delete-child access to the directory\n"+
			"and Windows 10 1803 or newer.", dir, err)
	}
	// Shipping a bundle that is quietly missing headers is the exact failure
	// this is here to prevent, so test the directory's behaviour rather than
	// fsutil's report of it, which is localized.
	sensitive, err := isCaseSensitiveDir(dir)
	if err != nil {
		return fmt.Errorf("failed to check case sensitivity of '%v': %w", dir, err)
	}
	if !sensitive {
		return fmt.Errorf("'%v' is still case insensitive after setCaseSensitiveInfo.\n"+
			"Staging the sysroot here would silently drop headers whose names differ only\n"+
			"in case. Check that this is a local NTFS volume (the flag is unsupported on\n"+
			"network and some virtual volumes), that the directory was empty when marked,\n"+
			"and that the current user has delete-child access to the directory.", dir)
	}
	return nil
}

// isCaseSensitiveDir reports whether dir tells names apart by case, by creating
// a lower-case probe file and looking it up by its upper-case name.
func isCaseSensitiveDir(dir string) (bool, error) {
	f, err := os.CreateTemp(dir, "casecheck-*")
	if err != nil {
		return false, err
	}
	probe := f.Name()
	f.Close()
	defer os.Remove(probe)
	_, err = os.Stat(filepath.Join(filepath.Dir(probe), strings.ToUpper(filepath.Base(probe))))
	switch {
	case err == nil:
		return false, nil
	case os.IsNotExist(err):
		return true, nil
	default:
		return false, err
	}
}

// stageSysroot lays the sysroot down as the base of <root>/<triple>.
//
// Preferred source is the archive, unpacked straight into the case-sensitive
// staging directory. A tree someone unpacked earlier is accepted only on a
// POSIX host: on Windows it has already lost one of each case-colliding pair
// before this build ever saw it, and no amount of care here can recover them.
func (b *Builder) stageSysroot(host HostType, dst, triple, sysroot, archive string) error {
	if fs.IsFile(archive) {
		if err := b.extractSysrootTarget(archive, host.sysrootDirName(), triple, dst); err != nil {
			return fmt.Errorf("failed to stage sysroot for %v from '%v': %w", triple, archive, err)
		}
		return nil
	}
	src := path.Join(sysroot, triple)
	if !fs.IsDir(src) {
		return fmt.Errorf("sysroot is missing target '%v' at '%v'", triple, src)
	}
	if err := fs.CopyDir(dst, src); err != nil {
		return fmt.Errorf("failed to stage sysroot for %v: %v", triple, err)
	}
	return nil
}

// extractSysrootTarget unpacks the "<hostDir>/<triple>/" subtree of a sysroot
// archive into dst.
//
// Symbolic links become regular copies of their target. The bundle holds none
// either way, since every path that builds it dereferences, and copying avoids
// the privileges Windows demands to create one.
//
// dst must already be case sensitive (see mkdirCaseSensitive), so that every
// directory created beneath it inherits the flag. Directories holding a
// colliding pair, derived from the archive's entry list, are checked before any
// file is written into them, so a tree that did not inherit the flag fails here
// rather than silently losing headers.
func (b *Builder) extractSysrootTarget(archive, hostDir, triple, dst string) error {
	return b.extractArchiveSubtree(archive, hostDir+"/"+triple+"/", dst)
}

// extractArchiveSubtree unpacks the entries under prefix into dst, stripping the
// prefix. See extractSysrootTarget for the case-sensitivity and symlink handling
// this performs, which applies to whatever subtree is asked for.
// isContainedPath reports whether rel, an archive-relative path, stays beneath
// the directory it is joined onto. It rejects absolute paths, Windows drive
// letters and any traversal out of the root.
func isContainedPath(rel string) bool {
	if rel == "" {
		return true
	}
	if path.IsAbs(rel) || filepath.IsAbs(filepath.FromSlash(rel)) || strings.HasPrefix(rel, "/") {
		return false
	}
	clean := path.Clean(rel)
	return clean != ".." && !strings.HasPrefix(clean, "../")
}

func (b *Builder) extractArchiveSubtree(archive, prefix, dst string) error {
	r, err := zip.OpenReader(archive)
	if err != nil {
		return err
	}
	defer r.Close()

	// Link targets are resolved after the write pass, so that a link pointing at
	// a file appearing later in the archive still resolves.
	byName := map[string]*zip.File{}
	links := map[string]string{}
	// Entries under prefix, in archive order, so the write pass does not have to
	// re-filter. Directories first, then everything else.
	var dirs, files []*zip.File
	// Case-folded sibling-name counts per directory, to find the ones needing
	// the flag. Directories are counted alongside files, because two differing
	// only in case merge and combine their contents, which is worse than one
	// overwritten header. It also covers the nested case: given Foo/x.h and
	// foo/x.h the collision is caught between Foo and foo, so their parent gets
	// the flag.
	folded := map[string]int{}
	collidingDirs := map[string]bool{}

	for _, f := range r.File {
		name := strings.TrimPrefix(filepath.ToSlash(f.Name), "./")
		if !strings.HasPrefix(name, prefix) {
			continue
		}
		rel := strings.TrimPrefix(name, prefix)
		// Matching the prefix does not make the remainder safe, because a name
		// like "<prefix>/../x" is cleaned by path.Join into a write above dst.
		if !isContainedPath(rel) {
			return fmt.Errorf("refusing to extract '%v' from '%v': the entry escapes the destination directory", f.Name, archive)
		}
		byName[name] = f
		if rel == "" {
			continue
		}
		// Directory entries carry a trailing slash, which would otherwise make
		// path.Base and path.Dir disagree with the file case.
		relClean := strings.TrimSuffix(rel, "/")
		parent := path.Dir(relClean)
		key := parent + "\x00" + strings.ToLower(path.Base(relClean))
		folded[key]++
		if folded[key] > 1 {
			collidingDirs[parent] = true
		}
		if f.Mode().IsDir() {
			dirs = append(dirs, f)
			continue
		}
		files = append(files, f)
	}
	if len(byName) == 0 {
		return fmt.Errorf("archive contains no entries under '%v'", prefix)
	}

	// Directory entries first, so that nesting exists before the check, then
	// the colliding ones are confirmed case sensitive.
	for _, f := range dirs {
		rel := strings.TrimPrefix(strings.TrimPrefix(filepath.ToSlash(f.Name), "./"), prefix)
		if err := fs.Mkdir(path.Join(dst, rel)); err != nil {
			return err
		}
	}
	// Shallowest first, so that the order is deterministic despite map
	// iteration being randomised.
	ordered := make([]string, 0, len(collidingDirs))
	for relDir := range collidingDirs {
		ordered = append(ordered, relDir)
	}
	sort.Slice(ordered, func(i, j int) bool {
		di, dj := strings.Count(ordered[i], "/"), strings.Count(ordered[j], "/")
		if di != dj {
			return di < dj
		}
		return ordered[i] < ordered[j]
	})
	for _, relDir := range ordered {
		if err := b.mkdirCaseSensitive(path.Join(dst, relDir)); err != nil {
			return err
		}
	}

	for _, f := range files {
		name := strings.TrimPrefix(filepath.ToSlash(f.Name), "./")
		rel := strings.TrimPrefix(name, prefix)
		out := path.Join(dst, rel)
		mode := f.Mode()
		switch {
		case mode&os.ModeSymlink != 0:
			target, err := readZipFile(f)
			if err != nil {
				return err
			}
			links[name] = string(target)
		case mode.IsRegular():
			if err := writeZipFile(f, out); err != nil {
				return err
			}
		default:
			// Devices, fifos and sockets have never appeared in this archive;
			// say so rather than dropping them without a word.
			return fmt.Errorf("unsupported entry type %v for '%v'", mode, name)
		}
	}

	for name, target := range links {
		resolved, err := resolveZipLink(byName, links, name, target)
		if err != nil {
			return err
		}
		if err := writeZipFile(resolved, path.Join(dst, strings.TrimPrefix(name, prefix))); err != nil {
			return err
		}
	}
	return nil
}

// resolveZipLink follows a chain of symlink entries to the regular file it ends
// at, resolving each target relative to the directory holding the link.
func resolveZipLink(byName map[string]*zip.File, links map[string]string, name, target string) (*zip.File, error) {
	// A link chain longer than this is a loop in practice.
	const maxHops = 16
	for hop := 0; ; hop++ {
		if hop == maxHops {
			return nil, fmt.Errorf("symlink chain from '%v' is too long; probably a loop", name)
		}
		var resolved string
		if path.IsAbs(target) {
			// An absolute link inside the sysroot is rooted at the sysroot, not
			// at the build machine's filesystem.
			parts := strings.SplitN(strings.TrimPrefix(name, "/"), "/", 3)
			if len(parts) < 2 {
				return nil, fmt.Errorf("cannot resolve absolute symlink '%v' -> '%v'", name, target)
			}
			resolved = path.Join(parts[0], parts[1], target)
		} else {
			resolved = path.Join(path.Dir(name), target)
		}
		next, ok := byName[resolved]
		if !ok {
			return nil, fmt.Errorf("symlink '%v' points at '%v', which is not in the archive", name, target)
		}
		if nextTarget, isLink := links[resolved]; isLink {
			name, target = resolved, nextTarget
			continue
		}
		if !next.Mode().IsRegular() {
			return nil, fmt.Errorf("symlink '%v' resolves to '%v', which is not a regular file", name, resolved)
		}
		return next, nil
	}
}

// readZipFile returns the full contents of a zip entry.
func readZipFile(f *zip.File) ([]byte, error) {
	rc, err := f.Open()
	if err != nil {
		return nil, err
	}
	defer rc.Close()
	return io.ReadAll(rc)
}

// writeZipFile writes a zip entry's contents to out, creating parent
// directories and preserving the executable bit.
func writeZipFile(f *zip.File, out string) error {
	if err := fs.Mkdir(path.Dir(out)); err != nil {
		return err
	}
	rc, err := f.Open()
	if err != nil {
		return err
	}
	defer rc.Close()

	perm := f.Mode().Perm()
	if perm == 0 {
		perm = 0644
	}
	w, err := os.OpenFile(out, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, perm)
	if err != nil {
		return err
	}
	// Close is checked rather than deferred, since a write the filesystem
	// defers can fail only when the file is closed.
	if _, err := io.Copy(w, rc); err != nil {
		w.Close()
		return err
	}
	return w.Close()
}

// assembleBundleTarget builds <root>/<triple> for one target: the sysroot as the
// base, then the compiler binaries and libc++ layered on top.
func (b *Builder) assembleBundleTarget(llvmVersion LLVMVersion, host HostType, root, triple, sysroot, archive, clangInstall string) error {
	dst := path.Join(root, triple)
	if err := b.mkdirCaseSensitive(dst); err != nil {
		return err
	}

	// 1. Sysroot forms the base: usr/, lib/, lib64/, include/c++/8.5.0,
	//    etc/, share/, libexec/, and bin/<triple>-* GNU cross tools.
	if err := b.stageSysroot(host, dst, triple, sysroot, archive); err != nil {
		return err
	}

	// 2. Compiler binaries into the same bin/ the GNU tools live in, because
	//    Unix.cmake resolves everything from ${CMAKE_SYSROOT}/bin.
	binDst := path.Join(dst, "bin")
	if err := fs.Mkdir(binDst); err != nil {
		return err
	}
	ext := host.exeExt()
	for _, tool := range compilerToolsFromClang {
		name := tool + ext
		from := path.Join(clangInstall, "bin", name)
		if !fs.IsFile(from) {
			// llvm-symbolizer and ld.lld are not present in every
			// configuration; the four Unix.cmake hardcodes are checked below.
			b.log("bundle: optional tool '%v' not present, skipping", name)
			continue
		}
		if err := fs.CopyFile(path.Join(binDst, name), from); err != nil {
			return fmt.Errorf("failed to stage '%v': %v", name, err)
		}
	}
	if host.os != platform.Linux {
		for _, name := range extraWindowsBinFiles {
			from := path.Join(clangInstall, "bin", name)
			if !fs.IsFile(from) {
				b.log("bundle: optional file '%v' not present, skipping", name)
				continue
			}
			if err := fs.CopyFile(path.Join(binDst, name), from); err != nil {
				return fmt.Errorf("failed to stage '%v': %v", name, err)
			}
		}
	}

	// 2a. The target's own llvm-symbolizer, which UBT stages beside Linux
	//     sanitizer builds so that reports symbolize on the machine that
	//     produced them.
	if err := b.stageTargetSymbolizer(llvmVersion, binDst, triple); err != nil {
		return err
	}

	// 2b. The clang resource directory, which clang locates relative to its own
	//     executable (<bin>/../lib/clang/<major>). Without it the compiler finds
	//     neither its builtin headers nor the compiler-rt runtimes, and every
	//     compile through the bundle fails. The sysroot emit step deletes
	//     lib/clang as belonging to the compiler, and this restores it.
	if err := b.stageClangResourceDir(llvmVersion, dst, triple, clangInstall); err != nil {
		return err
	}

	// 3. libc++ back into the target tree. The sysroot emit step strips these
	//    (include/c++/v1 and lib64/libc++*) because libc++ belongs to the
	//    compiler, but Unix.cmake requires them at these exact paths and links
	//    the two static libraries by absolute path.
	//
	//    The install flavor for libc++ is the target triple, matching how
	//    buildLibCxx names its install directory.
	libCxxInstall := b.realInstallDir(llvmVersion, libCxx, triple)
	if !fs.IsDir(libCxxInstall) {
		return fmt.Errorf("libc++ install for %v not found at '%v'; run 'build.bat build' first", triple, libCxxInstall)
	}
	if err := fs.CopyDir(path.Join(dst, "include", "c++", "v1"),
		path.Join(libCxxInstall, "include", "c++", "v1")); err != nil {
		return fmt.Errorf("failed to stage libc++ headers for %v: %v", triple, err)
	}
	if err := b.stageLibCxxArchives(libCxxInstall, path.Join(dst, "lib64"), triple); err != nil {
		return err
	}

	return b.verifyBundleTarget(llvmVersion, host, dst, triple, ext)
}

// linuxHostForTarget maps a Linux target triple to the clang build that runs
// on that architecture.
var linuxHostForTarget = map[string]HostType{
	tripleLinuxX64:   linuxX64,
	tripleLinuxArm64: linuxArm64,
}

// stageTargetSymbolizer copies the llvm-symbolizer built to run on triple's
// architecture into binDst as bin/llvm-symbolizer. It has to be the target's
// build rather than the compiler host's, because it runs on the target. On a
// Windows host it sits beside llvm-symbolizer.exe, which serves the host.
func (b *Builder) stageTargetSymbolizer(llvmVersion LLVMVersion, binDst, triple string) error {
	targetHost, ok := linuxHostForTarget[triple]
	if !ok {
		return fmt.Errorf("no Linux clang build runs on target %v", triple)
	}
	install := b.realInstallDir(llvmVersion, clang,
		ClangBuildConfig{Version: llvmVersion, Host: targetHost}.flavor())
	from := path.Join(install, "bin", "llvm-symbolizer")
	if !fs.IsFile(from) {
		return fmt.Errorf("llvm-symbolizer for %v not found at '%v'; run 'build.bat build' first", triple, from)
	}
	if err := fs.CopyFile(path.Join(binDst, "llvm-symbolizer"), from); err != nil {
		return fmt.Errorf("failed to stage llvm-symbolizer for %v: %v", triple, err)
	}
	return nil
}

// stageClangResourceDir populates <dst>/lib/clang/<major> from the clang and
// compiler-rt installs. The layout is
//
//	lib/clang/<major>/include/           clang builtin headers (241 files)
//	lib/clang/<major>/include/sanitizer/ compiler-rt sanitizer headers
//	lib/clang/<major>/include/fuzzer/    FuzzedDataProvider.h
//	lib/clang/<major>/include/orc/       c_api.h
//	lib/clang/<major>/include/profile/   InstrProfData.inc, instr_prof_interface.h
//	lib/clang/<major>/include/xray/      xray_interface.h and friends
//	lib/clang/<major>/lib/<triple>/      compiler-rt runtimes (libclang_rt.*)
//	lib/clang/<major>/share/             sanitizer ignorelists
//	lib/clang/<major>/bin/               hwasan_symbolize
//
// The source paths match deploy's copySharedResources so the two stay
// consistent: builtin headers at <clangInstall>/lib/clang/<major>/include and
// runtimes at <compilerRTInstall>/lib/<triple>.
func (b *Builder) stageClangResourceDir(llvmVersion LLVMVersion, dst, triple, clangInstall string) error {
	res := path.Join(dst, "lib", "clang", fmt.Sprintf("%d", llvmVersion.major))

	includeSrc := path.Join(clangInstall, fmt.Sprintf("lib/clang/%d/include", llvmVersion.major))
	if !fs.IsDir(includeSrc) {
		return fmt.Errorf("clang builtin headers not found at '%v'", includeSrc)
	}
	if err := fs.CopyDir(path.Join(res, "include"), includeSrc); err != nil {
		return fmt.Errorf("failed to stage clang builtin headers for %v: %v", triple, err)
	}

	rtInstall := b.realInstallDir(llvmVersion, compilerRT, triple)
	rtLibSrc := path.Join(rtInstall, "lib", triple)
	if !fs.IsDir(rtLibSrc) {
		return fmt.Errorf("compiler-rt runtimes for %v not found at '%v'; run 'build.bat build' first", triple, rtLibSrc)
	}
	if err := fs.CopyDir(path.Join(res, "lib", triple), rtLibSrc); err != nil {
		return fmt.Errorf("failed to stage compiler-rt runtimes for %v: %v", triple, err)
	}

	// compiler-rt's own headers, which sit beside the clang builtin headers in
	// the resource directory rather than in the sysroot. Each is optional,
	// since a configuration with that runtime disabled will not produce it, and
	// its absence costs the feature rather than breaking compilation. All five
	// are shipped rather than sanitizer/ alone, because a runtime without its
	// header is not usable.
	for _, sub := range []string{"sanitizer", "fuzzer", "orc", "profile", "xray"} {
		src := path.Join(rtInstall, "include", sub)
		if !fs.IsDir(src) {
			continue
		}
		if err := fs.CopyDir(path.Join(res, "include", sub), src); err != nil {
			return fmt.Errorf("failed to stage compiler-rt %v headers for %v: %v", sub, triple, err)
		}
	}
	for _, sub := range []string{"share", "bin"} {
		src := path.Join(rtInstall, sub)
		if !fs.IsDir(src) {
			continue
		}
		if err := fs.CopyDir(path.Join(res, sub), src); err != nil {
			return fmt.Errorf("failed to stage compiler-rt %v for %v: %v", sub, triple, err)
		}
	}

	return nil
}

// stageLibCxxArchives copies libc++.a and libc++abi.a into the bundle's lib64.
// Unix.cmake references both by absolute path, so a miss here produces a
// link failure in every third-party Linux library built from a Windows host.
//
// LLVM runtimes builds place static libraries in lib/, lib64/ or lib/<triple>/
// depending on configuration, so probe rather than assume — and fail loudly
// naming everything that was searched.
func (b *Builder) stageLibCxxArchives(libCxxInstall, lib64Dst, triple string) error {
	if err := fs.Mkdir(lib64Dst); err != nil {
		return err
	}
	candidates := []string{
		path.Join(libCxxInstall, "lib64"),
		path.Join(libCxxInstall, "lib"),
		path.Join(libCxxInstall, "lib", triple),
	}
	// libc++.a and libc++abi.a are required. libc++experimental.a and
	// libc++.modules.json are shipped when present rather than demanded,
	// because the bundle should carry them but neither is referenced by
	// Unix.cmake and a configuration that does not build them should not fail.
	// libc++experimental.a is what -lc++experimental resolves to, and
	// libc++.modules.json is the C++20 module manifest.
	for _, want := range []struct {
		name     string
		required bool
	}{
		{"libc++.a", true},
		{"libc++abi.a", true},
		{"libc++experimental.a", false},
		{"libc++.modules.json", false},
	} {
		staged := false
		for _, dir := range candidates {
			from := path.Join(dir, want.name)
			if !fs.IsFile(from) {
				continue
			}
			if err := fs.CopyFile(path.Join(lib64Dst, want.name), from); err != nil {
				return fmt.Errorf("failed to stage '%v': %v", want.name, err)
			}
			staged = true
			break
		}
		if !staged && want.required {
			return fmt.Errorf("could not find '%v' for %v; searched %v",
				want.name, triple, strings.Join(candidates, ", "))
		}
	}
	return nil
}

// verifyBundleTarget asserts every path Unix.cmake resolves from
// ${CMAKE_SYSROOT}, plus llvm-objcopy, which UBT runs from the same bin/. Keep
// this list in sync with
// Engine/Source/ThirdParty/CMake/PlatformScripts/Unix/Unix.cmake.
func (b *Builder) verifyBundleTarget(llvmVersion LLVMVersion, host HostType, dst, triple, ext string) error {
	res := fmt.Sprintf("lib/clang/%d", llvmVersion.major)
	required := []string{
		"bin/clang" + ext,
		"bin/clang++" + ext,
		"bin/llvm-ar" + ext,
		"bin/lld" + ext,
		"bin/llvm-objcopy" + ext,
		"bin/" + triple + "-ranlib" + ext,
		"bin/" + triple + "-as" + ext,
		"bin/" + triple + "-nm" + ext,
		"bin/" + triple + "-objcopy" + ext,
		"bin/" + triple + "-objdump" + ext,
		"lib64/libc++.a",
		"lib64/libc++abi.a",
		// clang resolves its resource dir as <bin>/../lib/clang/<major>.
		// stddef.h standing in for the 241 builtin headers, and
		// libclang_rt.builtins.a for the runtimes every link needs.
		res + "/include/stddef.h",
		res + "/lib/" + triple + "/libclang_rt.builtins.a",
	}
	missing := []string{}
	for _, rel := range required {
		if !fs.IsFile(path.Join(dst, rel)) {
			missing = append(missing, rel)
		}
	}
	for _, rel := range []string{"include/c++/v1", "usr/include"} {
		if !fs.IsDir(path.Join(dst, rel)) {
			missing = append(missing, rel+"/")
		}
	}
	if len(missing) > 0 {
		return fmt.Errorf("bundle for %v is missing paths Unix.cmake requires:\n  %v",
			triple, strings.Join(missing, "\n  "))
	}
	if err := verifyTargetSymbolizer(path.Join(dst, "bin", "llvm-symbolizer"), triple); err != nil {
		return err
	}
	// Only the Linux bundle. The Windows bundle is consumed exclusively on
	// Windows, where CRLF headers are unremarkable, so rewriting them there
	// would be churn for no reader's benefit.
	if host.os != platform.Linux {
		return nil
	}
	return b.normalizeBundleLineEndings(llvmVersion, dst, triple)
}

// verifyTargetSymbolizer checks that the symbolizer at p is a Linux executable
// for triple's architecture. A host build in its place stages without error and
// fails only when a sanitizer report on the target tries to run it.
func verifyTargetSymbolizer(p, triple string) error {
	want := map[string]elf.Machine{
		tripleLinuxX64:   elf.EM_X86_64,
		tripleLinuxArm64: elf.EM_AARCH64,
	}[triple]
	f, err := elf.Open(p)
	if err != nil {
		return fmt.Errorf("bundle for %v needs a Linux llvm-symbolizer at '%v': %w", triple, p, err)
	}
	defer f.Close()
	if f.Machine != want {
		return fmt.Errorf("'%v' is built for %v, but target %v needs %v", p, f.Machine, triple, want)
	}
	return nil
}

// normalizeBundleLineEndings rewrites any CRLF in the staged headers to LF.
//
// Two routes produce CRLF on a Windows build. Headers copied out of the LLVM
// checkout come from git, which renders CRLF by default (see fetchTag), and
// those CMake generates during the libc++ install get the host's native
// endings. Normalizing the staged copy covers both and leaves the Windows
// bundle as the host produced it.
//
// The effect is cosmetic, since clang parses either, but it keeps the Linux
// bundle byte-comparable across hosts. Sysroot trees are excluded, since they
// come from a tar archive that translates nothing.
func (b *Builder) normalizeBundleLineEndings(llvmVersion LLVMVersion, dst, triple string) error {
	roots := []string{
		path.Join("include", "c++", "v1"),
		fmt.Sprintf("lib/clang/%d/include", llvmVersion.major),
	}
	converted := 0
	for _, root := range roots {
		absRoot := path.Join(dst, root)
		if !fs.IsDir(absRoot) {
			continue
		}
		// os.DirEntry rather than fs.DirEntry: the fs identifier is our own
		// utils/fs package here, which shadows io/fs.
		err := filepath.WalkDir(absRoot, func(p string, d os.DirEntry, err error) error {
			if err != nil {
				return err
			}
			if d.IsDir() {
				return nil
			}
			content, err := os.ReadFile(p)
			if err != nil {
				return fmt.Errorf("failed to read staged header '%v': %v", p, err)
			}
			if !bytes.Contains(content, []byte("\r\n")) {
				return nil
			}
			info, err := d.Info()
			if err != nil {
				return fmt.Errorf("failed to stat staged header '%v': %v", p, err)
			}
			// Only CRLF pairs, so a lone CR inside a string literal survives.
			normalized := bytes.ReplaceAll(content, []byte("\r\n"), []byte("\n"))
			if err := os.WriteFile(p, normalized, info.Mode().Perm()); err != nil {
				return fmt.Errorf("failed to rewrite staged header '%v': %v", p, err)
			}
			converted++
			return nil
		})
		if err != nil {
			return err
		}
	}
	if converted > 0 {
		b.log("normalized %v header(s) from CRLF to LF for %v", converted, triple)
	}
	return nil
}

// writeBundleArchives emits the distributable artifacts for an assembled bundle.
// HostLinux gets the .tar.gz that SetupToolchain.sh downloads from the CDN;
// HostWin64 gets a .zip for AutoSDK ingest, and its staging directory is handed
// to NSIS as SOURCE_TOOLCHAIN_DIR.
func (b *Builder) writeBundleArchives(llvmVersion LLVMVersion, host HostType, root string) error {
	outDir := b.bundleOutputDir(llvmVersion)
	if err := fs.Mkdir(outDir); err != nil {
		return err
	}
	version := llvmVersion.toolchainVersion()

	if host.os == platform.Linux {
		// Name and shape are fixed by SetupToolchain.sh:26-28,76: it fetches
		// native-linux-<version>.tar.gz and untars it into
		// Extras/ThirdPartyNotUE/SDKs/HostLinux/Linux_x64/, so <version>/ must
		// be the archive's single top-level entry.
		out := path.Join(outDir, "native-linux-"+version+".tar.gz")
		if err := writeTarGz(out, root, version); err != nil {
			return err
		}
		b.log("bundle: wrote %v", out)
		return nil
	}

	out := path.Join(outDir, version+"-windows.zip")
	if err := writeZip(out, root, version); err != nil {
		return err
	}
	b.log("bundle: wrote %v", out)

	return b.buildInstaller(root, outDir, version)
}

// buildInstaller compiles the NSIS installer, which is the actual deliverable
// for Windows hosts the way the .tar.gz is for Linux ones. This was the tail end
// of RunMe.bat; the bundle step now owns it.
//
// A missing NSIS is not an error: it is an external dependency that is not on
// every build machine, and RunMe.bat skipped installer creation the same way.
func (b *Builder) buildInstaller(root, outDir, version string) error {
	outFile := path.Join(outDir, version+".exe")
	if !fs.IsFile(b.tools.makensis) {
		b.log("bundle: skipping installer, makensis not found at '%v' "+
			"(install NSIS, or set NSIS_BIN to its Bin directory)", b.tools.makensis)
		// An installer left by an earlier run would no longer match the
		// archives written beside it.
		if err := os.Remove(outFile); err != nil && !os.IsNotExist(err) {
			return fmt.Errorf("failed to remove stale installer '%v': %v", outFile, err)
		}
		return nil
	}

	nsi := path.Join(b.paths.ProjectRoot,
		"Engine/Build/BatchFiles/Linux/Toolchain/InstallerScript.nsi")
	if !fs.IsFile(nsi) {
		return fmt.Errorf("installer script not found at '%v'", nsi)
	}

	// SOURCE_TOOLCHAIN_DIR is pasted straight into `File /r "${...}\*.*"`, so
	// it has to be a native Windows path. OUTPUT_FILE has to be absolute: NSIS
	// resolves a relative OutFile against the directory holding the .nsi rather
	// than makensis's working directory, so a bare name deposits a 450MB
	// installer in the depot tree beside the script.
	b.log("bundle: creating %v.exe", version)
	_, err := b.invoke(b.tools.makensis, outDir,
		"/V4",
		"/DSOURCE_TOOLCHAIN_DIR="+filepath.FromSlash(root),
		"/DTOOLCHAIN_VERSION="+version,
		"/DOUTPUT_FILE="+filepath.FromSlash(outFile),
		filepath.FromSlash(nsi))
	if err != nil {
		return fmt.Errorf("makensis failed for '%v': %v", version, err)
	}
	// Checked rather than assumed: makensis reports a relative OutFile it could
	// not honour as success, so without this the log would claim an installer
	// that is not there.
	if !fs.IsFile(outFile) {
		return fmt.Errorf("makensis reported success but no installer at '%v'", outFile)
	}
	b.log("bundle: wrote %v", outFile)
	return nil
}

// writeTarGz archives root as <prefix>/... with Unix permissions set explicitly.
// This runs on Windows, where NTFS carries no mode bits, so anything derived
// from the filesystem would extract non-executable and the toolchain would be
// unusable. Modes are assigned by location instead: 0755 for directories and for
// files under bin/ or libexec/, 0644 otherwise.
func writeTarGz(out, root, prefix string) error {
	f, err := os.Create(out)
	if err != nil {
		return fmt.Errorf("failed to create '%v': %v", out, err)
	}
	defer f.Close()

	gz := gzip.NewWriter(f)
	tw := tar.NewWriter(gz)

	// Close tar then gzip explicitly and check both. Deferring them would run
	// after this function's return value was already decided, so a failed
	// flush, which is the likely outcome of running out of disk part way
	// through a 500MB artifact, would yield a silently truncated archive and a
	// nil error.
	walkErr := filepath.Walk(root, func(p string, info os.FileInfo, err error) error {
		if err != nil {
			return err
		}
		rel, err := filepath.Rel(root, p)
		if err != nil {
			return err
		}
		if rel == "." {
			return nil
		}
		name := path.Join(prefix, filepath.ToSlash(rel))

		hdr, err := tar.FileInfoHeader(info, "")
		if err != nil {
			return err
		}
		hdr.Name = name
		hdr.Uid, hdr.Gid = 0, 0
		hdr.Uname, hdr.Gname = "", ""
		// Zero the timestamps: the archive should be reproducible for a given
		// input tree, and mtimes from a Windows checkout carry no useful
		// information for a Linux consumer.
		hdr.ModTime = time.Time{}
		hdr.AccessTime = time.Time{}
		hdr.ChangeTime = time.Time{}

		switch {
		case info.IsDir():
			hdr.Mode = 0755
			hdr.Name += "/"
		case isExecutablePath(name):
			hdr.Mode = 0755
		default:
			hdr.Mode = 0644
		}

		if err := tw.WriteHeader(hdr); err != nil {
			return err
		}
		if info.IsDir() {
			return nil
		}
		src, err := os.Open(p)
		if err != nil {
			return err
		}
		defer src.Close()
		_, err = io.Copy(tw, src)
		return err
	})
	if walkErr != nil {
		return walkErr
	}
	if err := tw.Close(); err != nil {
		return fmt.Errorf("failed to finalise tar for '%v': %v", out, err)
	}
	if err := gz.Close(); err != nil {
		return fmt.Errorf("failed to finalise gzip for '%v': %v", out, err)
	}
	if err := f.Close(); err != nil {
		return fmt.Errorf("failed to close '%v': %v", out, err)
	}
	return nil
}

// isExecutablePath reports whether an archive entry should be mode 0755. The
// toolchain's executables live in bin/ or libexec/, where the GNU cross tools
// also ship extensionless scripts (<triple>-ldd, <triple>-populate).
//
// Shell scripts are executable wherever they sit, which matters for
// build/scripts/ at the bundle root. Shared libraries are deliberately not
// covered, so lib64/*.so* get 0644, since ld.so mmaps them and needs read
// rather than execute.
func isExecutablePath(name string) bool {
	if strings.HasSuffix(name, ".sh") {
		return true
	}
	for _, part := range strings.Split(path.Dir(name), "/") {
		if part == "bin" || part == "libexec" {
			return true
		}
	}
	return false
}

// writeZip archives root as <prefix>/... The Windows bundle is consumed by
// AutoSDK ingest and by NSIS on a Windows host, so mode bits are irrelevant
// here; the deflate default matches what build_linux_toolchain.sh produced.
func writeZip(out, root, prefix string) error {
	f, err := os.Create(out)
	if err != nil {
		return fmt.Errorf("failed to create '%v': %v", out, err)
	}
	defer f.Close()

	zw := zip.NewWriter(f)

	// Closed explicitly for the same reason as writeTarGz: the central
	// directory is written by Close, so deferring it would hide a failure to
	// write it behind a nil return.
	walkErr := filepath.Walk(root, func(p string, info os.FileInfo, err error) error {
		if err != nil {
			return err
		}
		if info.IsDir() {
			return nil
		}
		rel, err := filepath.Rel(root, p)
		if err != nil {
			return err
		}
		w, err := zw.Create(path.Join(prefix, filepath.ToSlash(rel)))
		if err != nil {
			return err
		}
		src, err := os.Open(p)
		if err != nil {
			return err
		}
		defer src.Close()
		_, err = io.Copy(w, src)
		return err
	})
	if walkErr != nil {
		return walkErr
	}
	if err := zw.Close(); err != nil {
		return fmt.Errorf("failed to finalise zip for '%v': %v", out, err)
	}
	if err := f.Close(); err != nil {
		return fmt.Errorf("failed to close '%v': %v", out, err)
	}
	return nil
}

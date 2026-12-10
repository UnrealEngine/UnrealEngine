// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Package uepaths is the shared on-disk layout for the EpicClang tools. It
// locates the UE project root and derives the intermediate build and install
// directories that the build script writes and the other tools read back.
//
// Every function returns a real path in forward-slash form. For the substDrive
// alias used by reproducible builds, see SubstDrive.
package uepaths

import (
	"fmt"
	"os"
	"path"
	"path/filepath"
	"runtime"
	"strings"

	"epicgames.com/epicclang/Scripts/utils/platform"
	"sort"
)

// SubstDrive is the virtual drive the build script maps onto the project root,
// so that every source path fed to the compiler is identical across machines.
// Debug info records paths spelled with this drive, so the symbolize tool
// rewrites the prefix back to the real project root.
const SubstDrive = "L:"

// projectRootMarker is the file whose presence identifies the UE project root.
const projectRootMarker = "RunUBT.bat"

// ProjectRoot returns the UE project root by walking up from this package's
// source directory until it finds the project-root marker file.
func ProjectRoot() (string, error) {
	dir := scriptDir()
	for dir != "." {
		if isFile(path.Join(dir, projectRootMarker)) {
			return dir, nil
		}
		parent := path.Dir(dir)
		if parent == dir {
			break
		}
		dir = parent
	}
	return "", fmt.Errorf("could not find project root (no %v found above %v)", projectRootMarker, scriptDir())
}

// scriptDir returns the directory of this source file. Under "go run" the Go
// toolchain preserves the real source path in the debug info that
// runtime.Caller reads, so this resolves to the on-disk package directory.
func scriptDir() string {
	_, file, _, ok := runtime.Caller(1)
	if !ok {
		return ""
	}
	dir := filepath.ToSlash(filepath.Dir(file))
	// Normalize the drive letter to uppercase. runtime.Caller() may return a
	// lowercase drive letter when invoked from certain shells (e.g. git bash /
	// mingw), causing cmake arg hash mismatches and full rebuilds.
	if len(dir) >= 2 && dir[1] == ':' {
		dir = strings.ToUpper(dir[:1]) + dir[1:]
	}
	return dir
}

// Intermediate returns the EpicClang intermediate directory beneath the project
// root, e.g. <root>/Engine/Intermediate/EpicClang.
func Intermediate(root string) string {
	return path.Join(root, "Engine/Intermediate/EpicClang")
}

// LLVMDir returns the intermediate directory that holds the source and build
// artifacts for a given LLVM version, e.g. .../EpicClang/llvm-23.
func LLVMDir(root string, version int) string {
	return path.Join(Intermediate(root), fmt.Sprintf("llvm-%d", version))
}

// TargetTree returns the per-target, per-build-type, per-sysroot tree beneath an
// LLVM version, e.g. .../llvm-23/clang-release-rockylinux8. target is "clang" or
// "compiler-rt", buildType is the lowercase cmake build type, and sysrootTag
// names the sysroot generation.
//
// One LLVM version can be built against several sysroot generations. Those
// builds share a source checkout but no object files, since the sysroot feeds
// every Linux-target compile, so without the tag they would overwrite each other
// in place. The checkout therefore sits outside this tree, under LLVMDir.
func TargetTree(root string, version int, target, buildType, sysrootTag string) string {
	return path.Join(LLVMDir(root, version), fmt.Sprintf("%s-%s-%s", target, buildType, sysrootTag))
}

// TargetTrees returns every per-target tree on disk for an LLVM version and
// build type, across all sysroot generations, for callers locating a host binary
// that is identical whichever sysroot produced it. Tagged trees come first,
// followed by one named without a sysroot tag if present. Returns nil when the
// version directory does not exist, so callers can range over the result.
//
// The directory is listed rather than globbed, so glob metacharacters in the
// project root cannot hide trees that exist.
func TargetTrees(root string, version int, target, buildType string) []string {
	dir := LLVMDir(root, version)
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil
	}
	untagged := fmt.Sprintf("%s-%s", target, buildType)
	var tagged []string
	hasUntagged := false
	for _, e := range entries {
		switch name := e.Name(); {
		case !e.IsDir():
		case name == untagged:
			hasUntagged = true
		case strings.HasPrefix(name, untagged+"-"):
			tagged = append(tagged, path.Join(dir, name))
		}
	}
	sort.Strings(tagged)
	if hasUntagged {
		tagged = append(tagged, path.Join(dir, untagged))
	}
	return tagged
}

// BuildDir returns the cmake build directory for a target and flavor, e.g.
// .../clang-release-rockylinux8/build/windows-x64. flavor is the host flavor for clang
// builds (windows-x64, linux-arm64, ...) or the target triple for compiler-rt.
func BuildDir(root string, version int, target, buildType, sysrootTag, flavor string) string {
	return path.Join(TargetTree(root, version, target, buildType, sysrootTag), "build", flavor)
}

// InstallDir returns the cmake install directory for a target and flavor, e.g.
// .../clang-release-rockylinux8/install/windows-x64.
func InstallDir(root string, version int, target, buildType, sysrootTag, flavor string) string {
	return path.Join(TargetTree(root, version, target, buildType, sysrootTag), "install", flavor)
}

// DeployRoot returns the directory the built toolchain is deployed to for a
// host operating system, e.g. <root>/Engine/Binaries/Win64/EpicClang, with one
// numbered subdirectory per LLVM version. Panics on an unhandled OS, which is a
// programming error rather than a condition to recover from.
func DeployRoot(root string, hostOS platform.OS) string {
	switch hostOS {
	case platform.Windows:
		return path.Join(root, "Engine/Binaries/Win64/EpicClang")
	case platform.Linux:
		return path.Join(root, "Engine/Binaries/Linux/EpicClang")
	case platform.Mac:
		return path.Join(root, "Engine/Binaries/Mac/EpicClang")
	default:
		panic(fmt.Sprintf("no deploy root for host operating system %q", hostOS))
	}
}

// DeployBinDir returns the deployed compiler binaries directory for a host
// operating system, LLVM version and host architecture, e.g.
// <root>/Engine/Binaries/Win64/EpicClang/23/bin/x64.
func DeployBinDir(root string, hostOS platform.OS, version int, arch platform.Arch) string {
	return path.Join(DeployRoot(root, hostOS), fmt.Sprintf("%d", version), "bin", string(arch))
}

// isFile reports whether a file exists at path. Kept local so uepaths has no
// dependency on the fs package.
func isFile(p string) bool {
	info, err := os.Stat(p)
	return err == nil && !info.IsDir()
}

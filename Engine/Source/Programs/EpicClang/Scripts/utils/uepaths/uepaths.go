// Copyright Epic Games, Inc. All Rights Reserved.

// Package uepaths is the single source of truth for the on-disk layout that the
// EpicClang tools share: locating the UE project root, and deriving the
// intermediate build and install directories that the build script writes and
// the other tools read back.
//
// All functions here return real on-disk paths in forward-slash form. The
// substDrive alias that the build script maps for reproducible builds is a
// separate concern; see SubstDrive.
package uepaths

import (
	"fmt"
	"os"
	"path"
	"path/filepath"
	"runtime"
	"strings"

	"epicgames.com/epicclang/Scripts/utils/platform"
)

// SubstDrive is the virtual drive letter that the build script maps onto the
// project root via the Windows "subst" command so that every source path fed
// into the compiler is identical across machines. Absolute paths recorded in
// the build's debug info (and therefore in the PDBs) are spelled with this
// drive, so the symbolize tool rewrites this prefix back to the real project
// root when reporting source locations.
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
// artifacts for a given LLVM version, e.g. .../EpicClang/llvm-20.
func LLVMDir(root string, version int) string {
	return path.Join(Intermediate(root), fmt.Sprintf("llvm-%d", version))
}

// TargetTree returns the per-target, per-build-type tree beneath an LLVM
// version, e.g. .../llvm-20/clang-release. target is the build target name
// ("clang" or "compiler-rt") and buildType is the lowercase cmake build type
// ("release", "debug", ...).
func TargetTree(root string, version int, target, buildType string) string {
	return path.Join(LLVMDir(root, version), fmt.Sprintf("%s-%s", target, buildType))
}

// BuildDir returns the cmake build directory for a target and flavor, e.g.
// .../clang-release/build/windows-x64. flavor is the host flavor for clang
// builds (windows-x64, linux-arm64, ...) or the target triple for compiler-rt.
func BuildDir(root string, version int, target, buildType, flavor string) string {
	return path.Join(TargetTree(root, version, target, buildType), "build", flavor)
}

// InstallDir returns the cmake install directory for a target and flavor, e.g.
// .../clang-release/install/windows-x64.
func InstallDir(root string, version int, target, buildType, flavor string) string {
	return path.Join(TargetTree(root, version, target, buildType), "install", flavor)
}

// DeployRoot returns the directory the built toolchain is deployed to for a
// host operating system, e.g. <root>/Engine/Binaries/Win64/EpicClang. Each LLVM
// version occupies a numbered subdirectory beneath it. An unhandled operating
// system is a programming error rather than a condition to recover from, so it
// panics.
func DeployRoot(root string, hostOS platform.OS) string {
	switch hostOS {
	case platform.Windows:
		return path.Join(root, "Engine/Binaries/Win64/EpicClang")
	case platform.Linux:
		return path.Join(root, "Engine/Binaries/Linux/EpicClang")
	default:
		panic(fmt.Sprintf("no deploy root for host operating system %q", hostOS))
	}
}

// DeployBinDir returns the deployed compiler binaries directory for a host
// operating system, LLVM version and host architecture, e.g.
// <root>/Engine/Binaries/Win64/EpicClang/20/bin/x64.
func DeployBinDir(root string, hostOS platform.OS, version int, arch platform.Arch) string {
	return path.Join(DeployRoot(root, hostOS), fmt.Sprintf("%d", version), "bin", string(arch))
}

// isFile reports whether a file exists at path. Kept local so uepaths has no
// dependency on the fs package.
func isFile(p string) bool {
	info, err := os.Stat(p)
	return err == nil && !info.IsDir()
}

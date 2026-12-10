// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Toolchain/Toolchain.h"    // For `ECompilerResult`
#include "uLang/Syntax/VstNode.h"

namespace Verse
{
namespace Vst
{
struct Snippet;
struct Node;
struct Clause;
}    // namespace Vst
}    // namespace Verse

namespace uLang
{
struct SPackageRef;
class IFileSystem;
class CSemanticProgram;

namespace DigestUtils
{

enum class EDigestWriteFlags : uint8_t
{
    None = 0,
    WriteDigests = 1 << 0,
    WriteMemoryPackages = 1 << 1,
    OnlyUserAssetDigests = 1 << 3,
    AmalgamateDigests = 1 << 4,
    WriteVerseProjectFile = 1 << 5,
    WriteVSCodeWorkspaceFile = 1 << 6,
};

// Enum bit operators are AUTORTFM_ENABLE'd as this module defaults to AutoRTFM-disable,
// and they're pure.
ULANG_ENUM_BIT_FLAGS(EDigestWriteFlags, AUTORTFM_ENABLE inline);

ULANGDIGESTS_API bool DoesPackageHaveSourceAvailable(const CSourcePackage& Package, IFileSystem& FileSystem);

ULANGDIGESTS_API int32_t RemoveEmptyModulesFromVst(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Vst);

ULANGDIGESTS_API ECompilerResult ParseTextToVstSnippet(const CUTF8String& Text, Verse::Vst::TNodeRef<Verse::Vst::Snippet>& OutVst, TSPtr<CDiagnostics>& OutDiagnostics);

/**
 * Gets the digest to write for a package.
 *
 * If FilterVersePath is set, the digest is regenerated from Program to contain only the definitions accessible from the module at
 * that Verse path, with Notes prepended if given. Otherwise, the package's stored digest is returned.
 */
ULANGDIGESTS_API TOptional<CSourcePackage::SVersionedDigest> GetDigestToWrite(const CSourcePackage& Package, const TSPtr<CSemanticProgram>& Program, const TOptional<CUTF8String>& FilterVersePath, const CUTF8String* Notes = nullptr);

/**
 * Amalgamates several VRIs into a single Verse digest file.
 *
 * @param Project                           The project to search for packages.
 *
 * @param Program                           The semantic program the project was built into. Required when FilterVersePath is set.
 *
 * @param FilterVersePath                   If set, each package's digest is regenerated to contain only the definitions accessible from
 *                                          the module at this Verse path. Otherwise, each package's stored digest is used as-is.
 *
 * @param RootVRI                           Any package with a VRI under this root will be amalgamated
 *
 * @param EffectiveVerseVersion             Only packages with the given effective Verse version will be amalgamated
 *
 * @param bAmalgamatePackagesWithSource     Determines if packages that have source code available should also get amalgamated. Useful for scenarios where Verse source
 *                                          code is available, but digest amalgamation is needed for testing the amalgamation code.
 *
 * @param HiddenPackageNames                Packages to skip when amalgamating, mapped to the amalgamated package they belong to (empty if hidden)
 *
 * @param OutAmalgamatedDigest              Storage for the amalgamated digest source text itself.
 *
 * @param OutPackagesAmalgamated            Storage for the packages that were actually amalgamated.
 *
 * @param OutDependencyPackages             Storage for the packages that the amalgamated digests depend on.
 *
 * @param FileSystem                        Filesystem interface to use for OS operations.
 *
 * @return                                  The number of packages that got amalgamated.
 */
ULANGDIGESTS_API int32_t AmalgamateDigestsUnderRoot(const TSRef<CSourceProject>& Project, const TSPtr<CSemanticProgram>& Program, const TOptional<CUTF8String>& FilterVersePath, const CUTF8String& RootVRI, const uint32_t EffectiveVerseVersion, const bool bAmalgamatePackagesWithSource,
    const TMap<CUTF8String, CUTF8String>& HiddenPackageNames, CUTF8String& OutAmalgamatedDigest, TArray<TSRef<CSourcePackage>>& OutPackagesAmalgamated, TArray<CUTF8String>& OutDependencyPackages, IFileSystem& FileSystem);

ULANGDIGESTS_API SPackageRef CreateAmalgamatedDigestPackage(const CUTF8StringView& PackageName, const CUTF8StringView& PackageDirectoryPath, const CUTF8StringView& VRI, const CUTF8StringView& DigestBaseFileName, const TArray<CUTF8String>& DependencyPackages);

ULANGDIGESTS_API bool WriteAmalgamatedDigestWithVRI(const CUTF8StringView& DirectoryPath, const CUTF8StringView& VRI, const CUTF8StringView& DigestText, const CUTF8StringView& DigestBaseFileName,
    const TArray<CUTF8String>& DependencyPackages, CUTF8String& OutDigestFilePath, SPackageRef& OutNewDigestPackage, IFileSystem& FileSystem);

ULANGDIGESTS_API int32_t CreateAmalgamatedDigestsPackages(const TSRef<CSourceProject>& Project, const TSPtr<CSemanticProgram>& Program, const TOptional<CUTF8String>& FilterVersePath, const CUTF8String& ProjectDirectory, const CUTF8StringView& RootVRI, const CUTF8StringView& VRIDigestBaseName, const uint32_t EffectiveVerseVersion,
    const bool bAmalgamatePackagesWithSource, const CUTF8StringView& HeaderText, TMap<CUTF8String, CUTF8String>& OutHiddenPackageNames,
    CUTF8String& OutNewAmalgamatedDigestFilePath, CUTF8String& OutNewAmalgamatedDigestText, IFileSystem& FileSystem);
}    // namespace DigestUtils

// Complete string for the boilerplate header comment written to digest files.
#define EPIC_COPYRIGHT_HEADER_COMMENT                      \
    "<#\n"                                                 \
    "Copyright Epic Games, Inc. All Rights Reserved.\n"    \
    "#################################################\n"  \
    "Generated Digest of Verse API\n"                      \
    "DO NOT modify this manually!\n"                       \
    "Generated from build: %s\n"                           \
    "#################################################\n"  \
    "#>\n\n"

/// Complete string for the notice written next to the private (unfiltered) digest files.
#define EPIC_PRIVATE_DIGESTS_NOTICE                                                                        \
    "Copyright Epic Games, Inc. All Rights Reserved.\n"                                                    \
    "#################################################\n"                                                  \
    "Generated Private Digests of Verse API\n"                                                             \
    "These are private digests that contain internal implementation details.\n"                           \
    "The APIs within are not guaranteed to be stable and may change or be removed without notice.\n"       \
    "DO NOT modify these files manually!\n"                                                                \
    "Generated from build: %s\n"                                                                           \
    "#################################################\n"

/// Complete string for the boilerplate header comment written to filtered digest files, naming the Verse path they are viewed as.
#define EPIC_FILTERED_DIGEST_HEADER_COMMENT                \
    "<#\n"                                                 \
    "Copyright Epic Games, Inc. All Rights Reserved.\n"    \
    "#################################################\n"  \
    "Generated Digest of Verse API\n"                      \
    "Viewing as Verse path: %s\n"                          \
    "DO NOT modify this manually!\n"                       \
    "Generated from build: %s\n"                           \
    "#################################################\n"  \
    "#>\n\n"

}    // namespace uLang

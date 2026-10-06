// Copyright Epic Games, Inc. All Rights Reserved.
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

namespace DigestUtils
{

enum class EDigestWriteFlags : uint8_t
{
    None = 0,
    WriteDigests = 1 << 0,
    WriteMemoryPackages = 1 << 1,
    WritePublicAPIOnly = 1 << 2,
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

/**
 * Amalgamates several VRIs into a single Verse digest file.
 *
 * @param Project                           The project to search for packages.
 *
 * @param RootVRI                           Any package with a VRI under this root will be amalgamated
 * 
 * @param EffectiveVerseVersion             Only packages with the given effective Verse version will be amalgamated
 *
 * @param WriteFlags                        Flags that determine how to write the digests
 *
 * @param bIncludeEpicInternalDefinitions   Determines if `epic_internal` definitions should be included in the amalgamated digests (for internal debugging only)
 *
 * @param bAmalgamatePackagesWithSource     Determines if packages that have source code available should also get amalgamated. Useful for scenarios where Verse source
 *                                          code is available, but digest amalgamation is needed for testing the amalgamation code.
 *
 * @param ObsoletePackageNames              List of packages to skip when amalgamating digests for public
 *
 * @param OutAmalgamatedDigest              Storage for the amalgamated digest source text itself.
 *
 * @param OutPackagesAmalgamated            Storage for the packages that were actually amalgamated.
 *
 * @param FileSystem                        Filesystem interface to use for OS operations.
 *
 * @return                                  The number of packages that got amalgamated.
 */
ULANGDIGESTS_API int32_t AmalgamateDigestsUnderRoot(const TSRef<CSourceProject>& Project, const CUTF8String& RootVRI, const uint32_t EffectiveVerseVersion, const EDigestWriteFlags& WriteFlags, const bool bAmalgamatePackagesWithSource,
    const TMap<CUTF8String, CUTF8String>& ObsoletePackageNames, CUTF8String& OutAmalgamatedDigest, TArray<TSRef<CSourcePackage>>& OutPackagesAmalgamated, IFileSystem& FileSystem);

ULANGDIGESTS_API SPackageRef CreateAmalgamatedDigestPackage(const CUTF8StringView& PackageName, const CUTF8StringView& PackageDirectoryPath, const CUTF8StringView& VRI, const DigestUtils::EDigestWriteFlags WriteFlags, const CUTF8StringView& DigestBaseFileName, const TArray<TSRef<CSourcePackage>>& PackagesAmalgamated);

ULANGDIGESTS_API bool WriteAmalgamatedDigestWithVRI(const CUTF8StringView& DirectoryPath, const CUTF8StringView& VRI, const DigestUtils::EDigestWriteFlags WriteFlags, const CUTF8StringView& DigestText, const CUTF8StringView& DigestBaseFileName,
    const TArray<TSRef<CSourcePackage>>& PackagesAmalgamated, CUTF8String& OutDigestFilePath, SPackageRef& OutNewDigestPackage, IFileSystem& FileSystem);

ULANGDIGESTS_API int32_t CreateAmalgamatedDigestsPackages(const TSRef<CSourceProject>& Project, const CUTF8String& ProjectDirectory, const CUTF8StringView& RootVRI, const CUTF8StringView& VRIDigestBaseName, const uint32_t EffectiveVerseVersion,
    const DigestUtils::EDigestWriteFlags WriteFlags, const bool bAmalgamatePackagesWithSource, const CUTF8StringView& HeaderText, TMap<CUTF8String, CUTF8String>& OutObsoletePackageNames,
    TArray<SPackageRef>& OutNewAmalgamatedDigestPackages, CUTF8String& OutNewAmalgamatedDigestFilePath, CUTF8String& OutNewAmalgamatedDigestText, IFileSystem& FileSystem);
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

}    // namespace uLang

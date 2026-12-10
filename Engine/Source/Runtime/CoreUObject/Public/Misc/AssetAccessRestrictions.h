// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include <atomic>

/** Controls how package is externally referenced by other plugins and mount points */
enum class EAssetAccessSpecifier : uint8
{
	Private,
	Public,
	EpicInternal,
	Count,
};

namespace UE::AssetAccessRestrictions
{
	namespace Private
	{
		UE_INTERNAL COREUOBJECT_API EAssetAccessSpecifier GetDefaultAssetAccessSpecifier(FName PackageName, uint32 PackageFlags);

#if WITH_EDITOR
		/** Whether any package's access is overridden, so GetAssetAccessSpecifier can return Public inline when none is */
		UE_INTERNAL extern COREUOBJECT_API std::atomic<bool> GHasPackageAccessSpecifierOverrides;
#endif

		/** Removes the override of the package's access set through SetPackageAccessSpecifierOverrides, so it doesn't replace an access set on the package */
		UE_INTERNAL COREUOBJECT_API void RemovePackageAccessSpecifierOverride(FName PackageName);
	}

	/**
	 * Returns how the package with the given name and flags can be referenced from other plugins and mount points.
	 * Use this rather than testing PKG_NotExternallyReferenceable or PKG_AccessSpecifierEpicInternal directly, as a package without
	 * either flag is Public unless its access is overridden (see SetPackageAccessSpecifierOverrides).
	 * @note Safe to call from any thread, including during async loading and saving.
	 */
	inline EAssetAccessSpecifier GetAssetAccessSpecifier(FName PackageName, uint32 PackageFlags)
	{
		if (PackageFlags & PKG_NotExternallyReferenceable)
		{
			return EAssetAccessSpecifier::Private;
		}
		else if (PackageFlags & PKG_AccessSpecifierEpicInternal)
		{
			return EAssetAccessSpecifier::EpicInternal;
		}

#if WITH_EDITOR
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		if (Private::GHasPackageAccessSpecifierOverrides.load(std::memory_order_acquire))
		{
			return Private::GetDefaultAssetAccessSpecifier(PackageName, PackageFlags);
		}
		PRAGMA_ENABLE_INTERNAL_WARNINGS
#endif

		// Packages saved before access specifiers existed have no access specifier flag, and must remain public
		return EAssetAccessSpecifier::Public;
	}

	/**
	 * Returns whether MountPoint may reference Epic Internal assets.
	 * @note MountPoint is the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	UE_INTERNAL extern COREUOBJECT_API TDelegate<bool(FName /*MountPoint*/)> IsMountPointAllowedToReferenceEpicInternalAssets;

	/**
	 * Bindable override determining whether MountPoint may directly reference Private (PKG_NotExternallyReferenceable) assets in ReferencedMountPoint.
	 * Query through IsMountPointAllowedToReferencePrivateAssetsFrom() rather than this delegate directly, so the same-mount-point default applies when nothing is bound.
	 * @note This may be called during async loading, so any callback must be thread-safe and fast.
	 * @note MountPoint and ReferencedMountPoint are the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	UE_INTERNAL extern COREUOBJECT_API TDelegate<bool(FName /*MountPoint*/, FName /*ReferencedMountPoint*/)> IsMountPointAllowedToReferencePrivateAssetsFromOverride;

	/**
	 * Returns whether MountPoint may directly reference Private assets in ReferencedMountPoint. MountPoint == ReferencedMountPoint is always allowed.
	 * @note MountPoint and ReferencedMountPoint are the name of a mount without any leading or trailing slash, eg, "Game" or "MyPlugin".
	 */
	COREUOBJECT_API bool IsMountPointAllowedToReferencePrivateAssetsFrom(FName MountPoint, FName ReferencedMountPoint);

	/*
	 * Package access specifier overrides let plugins be converted to VerseAPI:1 without resaving their packages.
	 * They're internal and temporary: each override is dropped once its package is saved with its access as a flag,
	 * and this API will be removed once every converted package has been saved.
	 */
	PRAGMA_DISABLE_INTERNAL_WARNINGS

	/**
	 * Overrides the access of each listed package that has no access specifier flag, which is otherwise Public.
	 * This makes packages Private or EpicInternal without resaving them, as each package records its access as a flag the next time it's saved,
	 * which also removes its override. A Public value removes the package's override.
	 * Packages with an access specifier flag, cooked packages, compiled-in packages and runtime generated packages are unaffected.
	 * Query access with GetAssetAccessSpecifier so the overrides are applied.
	 * @note Only has an effect in editor builds, as access specifiers are only enforced there.
	 * @note Keys are full package names, eg, "/MyPlugin/Folder/Package".
	 */
	UE_INTERNAL COREUOBJECT_API void SetPackageAccessSpecifierOverrides(const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers);

	/**
	 * Parses package access specifier overrides for MountPoint from Text, adding them to OutPackageAccessSpecifiers.
	 * Each line is a package path relative to the mount point and an access specifier separated by whitespace, eg, "Folder/Package Public".
	 * Blank lines and lines starting with '#' are ignored. Lines that cannot be parsed are reported in OutErrors and skipped.
	 * @return Whether every line was parsed.
	 */
	UE_INTERNAL COREUOBJECT_API bool ParsePackageAccessSpecifierOverrides(FStringView MountPoint, FStringView Text, TMap<FName, EAssetAccessSpecifier>& OutPackageAccessSpecifiers, TArray<FString>& OutErrors);

	/**
	 * Formats package access specifier overrides for MountPoint in the form read by ParsePackageAccessSpecifierOverrides, one package per line sorted by path.
	 * Packages outside MountPoint are skipped.
	 */
	UE_INTERNAL COREUOBJECT_API FString FormatPackageAccessSpecifierOverrides(FStringView MountPoint, const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers);

	/**
	 * Removes the lines for PackageNames from package access specifier overrides Text for MountPoint, as read by ParsePackageAccessSpecifierOverrides.
	 * Every other line is kept byte for byte, including comments, ordering and line endings, so the edit merges as a pure line removal.
	 * @return The number of lines removed.
	 */
	UE_INTERNAL COREUOBJECT_API int32 RemovePackageAccessSpecifierOverrides(FStringView MountPoint, FStringView Text, const TSet<FName>& PackageNames, FString& OutText);

	/** Returns the package access specifier overrides file of the plugin in PluginBaseDir, ie, "<PluginBaseDir>/Config/AssetAccessSpecifierOverrides.txt" */
	UE_INTERNAL COREUOBJECT_API FString GetPackageAccessSpecifierOverridesFilename(FStringView PluginBaseDir);

	/**
	 * Reads the package access specifier overrides file of MountPoint and applies its overrides (see SetPackageAccessSpecifierOverrides),
	 * adding them to OutPackageAccessSpecifiers keyed by full package name.
	 * Each file is read once per process: later calls apply and return the overrides it listed when this process last read or wrote it, less those removed since,
	 * without reading it again.
	 * A missing file is not an error. Lines that cannot be parsed are reported in OutErrors by the call that reads the file, and skipped.
	 * @note Thread-safe.
	 * @return Whether this call reported no error.
	 */
	UE_INTERNAL COREUOBJECT_API bool LoadPackageAccessSpecifierOverridesFile(FStringView MountPoint, const FString& Filename, TMap<FName, EAssetAccessSpecifier>& OutPackageAccessSpecifiers, TArray<FString>& OutErrors);

	/** A mount point and its package access specifier overrides file */
	struct UE_INTERNAL FPackageAccessSpecifierOverridesFile
	{
		FString MountPoint;
		FString Filename;
	};

	/**
	 * Loads each file as LoadPackageAccessSpecifierOverridesFile does, but reads the files in parallel and applies all of their overrides at once.
	 * Each error is prefixed with the filename of the file it's in.
	 */
	UE_INTERNAL COREUOBJECT_API void LoadPackageAccessSpecifierOverridesFiles(TConstArrayView<FPackageAccessSpecifierOverridesFile> Files, TArray<FString>& OutErrors);

	/**
	 * Returns whether this process loaded or wrote the override of PackageName in its mount point's overrides file and hasn't removed it since,
	 * ie, whether RemovePackageAccessSpecifierOverridesFromFile may remove its line. Doesn't access the file.
	 */
	UE_INTERNAL COREUOBJECT_API bool IsPackageListedInPackageAccessSpecifierOverridesFile(FName PackageName);

	/** How a package access specifier overrides file was changed on disk */
	enum class UE_INTERNAL EPackageAccessSpecifierOverridesFileResult : uint8
	{
		Unchanged,
		Created,
		Modified,
		Deleted,
		Failed,
	};

	/**
	 * Gives each package in PackageAccessSpecifiers its access in the overrides file of MountPoint, where a Public value removes its line,
	 * then applies the file's overrides (see SetPackageAccessSpecifierOverrides).
	 * The file is rewritten sorted, created if needed, or deleted once it lists no override, and is only written when its contents change.
	 * It's loaded first if this process hasn't loaded it (see LoadPackageAccessSpecifierOverridesFile), or read again if its timestamp or size changed
	 * since this process last read or wrote it, applying what changed to the overrides, so lines synced since are kept.
	 * A read-only file is made writable first, leaving any revision control step to the caller.
	 * Fails without changing the file if it has lines that cannot be parsed, as rewriting it would drop them.
	 */
	UE_INTERNAL COREUOBJECT_API EPackageAccessSpecifierOverridesFileResult UpdatePackageAccessSpecifierOverridesFile(FStringView MountPoint, const FString& Filename,
		const TMap<FName, EAssetAccessSpecifier>& PackageAccessSpecifiers, TArray<FString>& OutErrors);

	/**
	 * Removes the lines for PackageNames from the overrides file of MountPoint, keeping every other line byte for byte (see RemovePackageAccessSpecifierOverrides).
	 * Only the lines this process loaded or wrote are removed (see IsPackageListedInPackageAccessSpecifierOverridesFile), as a line it never applied
	 * can't have been recorded by a save, and the file isn't accessed when none of PackageNames is listed. If the file's timestamp or size changed since
	 * this process last read or wrote it, it's read again first and what changed is applied to the overrides of the other packages, so the edit neither
	 * drops the lines it gained nor restores the ones it lost. The overrides of PackageNames are left to the caller.
	 * The file is deleted once it lists no override; lines that cannot be parsed keep it for the user to fix. A read-only file is made writable first,
	 * leaving any revision control step to the caller.
	 */
	UE_INTERNAL COREUOBJECT_API EPackageAccessSpecifierOverridesFileResult RemovePackageAccessSpecifierOverridesFromFile(FStringView MountPoint, const FString& Filename, const TSet<FName>& PackageNames);

	PRAGMA_ENABLE_INTERNAL_WARNINGS
}

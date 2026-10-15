// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

class FText;
class UObject;
struct FAssetData;
struct FSoftObjectPath;

/**
 * What an API for scripts needs to treat assets the way the editor UI does: the permission lists a project such as
 * UEFN sets (assets a user may see, edit or reference), and the content browser virtual paths users see
 * (e.g. "/All/MyProject/..." in UEFN), which differ from internal package paths.
 */
namespace AssetScriptingUtils
{
	enum class EAssetAccess : uint8
	{
		Allowed,
		/** IAssetTools::IsObjectPathAllowed refuses the asset path. */
		PathNotAllowed,
		/** The asset, or the folder of a new asset, is hidden from the user (folder or class permission lists). */
		NotVisible,
		/** The asset can be seen but not edited, or the folder of a new asset is not writable (writable folder permission list). */
		ReadOnly,
	};

	/** Whether a user could see the asset, and edit it if bRequireWritable, in the content browser. */
	ASSETTOOLS_API EAssetAccess GetAssetAccess(const UObject& Asset, bool bRequireWritable);

	/**
	 * GetAssetAccess for an asset given by path, read from its asset registry entry so that it is not loaded.
	 * An asset the registry does not know is only checked against IAssetTools::IsObjectPathAllowed.
	 */
	ASSETTOOLS_API EAssetAccess GetAssetAccess(const FSoftObjectPath& ObjectPath, bool bRequireWritable);

	/** Whether a user could create an asset at ObjectPath ("/Package/Path/Name.Name"): its folder visible and writable, its path allowed. */
	ASSETTOOLS_API EAssetAccess GetNewAssetAccess(const FString& ObjectPath);

	/**
	 * Whether ReferencingAsset may reference ReferencedAsset, by the editor's asset reference filter (e.g. UEFN refuses
	 * references to content of another project), as the editor's asset pickers apply it.
	 * @param OutFailureReason Why the reference is refused, as the filter gives it (may be empty).
	 */
	ASSETTOOLS_API bool PassesAssetReferenceFilter(const UObject* ReferencingAsset, const FAssetData& ReferencedAsset, FText* OutFailureReason = nullptr);

	/**
	 * Converts a path a user gave, which may be a content browser virtual path, to an internal path. Collapses ".." and
	 * duplicate slashes first, so that they cannot hide a mount point from the conversion or a permission list.
	 * @return False if a ".." cannot be collapsed; OutInternalPath is then the path as far as it was normalized.
	 */
	ASSETTOOLS_API bool TryConvertToInternalPath(const FString& Path, FString& OutInternalPath);

	/** The content browser virtual path of an internal package or object path, or the path itself when it has none. */
	ASSETTOOLS_API FString ConvertToVirtualPath(const FString& InternalPath);
}

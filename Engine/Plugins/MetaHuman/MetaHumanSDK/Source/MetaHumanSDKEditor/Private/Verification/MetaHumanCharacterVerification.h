// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AssetRegistry/AssetData.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "Verification/MetaHumanCharacterTypesVerificationExtensionBase.h"

class UGroomAsset;
class UMetaHumanAssetReport;
class USkeletalMesh;

namespace UE::MetaHuman
{
/**
 * Find all Wardrobe Items stored directly in FolderPath.
 *
 * Matches on the Asset Registry's recorded class path, so this works even when the plugin providing
 * the Wardrobe Item class is not enabled. Which of the results, if any, belongs to a given asset can
 * only be established by reading PrincipalAsset, which needs that plugin.
 */
TArray<FAssetData> FindWardrobeItemsInFolder(FName FolderPath);

/**
 * Verify the Wardrobe Item that references MainAsset in MainAsset's folder.
 *
 * Resolves the Wardrobe Item via FMetaHumanCharacterVerification::FindWardrobeItemForPrincipal and
 * invokes TypeVerifier with the resolved asset, which is the only path that runs type-specific
 * verification. The reports emitted are:
 * - warning when no Wardrobe Item is paired with MainAsset, which is a supported authoring state.
 *   Wardrobe Items in the folder belonging to other assets do not change this;
 * - error when a Wardrobe Item is present but the MetaHuman Creator plugin is unavailable to inspect it;
 * - error when WI_<MainAssetName> exists but does not reference MainAsset as its Principal Asset;
 * - warning when the resolved Wardrobe Item is not named WI_<MainAssetName>;
 * - error when the resolved Wardrobe Item package fails to load.
 */
void VerifyWardrobeItemForMainAsset(
	TNotNull<const UObject*> MainAsset,
	TNotNull<UMetaHumanAssetReport*> Report,
	TFunctionRef<void(const UObject* WardrobeItem)> TypeVerifier);

/**
 * Verification for more complex types used by MetaHuman. This code is designed to avoid heavyweight plugin
 * dependencies in the MetaHumanSDK while allowing use of those types if required.
 */
struct FMetaHumanCharacterVerification
{
	// WardrobeItem verification
	void VerifyGroomWardrobeItem(TNotNull<const UObject*> Target, TNotNull<const UObject*> GroomBindingAsset, UMetaHumanAssetReport* Report) const;
	void VerifySkelMeshClothingWardrobeItem(TNotNull<const UObject*> Target, TNotNull<const UObject*> SkeletalMesh, UMetaHumanAssetReport* Report) const;
	void VerifyOutfitWardrobeItem(TNotNull<const UObject*> Target, TNotNull<const UObject*> OutfitAsset, UMetaHumanAssetReport* Report) const;

	// Custom verification for individual types
	void VerifyOutfitAsset(TNotNull<const UObject*> Target, UMetaHumanAssetReport* Report) const;
	void VerifyMetaHumanCharacterAsset(TNotNull<const UObject*> Target, UMetaHumanAssetReport* Report) const;

	// Technical details fro individual types
	FClothingAssetDetails GetDetailsForClothingAsset(TNotNull<const UObject*> Target) const;

	// Lightweight type checks
	bool IsWardrobeItem(TNotNull<const UObject*> Target);
	bool IsCharacterAsset(TNotNull<const UObject*> Target);
	bool IsOutfitAsset(TNotNull<const UObject*> Target);

	/**
	 * Resolve the Wardrobe Item asset in FolderPath whose PrincipalAsset references MainAssetPackage.
	 * Returns FName() when no Wardrobe Item could be resolved. Callers must check HasExtension()
	 * before interpreting the result, because the lookup is unavailable when the extension is not loaded.
	 */
	FName FindWardrobeItemForPrincipal(FName FolderPath, FName MainAssetPackage);

	/** True if a UMetaHumanCharacterTypesVerificationExtensionBase implementation is available. */
	bool HasExtension() const;

	static FMetaHumanCharacterVerification& Get();

private:
	bool ResolveExtension() const;

	mutable TStrongObjectPtr<UMetaHumanCharacterTypesVerificationExtensionBase> Extension;
};
} // namespace UE::MetaHuman

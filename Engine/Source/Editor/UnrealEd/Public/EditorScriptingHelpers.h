// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "CoreMinimal.h"

namespace EditorScriptingHelpers
{
	/*
	 * Check that we are on the game thread in the editor. Play mode is allowed.
	 */
	bool UNREALED_API CheckIfInEditor();

	/*
	 * Check if the editor is in a valid state to run a command: CheckIfInEditor, and not in play mode.
	 */
	bool UNREALED_API CheckIfInEditorAndPIE();

	/*
	* Check if the Path have a valid root
    */
	bool UNREALED_API HasValidRoot(const FString& ObjectPath);

	/*
	* Check if the Path is a valid ContentBrowser Path
	*/
	bool UNREALED_API IsAValidPath(const FString& Path, const TCHAR* InvalidChar, FString& OutFailureReason);

	/*
	 * Check if the AssetPath can be used to create a new asset
	 */
	bool UNREALED_API IsAValidPathForCreateNewAsset(const FString& ObjectPath, FString& OutFailureReason);

	/*
	 * Check that the asset name in ObjectPath, both its package and object names, passes the project's asset naming rules
	 * (IAssetTools::IsNameAllowed), as the Content Browser does when an asset is created or renamed. Only for names being
	 * chosen: existing assets that keep their name (e.g. when a folder is moved) are not checked, so content that predates
	 * a naming rule keeps working.
	 * @param CurrentAssetName	[optional] The asset's current name, when renaming or moving an existing asset. If the
	 *							name in ObjectPath is the same, it isn't a newly chosen name and passes. Not for copies,
	 *							which are new assets.
	 */
	bool UNREALED_API IsAllowedNewAssetName(const FString& ObjectPath, FString& OutFailureReason, FStringView CurrentAssetName = {});

	/*
	 * From "AssetClass'/Game/Folder/MyAsset.MyAsset', "AssetClass /Game/Folder/MyAsset.MyAsset, "/Game/Folder/MyAsset.MyAsset", "/Game/Folder/", "/Game/Folder" "/Game/Folder/MyAsset.MyAsset:InnerAsset.2ndInnerAsset"
	 * and convert to "/Game/Folder"
	 */
	FString UNREALED_API ConvertAnyPathToLongPackagePath(const FString& AnyPath, FString& OutFailureReason);

	/*
	 * From "AssetClass'/Game/Folder/Package.Asset'", "AssetClass /Game/Folder/Package.Asset", "/Game/Folder/Package.Asset", "/Game/Folder/MyAsset" "/Game/Folder/Package.Asset:InnerAsset.2ndInnerAsset"
	 * and convert to "/Game/Folder/Package.Asset"
	 * @note: Object name is inferred from package name when missing
	 */
	FString UNREALED_API ConvertAnyPathToObjectPath(const FString& AssetPath, FString& OutFailureReason);

	/*
	 * From "AssetClass'/Game/Folder/Package.Asset'", "AssetClass /Game/Folder/Package.Asset", "/Game/Folder/Package.Asset", "/Game/Folder/MyAsset" "/Game/Folder/Package.Asset:InnerAsset.2ndInnerAsset"
	 * and convert to "/Game/Folder/Package.Asset" or "/Game/Folder/Package.Asset:InnerAsset"
	 * @note: Object name is inferred from package name when missing
	 */
	FString UNREALED_API ConvertAnyPathToSubObjectPath(const FString& AssetPath, FString& OutFailureReason);
}
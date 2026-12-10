// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR

class UObject;
class UClass;
class UDataTable;
class UScriptStruct;
class UFactory;

// Editor-side asset-factory operations callable from the runtime Engine module:
// UCSVImportFactory (DataTable CSV/JSON import) and UBlueprintFactory (PackedLevelActor blueprint
// creation). The factory objects never cross the boundary; the impl returns Engine/Core types.
class IEditorAssetFactoryProvider
{
public:
	virtual ~IEditorAssetFactoryProvider() = default;

	/**
	 * UCSVImportFactory::FactoryCreateText for the given DataTable. bAsJson selects the "json"
	 * vs "csv" format. ImportRowStruct may be null. Returns the created/updated UObject* (or null).
	 */
	virtual UObject* ImportDataTableText(UDataTable* DataTable, const FString& InString, UScriptStruct* ImportRowStruct, bool bAsJson) = 0;

	/** UCSVImportFactory::ReimportCSV for the given DataTable. Returns true on success. */
	virtual bool ReimportDataTableCSV(UDataTable* DataTable, UScriptStruct* ImportRowStruct) = 0;

	/**
	 * Creates and configures a UBlueprintFactory (ParentClass = ParentClass, bSkipClassPicker),
	 * broadcasts UE::Editor::Assets::OnConfigureNewAsset, runs ConfigureProperties(), then
	 * creates the blueprint asset via IAssetTools::CreateAsset(AssetName, PackageDir, UBlueprint,
	 * factory, CallingContext). Returns the created UObject* (cast by the caller to UBlueprint*),
	 * or nullptr if the user cancelled or creation failed. The UFactory type never crosses the boundary.
	 */
	virtual UObject* CreateBlueprintAssetWithFactory(UClass* ParentClass, const FString& AssetName, const FString& PackageDir, FName CallingContext) = 0;
};

extern ENGINE_API IEditorAssetFactoryProvider* GEditorAssetFactoryProvider;

#endif // WITH_EDITOR

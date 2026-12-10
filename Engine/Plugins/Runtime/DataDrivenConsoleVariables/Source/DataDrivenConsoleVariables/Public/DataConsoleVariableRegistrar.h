// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class IConsoleObject;
class UDataConsoleVariableAsset;

// Maintains register of all console variables generated from data assets
// Game thread only.
class DATADRIVENCONSOLEVARIABLES_API FDataConsoleVariableRegistrar : FNoncopyable
{
public:
	FDataConsoleVariableRegistrar() = default;

	// Registers console variables defined by the provided asset.
	// Safe to call repeatedly.
	void SyncAsset(const UDataConsoleVariableAsset& Asset);

	// Unregisters console variables defined by the provided asset.
	void UnregisterAsset(const UDataConsoleVariableAsset& Asset);

	// Unregisters console variables defined by the asset at the provided path.
	void UnregisterAssetByPath(const FSoftObjectPath& AssetPath);

	// Unregisters all console variables created by the registrar.
	void UnregisterAll();

private:
	struct FOwnedVariable
	{
		FName Name;
		const IConsoleObject* Object = nullptr;
	};

	struct FOwnedVariables
	{
		TArray<FOwnedVariable> Variables;
	};

	void UnregisterEntry(FOwnedVariables& Entry);

	TMap<FSoftObjectPath, FOwnedVariables> OwnedByAsset;

	TSet<FName> OwnedNames;
};

// Game thread only.
extern DATADRIVENCONSOLEVARIABLES_API FDataConsoleVariableRegistrar GDataConsoleVariableRegistrar;

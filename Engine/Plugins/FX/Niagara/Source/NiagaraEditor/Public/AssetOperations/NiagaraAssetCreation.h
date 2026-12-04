// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"

class UNiagaraSystem;
class UNiagaraEmitter;

namespace UE::Niagara::AssetOperations
{
	/** Checks that a new asset can be created as PackagePath/AssetName: a valid, writable and unoccupied destination, by the same rules as the content browser. Returns false and an error otherwise. */
	NIAGARAEDITOR_API bool ValidateNewAssetDestination(const FString& AssetName, const FString& PackagePath, FText& OutError);

	/** Creates and registers an unsaved default system through AssetTools. Compilation may still be pending. Returns null and an error for invalid or occupied destinations. */
	UNiagaraSystem* CreateSystemAsset(const FString& AssetName, const FString& PackagePath, FText& OutError);

	/** Creates and registers an unsaved default emitter asset, without inserting it into a system. Returns null and an error for invalid or occupied destinations. */
	UNiagaraEmitter* CreateEmitterAsset(const FString& AssetName, const FString& PackagePath, FText& OutError);
}

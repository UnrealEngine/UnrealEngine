// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

class UClass;
class UNiagaraEmitter;
class UNiagaraScript;
class UNiagaraSystem;
class UObject;
struct FSoftObjectPath;

namespace UE::Niagara::Diff
{
	/** Loads an independent copy of a saved asset the same way a depot revision is loaded for diffing; null if it isn't an AssetClass. */
	UObject* LoadAssetCopy(const FSoftObjectPath& AssetPath, const UClass& AssetClass);

	/** Loads an asset from any .uasset file, inside or outside the project, into a temp package; null if it isn't an AssetClass. */
	UObject* LoadAssetFromFile(const FString& FilePath, const UClass& AssetClass);

	UNiagaraSystem* LoadSystemCopy(const FSoftObjectPath& SystemPath);
	UNiagaraSystem* LoadSystemFromFile(const FString& FilePath);
	UNiagaraScript* LoadScriptCopy(const FSoftObjectPath& ScriptPath);
	UNiagaraScript* LoadScriptFromFile(const FString& FilePath);
	UNiagaraEmitter* LoadEmitterCopy(const FSoftObjectPath& EmitterPath);
	UNiagaraEmitter* LoadEmitterFromFile(const FString& FilePath);
}

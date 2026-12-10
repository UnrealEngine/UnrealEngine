// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditApi/NiagaraEditApiAssets.h"

#include "AssetOperations/NiagaraAssetCreation.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEditApiAssets)

UNiagaraSystem* UNiagaraEditApiAssets::CreateSystem(const FString& AssetName, const FString& PackagePath, UNiagaraSystem* Template)
{
	FText Error;
	UNiagaraSystem* System = UE::Niagara::AssetOperations::CreateSystemAsset(AssetName, PackagePath, Template, Error);
	return System != nullptr ? System : UE::Niagara::EditApi::RaiseError<UNiagaraSystem*>(Error.ToString());
}

UNiagaraEmitter* UNiagaraEditApiAssets::CreateEmitter(const FString& AssetName, const FString& PackagePath, UNiagaraEmitter* Template)
{
	FText Error;
	UNiagaraEmitter* Emitter = UE::Niagara::AssetOperations::CreateEmitterAsset(AssetName, PackagePath, Template, Error);
	return Emitter != nullptr ? Emitter : UE::Niagara::EditApi::RaiseError<UNiagaraEmitter*>(Error.ToString());
}

UNiagaraScript* UNiagaraEditApiAssets::CreateScript(const FString& AssetName, const FString& PackagePath, ENiagaraEditApiScriptAssetKind Kind)
{
	const ENiagaraScriptUsage Usage = Kind == ENiagaraEditApiScriptAssetKind::DynamicInput ? ENiagaraScriptUsage::DynamicInput : Kind == ENiagaraEditApiScriptAssetKind::Function ? ENiagaraScriptUsage::Function : ENiagaraScriptUsage::Module;
	FText Error;
	UNiagaraScript* Script = UE::Niagara::AssetOperations::CreateScriptAsset(AssetName, PackagePath, Usage, Error);
	return Script != nullptr ? Script : UE::Niagara::EditApi::RaiseError<UNiagaraScript*>(Error.ToString());
}

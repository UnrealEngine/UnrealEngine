// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditApi/NiagaraEditApiAssets.h"

#include "AssetOperations/NiagaraAssetCreation.h"
#include "EditApi/NiagaraEditApiUtilities.h"
#include "NiagaraEmitter.h"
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

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CascadeConvOptions.h"
#include "NiagaraMessages.h"

class UNiagaraRendererProperties;

namespace CascadeConvMaterials
{
	struct FRendererInput
	{
		UNiagaraRendererProperties* Renderer = nullptr;
		/** Required diagnostic callback; callers bind it before passing the input to Resolve. */
		TFunction<void(const FString&, ENiagaraMessageSeverity)> Log;
	};

	struct FMaterialChange
	{
		FString MaterialPath;
		TArray<FString> AddedUsages;
		bool bCreated = false;
	};

	struct FResult
	{
		bool bSuccess = true;
		TArray<FString> ModifiedMaterialPackages;
		TArray<FMaterialChange> MaterialChanges;
	};

	/**
	 * Resolves materials before emitter finalization. Successful resolutions remain applied if another
	 * material fails, preserving inspectable partial output and its modified-package list for the caller.
	 */
	FResult Resolve(TConstArrayView<FRendererInput> Inputs, ECascadeConvMaterialUsagePolicy Policy, const FString& DestinationFolder);
}

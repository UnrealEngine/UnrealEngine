// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "NiagaraUnusedParameterCleanup.h"

class UNiagaraSystem;
struct FAssetData;

#if WITH_EDITORONLY_DATA

namespace NiagaraUnusedParameterCleanupAction
{
	void ExecuteForAssets(TConstArrayView<FAssetData> SelectedAssets);
	void ExecuteForSystem(UNiagaraSystem& System);
}

#endif // WITH_EDITORONLY_DATA

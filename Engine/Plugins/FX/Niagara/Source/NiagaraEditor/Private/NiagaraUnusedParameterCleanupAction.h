// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FNiagaraSystemViewModel;

/**
 * Creates standard or lightweight emitter copies, transferring supported module settings. Editor-only.
 */
class FNiagaraLightweightConverter
{
public:
	static void ConvertToLightweight(FNiagaraSystemViewModel& SystemViewModel, FGuid EmitterHandleId);
	static void ConvertToStandard(FNiagaraSystemViewModel& SystemViewModel, FGuid EmitterHandleId);
};

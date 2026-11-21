// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "NiagaraComponent.h"
#include "NiagaraComponentLifecycleTestTypes.generated.h"

class UNiagaraComponent;

/** Counts every completion broadcast, including repeats within one tick. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UNiagaraComponentLifecycleFinishProbe : public UObject
{
	GENERATED_BODY()

public:
	int32 FinishCount = 0;
	bool bFinishedBeforeDestroy = true;

	UFUNCTION()
	void OnSystemFinished(UNiagaraComponent* FinishedComponent)
	{
		++FinishCount;
		bFinishedBeforeDestroy &= !FinishedComponent->IsBeingDestroyed();
	}
};

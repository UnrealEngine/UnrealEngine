// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraDataInterfaceCurve.h"
#include "UObject/Object.h"
#include "NiagaraDataInterfaceCurveTestTypes.generated.h"

/** Owns a curve as a default subobject, so an instance's curve has the class default's curve as its archetype, as a Blueprint component's curve does. */
UCLASS(Transient, HideDropdown, NotBlueprintable)
class UNiagaraDataInterfaceCurveTestOwner : public UObject
{
	GENERATED_BODY()

public:
	UNiagaraDataInterfaceCurveTestOwner(const FObjectInitializer& ObjectInitializer)
		: Super(ObjectInitializer)
	{
		Curve = CreateDefaultSubobject<UNiagaraDataInterfaceCurve>(TEXT("Curve"));
	}

	UPROPERTY(Instanced)
	TObjectPtr<UNiagaraDataInterfaceCurve> Curve;
};

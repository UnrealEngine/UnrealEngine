// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "NiagaraGaussianSplatActor.generated.h"

#define UE_API NIAGARAGAUSSIANSPLAT_API

class UNiagaraComponent;
class UGaussianSplatComponent;

//UE_API
UCLASS()
class ANiagaraGaussianSplatActor : public AActor
{
	GENERATED_BODY()

public:
	ANiagaraGaussianSplatActor();
	~ANiagaraGaussianSplatActor();

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UNiagaraComponent> NiagaraComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Components")
	TObjectPtr<UGaussianSplatComponent> NiagaraGaussianSplatComponent;

#if WITH_EDITOR
	// BEGIN: AActor interface
	UE_API virtual bool GetReferencedContentObjects(TArray<UObject*>& Objects) const override;
	// END: AActor interface
#endif

private:
	void UpdateComponentVisibility();
	FConsoleVariableSinkHandle UpdateComponentVisibilitySinkHandle;
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/Volume.h"

#include "PCGVolume.generated.h"

#define UE_API PCG_API

class UPCGComponentBase;
class UPCGComponent;

UCLASS(MinimalAPI, BlueprintType, DisplayName = "PCG Volume")
class APCGVolume : public AVolume
{
	GENERATED_BODY()

public:
	UE_API APCGVolume(const FObjectInitializer& ObjectInitializer);

	//~ Begin AActor Interface
#if WITH_EDITOR
	UE_API virtual bool GetReferencedContentObjects(TArray<UObject*>& Objects) const override;
	virtual FName GetCustomIconName() const override { return NAME_None; }
#endif // WITH_EDITOR
	//~ End AActor Interface
	
	/** Returns the PCG component, including the Lite component on derived volumes. */
	UFUNCTION(BlueprintPure, Category = "PCG")
	UE_API UPCGComponentBase* GetPCGComponentBase() const;

	/** Legacy PCG component. Null on volumes using a different component class. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = PCG)
	TObjectPtr<UPCGComponent> PCGComponent;

private:
	UPROPERTY(VisibleAnywhere, Instanced, Category = "PCG")
	TObjectPtr<UPCGComponentBase> PCGComponentBase;
};

#undef UE_API

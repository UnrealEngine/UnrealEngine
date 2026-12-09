// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Volume.h"

#include "PCGVolume.generated.h"

class UPCGComponentBase;
class UPCGComponent;

UCLASS(MinimalAPI, BlueprintType, DisplayName = "PCG Volume")
class APCGVolume : public AVolume
{
	GENERATED_BODY()

public:
	PCG_API APCGVolume(const FObjectInitializer& ObjectInitializer);

	//~ Begin AActor Interface
#if WITH_EDITOR
	PCG_API virtual bool GetReferencedContentObjects(TArray<UObject*>& Objects) const override;
	virtual FName GetCustomIconName() const override { return NAME_None; }
#endif // WITH_EDITOR
	//~ End AActor Interface
	
	/** Returns the PCG component, including the Lite component on derived volumes. */
	UFUNCTION(BlueprintPure, Category = "PCG")
	PCG_API UPCGComponentBase* GetPCGComponentBase() const;

	/** Legacy PCG component. Null on volumes using a different component class. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = PCG)
	TObjectPtr<UPCGComponent> PCGComponent;

private:
	UPROPERTY(VisibleAnywhere, Instanced, Category = "PCG")
	TObjectPtr<UPCGComponentBase> PCGComponentBase;
};

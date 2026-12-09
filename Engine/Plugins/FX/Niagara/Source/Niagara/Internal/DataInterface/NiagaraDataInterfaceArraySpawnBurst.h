// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraDataInterfaceArray.h"
#include "NiagaraDataInterfaceArrayImpl.h"
#include "NiagaraDataInterfaceArraySpawnBurst.generated.h"

USTRUCT(BlueprintType)
struct FNiagaraArraySpawnBurstEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn", meta = (ClampMin = "1"))
	int32 SpawnCount = 1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn", meta = (ClampMin = "1", EditCondition="bSpawnCountMaxEnabled"))
	int32 SpawnCountMax = 1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn")
	float SpawnTime = 0.0f;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn", meta = (EditCondition = "bSpawnProbabilityEnabled", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float SpawnProbability = 1.0f;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn")
	int32 SpawnGroup = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn", meta = (InlineEditConditionToggle))
	uint8 bSpawnProbabilityEnabled : 1 = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Spawn", meta = (InlineEditConditionToggle))
	uint8 bSpawnCountMaxEnabled : 1 = false;

	bool operator==(const FNiagaraArraySpawnBurstEntry& Other) const
	{
		return
			SpawnCount == Other.SpawnCount &&
			SpawnCountMax == Other.SpawnCountMax &&
			FMath::IsNearlyEqual(SpawnTime, Other.SpawnTime) &&
			FMath::IsNearlyEqual(SpawnProbability, Other.SpawnProbability) &&
			SpawnGroup == Other.SpawnGroup &&
			bSpawnProbabilityEnabled == Other.bSpawnProbabilityEnabled &&
			bSpawnCountMaxEnabled == Other.bSpawnCountMaxEnabled;
	}
};

UCLASS(EditInlineNew, Category = "Array", meta = (DisplayName = "Spawn Burst Array", Experimental), Blueprintable, BlueprintType, MinimalAPI)
class UNiagaraDataInterfaceArraySpawnBurst : public UNiagaraDataInterfaceArray
{
public:
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Array")
	TArray<FNiagaraArraySpawnBurstEntry> SpawnData;

	NDIARRAY_GENERATE_BODY(UNiagaraDataInterfaceArraySpawnBurst, FNiagaraArraySpawnBurstEntry, SpawnData)

	UFUNCTION(BlueprintCallable, Category = Niagara, meta = (DisplayName = "Niagara Set Spawn Burst Array", UnsafeDuringActorConstruction = "true"))
	static void SetNiagaraArraySpawnBurst(UNiagaraComponent* NiagaraComponent, UPARAM(DisplayName = "Parameter Name") FName OverrideName, const TArray<FNiagaraArraySpawnBurstEntry>& ArrayData);

private:
	virtual void GetVMExternalFunction(const FVMExternalFunctionBindingInfo& BindingInfo, void* InstanceData, FVMExternalFunction& OutFunc) override;
#if WITH_EDITORONLY_DATA
	virtual void GetFunctionsInternal(TArray<FNiagaraFunctionSignature>& OutFunctions) const override;
#endif
	void VMProcessSpawnsInfos(FVectorVMExternalFunctionContext& Context);
};

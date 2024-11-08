// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"
#include "MeshSelectors/PCGAnimBankMeshDescriptor.h"

#include "PCGAnimBankMeshSelectorByAttribute.generated.h"

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGAnimBankMeshSelectorByAttribute : public UPCGAnimBankMeshSelectorBase 
{
	GENERATED_BODY()

public:
	// ~Begin UObject interface
	virtual void PostLoad() override;
	// ~End UObject interface

	virtual bool SelectInstances(
		FPCGAnimBankMeshSpawnerContext& Context,
		const UPCGAnimBankMeshSpawnerSettings* Settings,
		const UPCGPointData* InPointData,
		TArray<FPCGAnimBankMeshInstanceList>& OutMeshInstances,
		UPCGPointData* OutPointData) const override;

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector)
	FName AttributeName;

	UPROPERTY(EditAnywhere, Category = MeshSelector)
	FPCGSoftAnimBankMeshComponentDescriptor TemplateDescriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;
};

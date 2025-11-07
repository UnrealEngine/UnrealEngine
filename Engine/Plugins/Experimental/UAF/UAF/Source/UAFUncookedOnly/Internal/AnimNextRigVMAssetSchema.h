// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextEdGraphSchema.h"
#include "RigVMModel/RigVMSchema.h"
#include "AnimNextRigVMAssetSchema.generated.h"

#define UE_API UAFUNCOOKEDONLY_API

UCLASS(MinimalAPI)
class UAnimNextRigVMAssetSchema : public URigVMSchema
{
	GENERATED_BODY()

	virtual UClass* GetEdGraphSchemaClass() const override
	{
		return UAnimNextEdGraphSchema::StaticClass();
	}

	virtual bool SupportsNodeLayouts(const URigVMGraph* InGraph) const override
	{
		return true;
	}

protected:
	UE_API UAnimNextRigVMAssetSchema();
};

#undef UE_API

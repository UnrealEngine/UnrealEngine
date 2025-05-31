// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigVMBlueprint.h"
#include "BlueprintNodeSpawner.h"
#include "BlueprintNodeSignature.h"
#include "BlueprintActionFilter.h"
#include "RigVMEdGraphNodeSpawner.generated.h"

#define UE_API RIGVMEDITOR_API

class URigVMEdGraphNode;

UCLASS(MinimalAPI, Transient)
class URigVMEdGraphNodeSpawner : public UBlueprintNodeSpawner
{
	GENERATED_BODY()

public:

	UE_API virtual bool IsTemplateNodeFilteredOut(FBlueprintActionFilter const& Filter) const override;

	UE_API void SetRelatedBlueprintClass(TSubclassOf<URigVMBlueprint> InClass);

	struct FPinInfo
	{
		FName Name;
		ERigVMPinDirection Direction;
		FName CPPType;
		UObject* CPPTypeObject;

		FPinInfo()
			: Name(NAME_None)
			, Direction(ERigVMPinDirection::Invalid)
			, CPPType(NAME_None)
			, CPPTypeObject(nullptr)
		{}

		FPinInfo(const FName& InName, ERigVMPinDirection InDirection, const FName& InCPPType, UObject* InCPPTypeObject)
		: Name(InName)
		, Direction(InDirection)
		, CPPType(InCPPType)
		, CPPTypeObject(InCPPTypeObject)
		{}
	};
	
	static UE_API URigVMEdGraphNode* SpawnTemplateNode(UEdGraph* InParentGraph, const TArray<FPinInfo>& InPins, const FName& InNodeName = NAME_None);
	
private:

	TSubclassOf<URigVMBlueprint> RelatedBlueprintClass;
};

#undef UE_API

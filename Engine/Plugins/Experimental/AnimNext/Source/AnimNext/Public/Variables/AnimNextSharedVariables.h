// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AnimNextRigVMAsset.h"
#include "AnimNextSharedVariables.generated.h"

class UAnimNextSharedVariablesFactory;
class UAnimNextSharedVariables;

namespace UE::AnimNext
{
struct FInjectionInfo;
}

namespace UE::AnimNext::Tests
{
class FDataInterfaceCompile;
}

namespace UE::AnimNext::UncookedOnly
{
struct FUtils;
}

// Shared variables are just bundles of variables and their default values
UCLASS(BlueprintType)
class ANIMNEXT_API UAnimNextSharedVariables : public UAnimNextRigVMAsset
{
	GENERATED_BODY()

public:
	UAnimNextSharedVariables(const FObjectInitializer& ObjectInitializer);

private:
	friend class UAnimNextSharedVariablesFactory;
	friend class UE::AnimNext::Tests::FDataInterfaceCompile;
	friend struct UE::AnimNext::UncookedOnly::FUtils;
	friend UE::AnimNext::FInjectionInfo;
};

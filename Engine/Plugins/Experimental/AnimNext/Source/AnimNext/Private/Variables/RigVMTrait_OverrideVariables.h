// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RigVMCore/RigVMTrait.h"
#include "Param/ParamType.h"
#include "RigVMTrait_OverrideVariables.generated.h"

class UAnimNextRigVMAsset;

namespace UE::AnimNext
{
	struct FVariableOverrides;
}

// Override info for a single variable
USTRUCT(BlueprintInternalUseOnly)
struct FAnimNextVariableOverrideInfo
{
	GENERATED_BODY()

	FAnimNextVariableOverrideInfo() = default;

	FAnimNextVariableOverrideInfo(FName InName, const FAnimNextParamType& InType, const FString& InDefaultValue)
		: Name(InName)
		, Type(InType)
		, DefaultValue(InDefaultValue)
	{}

	UPROPERTY(EditAnywhere, Category = "Variables")
	FName Name = "Variable";

	UPROPERTY(EditAnywhere, Category = "Variables")
	FAnimNextParamType Type = FAnimNextParamType(FAnimNextParamType::EValueType::Bool);

	UPROPERTY()
	FString DefaultValue;
};

// A trait that allows insertion of specific asset/struct variable overrides onto an override variables node
USTRUCT(meta=(Hidden))
struct ANIMNEXT_API FRigVMTrait_OverrideVariables : public FRigVMTrait
{
	GENERATED_BODY()

	// FRigVMTrait interface
#if WITH_EDITOR
	virtual void GetProgrammaticPins(URigVMController* InController, int32 InParentPinIndex, const URigVMPin* InTraitPin, const FString& InDefaultValue, FRigVMPinInfoArray& OutPinArray) const override;
	virtual bool ShouldCreatePinForProperty(const FProperty* InProperty) const override;
#endif

	// Override point for derived types to generate overrides
	virtual void GenerateOverrides(const FRigVMTraitScope& InTraitScope, TArray<UE::AnimNext::FVariableOverrides>& OutOverrides) const {}

	// Cached override data
	UPROPERTY(EditAnywhere, Category = "Variables", meta=(Input, DetailsOnly, TitleProperty = "Name"))
	TArray<FAnimNextVariableOverrideInfo> Overrides;
};

USTRUCT()
struct ANIMNEXT_API FRigVMTrait_OverrideVariablesForAsset : public FRigVMTrait_OverrideVariables
{
	GENERATED_BODY()

#if WITH_EDITOR
	virtual FString GetDisplayName() const override;
#endif
	virtual void GenerateOverrides(const FRigVMTraitScope& InTraitScope, TArray<UE::AnimNext::FVariableOverrides>& OutOverrides) const override;

	// The asset to use to generate overrides
	UPROPERTY(EditAnywhere, Category = "Variables", meta=(Input, Constant, DetailsOnly))
	TObjectPtr<const UAnimNextRigVMAsset> Asset;
};

USTRUCT()
struct ANIMNEXT_API FRigVMTrait_OverrideVariablesForStruct : public FRigVMTrait_OverrideVariables
{
	GENERATED_BODY()

#if WITH_EDITOR
	virtual FString GetDisplayName() const override;
#endif
	virtual void GenerateOverrides(const FRigVMTraitScope& InTraitScope, TArray<UE::AnimNext::FVariableOverrides>& OutOverrides) const override;

	// The asset to use to generate overrides
	UPROPERTY(EditAnywhere, Category = "Variables", meta=(Input, Constant, DetailsOnly))
	TObjectPtr<const UScriptStruct> Struct;
};

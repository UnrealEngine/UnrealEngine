// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Animation/NamedValueArray.h"

class UControlRig;
class USkeletalMeshComponent;
class FProperty;
class URigHierarchy;
struct FBlendedCurve;
struct FCompactPose;
struct FBoneContainer;
struct FRigVMExternalVariable;
struct FRigControlElement;

struct FControlRigVariableMappings
{
	struct FControlRigCurveMapping
	{
		FControlRigCurveMapping() = default;

		FControlRigCurveMapping(FName InSourceName, FName InTargetName)
			: Name(InTargetName)
			, SourceName(InSourceName)
		{}

		FName Name = NAME_None;
		FName SourceName = NAME_None;
	};

	using FCurveMappings = UE::Anim::TNamedValueArray<FDefaultAllocator, FControlRigCurveMapping>;

	void InitializeProperties(const UClass* InSourceClass
		, UObject* TargetInstance
		, UClass* InTargetClass
		, const TArray<FName>& SourcePropertyNames
		, TArray<FName>& DestPropertyNames);

	void PropagateInputProperties(const UObject* InSourceInstance, UControlRig* InTargetInstance, TArray<FName>& InDestPropertyNames);

	void UpdateCurveInputs(UControlRig* InControlRig, const TMap<FName, FName>& InputMapping, const FBlendedCurve& CurveData);

	void UpdateCurveOutputs(UControlRig* InControlRig, const TMap<FName, FName>& OutputMapping, FBlendedCurve& InCurveData);

	void ResetCurvesInputToControlCache()
	{
		CurveInputToControlIndex.Reset();
	}

	void CacheCurveMappings(const TMap<FName, FName>& InInputMappings, const TMap<FName, FName>& InOutputMappings, URigHierarchy* InHierarchy);

	const FCurveMappings& GetInputCurveMappings()
	{
		return InputCurveMappings;
	}

	const FCurveMappings& GetOutputCurveMappings()
	{
		return OutputCurveMappings;
	}

private:
	using PropertyUpdateFunction = TFunction<void(const UObject*)>;

	/*
	 * Cached functions used to copy property values to avoid looking for them for every PropagateInputProperties calls.
	 * They are stored in InitializeProperties and basically represent 'set value' functions on controls and variables.
	 */
	void AddControlFunction(FRigControlElement* InControlElement, FProperty* InSourceProperty, URigHierarchy* InTargetHierarchy);
	void AddUpdateFunction(PropertyUpdateFunction&& InFunction);
	void AddVariableFunction(const FRigVMExternalVariable& InVariable, FProperty* InSourceProperty);
	
	/* This function is used to copy the property values going thru the hierarchy without any caching mechanism. */
	void PropagateInputPropertiesNoCache(const UObject* InSourceInstance, const UControlRig* InTargetControlRig, URigHierarchy* InTargetHierarchy, TArray<FName>& InDestPropertyNames);

	void CacheCurveMappings(const TMap<FName, FName>& InMapping, FControlRigVariableMappings::FCurveMappings& InCurveMappings, URigHierarchy* InHierarchy);

	TArray<FProperty*> SourceProperties;
	TArray<FProperty*> DestProperties;

	TArray<PropertyUpdateFunction> UpdateFunctions;
	TArray<FRigVMExternalVariable> Variables;

	// Bulk curves for I/O
	FCurveMappings InputCurveMappings;
	FCurveMappings OutputCurveMappings;

	TMap<FName, int32> CurveInputToControlIndex;
};

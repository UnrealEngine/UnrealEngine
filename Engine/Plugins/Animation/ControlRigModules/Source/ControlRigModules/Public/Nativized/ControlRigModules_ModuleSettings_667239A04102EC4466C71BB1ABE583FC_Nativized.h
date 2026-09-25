// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.

#pragma once

#include "CoreMinimal.h"
#include "RigVMCore/RigVMNativized.h"
#include <RigVMCore/RigVMCore.h>
#include <RigVMModule.h>
#include <RigVMFunctions/Execution/RigVMFunction_Sequence.h>
#include <RigVMFunctions/RigVMFunction_ControlFlow.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathBool.h>
#include <RigVMFunctions/Math/RigVMFunction_MathVector.h>
#include <RigVMFunctions/Math/RigVMFunction_MathDouble.h>
#include <Units/Hierarchy/RigUnit_SetControlVisibility.h>
#include <RigVMFunctions/Math/RigVMFunction_MathQuaternion.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <Units/Hierarchy/RigUnit_SetTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathFloat.h>
#include <Units/Execution/RigUnit_Hierarchy.h>
#include <Units/Hierarchy/RigUnit_ProjectTransformToNewParent.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <Units/Execution/RigUnit_Item.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <Units/Hierarchy/RigUnit_OffsetTransform.h>
#include <Units/Hierarchy/RigUnit_SendEvent.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Hierarchy/RigUnit_BoneName.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TransformConstraint.h>

#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.generated.h"

// Layout compatible nativized struct standing in for the user defined struct '/ControlRigModules/Modules/ModuleSettings.ModuleSettings'.
// Nativized code cannot reference a struct asset's type, so it declares this one and reinterprets
// the asset's memory through it. Field names are the asset's own mangled property names, which
// keeps it reflection compatible with the asset - the authored name is in the trailing comment.
// ValidateLayout below re-checks the asset at load; a mismatch drops the whole VM back to bytecode.
// BlueprintInternalUseOnly, not plain USTRUCT: a rig unit's meta=(Input) pin is promoted to
// BlueprintVisible by UHT, which then demands the pin's struct be a BlueprintType - and the asset
// this stands in for always is one. The specifier also sets BlueprintType, while keeping the
// mangled name out of Blueprint's struct pickers.
USTRUCT(BlueprintInternalUseOnly)
struct FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized
{
	GENERATED_BODY()

	FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized() = default;

	UPROPERTY()
	bool OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD = true; // Override Color
	UPROPERTY()
	FLinearColor LeftColor_3_60E0FC7C4964D6B4715715982DE2A283 = FLinearColor(ForceInitToZero); // Left Color
	UPROPERTY()
	FLinearColor RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7 = FLinearColor(ForceInitToZero); // Right Color
	UPROPERTY()
	FLinearColor CenterColor_9_451815E74D067531F58F1481A1F1093A = FLinearColor(ForceInitToZero); // Center Color
	UPROPERTY()
	double ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA = 0.0; // Control Size
	UPROPERTY()
	FName Prefix_20_9FB234E04294BF8728C826BB7A5A144F = NAME_None; // Prefix
	UPROPERTY()
	FName ControlSuffix_38_22656303422ECA15BCBD2B9A8541606C = NAME_None; // Control Suffix
	UPROPERTY()
	FName LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4 = NAME_None; // Left Side Suffix
	UPROPERTY()
	FName RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175 = NAME_None; // Right Side Suffix
	UPROPERTY()
	FVector CharacterFacingDownAxis_27_BF33E8B6479558C5C061D1B8F7EE63F5 = FVector::ZeroVector; // Character Facing Down Axis
	UPROPERTY()
	FVector MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4 = FVector::ZeroVector; // Mirror Axis
	UPROPERTY()
	FVector PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4 = FVector::ZeroVector; // Primary Bone Axis
	UPROPERTY()
	FVector SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D = FVector::ZeroVector; // Secondary Axis
};

namespace ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized
{
	// Sizes and offsets are taken from the nativized struct itself so that they are evaluated in the
	// configuration being compiled - FName and pointer sizes differ between editor and target
	// builds, so values captured during generation would reject a perfectly good one. Field types
	// have to be captured instead, being the one thing sizes and offsets cannot see change.
	inline bool ValidateLayout()
	{
		static const FRigVMNativizedStructField Fields[] =
		{
			{ TEXT("OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD), TEXT("bool") },
			{ TEXT("LeftColor_3_60E0FC7C4964D6B4715715982DE2A283"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, LeftColor_3_60E0FC7C4964D6B4715715982DE2A283), TEXT("FLinearColor") },
			{ TEXT("RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7), TEXT("FLinearColor") },
			{ TEXT("CenterColor_9_451815E74D067531F58F1481A1F1093A"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, CenterColor_9_451815E74D067531F58F1481A1F1093A), TEXT("FLinearColor") },
			{ TEXT("ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA), TEXT("double") },
			{ TEXT("Prefix_20_9FB234E04294BF8728C826BB7A5A144F"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, Prefix_20_9FB234E04294BF8728C826BB7A5A144F), TEXT("FName") },
			{ TEXT("ControlSuffix_38_22656303422ECA15BCBD2B9A8541606C"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, ControlSuffix_38_22656303422ECA15BCBD2B9A8541606C), TEXT("FName") },
			{ TEXT("LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4), TEXT("FName") },
			{ TEXT("RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175), TEXT("FName") },
			{ TEXT("CharacterFacingDownAxis_27_BF33E8B6479558C5C061D1B8F7EE63F5"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, CharacterFacingDownAxis_27_BF33E8B6479558C5C061D1B8F7EE63F5), TEXT("FVector") },
			{ TEXT("MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4), TEXT("FVector") },
			{ TEXT("PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4), TEXT("FVector") },
			{ TEXT("SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D"), STRUCT_OFFSET(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized, SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D), TEXT("FVector") },
		};

		return URigVMNativized::ValidateUserDefinedStructLayout(
			TEXT("/ControlRigModules/Modules/ModuleSettings.ModuleSettings"),
			TEXT("FUserDefinedStruct_667239A04102EC4466C71BB1ABE583FC"),
			sizeof(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized),
			alignof(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized),
			Fields);
	}
}

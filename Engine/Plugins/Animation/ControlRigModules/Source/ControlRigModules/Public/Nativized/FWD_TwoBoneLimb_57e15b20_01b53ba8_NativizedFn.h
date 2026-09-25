// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#pragma once

#include <RigVMCore/RigVMCore.h>
#include <RigVMModule.h>
#include <Units/Hierarchy/RigUnit_ProjectTransformToNewParent.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TwoBoneIKSimple.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugLine.h>
#include <RigVMFunctions/Execution/RigVMFunction_Sequence.h>
#include <RigVMFunctions/RigVMFunction_ControlFlow.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathVector.h>
#include <RigVMFunctions/Math/RigVMFunction_MathFloat.h>
#include <RigVMFunctions/Math/RigVMFunction_MathMatrix.h>
#include <RigVMFunctions/Math/RigVMFunction_MathQuaternion.h>
#include <Units/Hierarchy/RigUnit_SetTransform.h>
#include <Units/Hierarchy/RigUnit_BoneName.h>
#include <RigVMFunctions/Math/RigVMFunction_MathDouble.h>
#include <RigVMFunctions/Math/RigVMFunction_MathBool.h>
#include <Units/Hierarchy/RigUnit_SetControlVisibility.h>
#include <Units/Execution/RigUnit_Hierarchy.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TransformConstraint.h>
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <Units/Hierarchy/RigUnit_ControlChannel.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <RigVMFunctions/RigVMFunction_String.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include <RigVMFunctions/Execution/RigVMFunction_UserDefinedEvent.h>
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"
#include "Get_Side_Metadata_9c46a1d5_1d1c929f_NativizedFn.h"
#include "IKTwoBone_d0b1c39d_3fbea959_NativizedFn.h"
#include "Project_to_New_Parents_bc5c9122_0f5bffa2_NativizedFn.h"
#include "Match_2_Bones_IK_onto_FK_a36e141c_754eca20_NativizedFn.h"
#include "FindClosestBone_b2163490_86dab4e6_NativizedFn.h"
#include "Nativized/Parent_ab59ad2c_487d523a_NativizedFn.h"

#include "FWD_TwoBoneLimb_57e15b20_01b53ba8_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for FWD_TwoBoneLimb_57e15b20_01b53ba8. Initialized lazily on first execute.
namespace FWD_TwoBoneLimb_57e15b20_01b53ba8_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings;
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings;
	static FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr;
	static FRigUnit_AimConstraint_AdvancedSettings FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings;
	static FRigUnit_TwoBoneIKSimple_DebugSettings IKTwoBone_TwoBoneIKSimplePerItem_DebugSettings;
	static FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	static FTransform IKTwoBone_DebugLineItemSpace_WorldOffset = FTransform::Identity;
	static FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	static FVector RigVMModel_Deprecated___CONSTR_TwoBoneLimb_Secondary_Axis = FVector::ZeroVector;
	static FVector FWD_TwoBoneLimb_PV_Follow_Up_Axis = FVector::ZeroVector;
	static FVector CONSTR_TwoBoneLimb_If_True = FVector::ZeroVector;
	static FVector Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector::ZeroVector;
	static FVector CONSTR_TwoBoneLimb_If_False = FVector::ZeroVector;
	static FVector Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale = FVector::ZeroVector;
	static FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_1_Connector;
	static FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_2_Connector;
	static FRigElementKey CONNECT_Arm_ResolveConnector_Connector;
	static FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_2_1_Connector;
	static TArray<FConstraintParent> FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_Parents;
	static FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_Connector;
	static TArray<FTransform> CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms;
	static FRigElementKey FWD_Basic_Twist_Rig_ResolveArrayConnector_Connector;
	static FRigElementKey LocalVariableDefault__FindClosestBone_closestBone;
	static FRigElementKey FWD_TwoBoneLimb_End_Ctrl;
	static FRigElementKey LocalVariableDefault__CONSTR_TwoBoneLimb_Aligned_Ctrl;
	static FRigElementKey LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori;
	static FLinearColor IKTwoBone_DebugLineItemSpace_Color = FLinearColor(ForceInitToZero);
	static TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	static FLinearColor ComputePoleVector_DebugTransformMutableItemSpace_Color = FLinearColor(ForceInitToZero);
	static TArray<FRigElementKey> LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones;
	static TArray<FRigElementKey> ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Spaces;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static FString FWD_TwoBoneLimb_SetControlVisibility_2_Pattern;
	static FRigElementKey INV_TwoBoneLimb_ResolveConnector_1_Connector;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_2_Parents;
	static FRigElementKey IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorSpace;
	static FRigElementKey INV_TwoBoneLimb_ResolveConnector_2_Connector;
	static FRigElementKey INV_TwoBoneLimb_ResolveConnector_Connector;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Name = NAME_None;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name = NAME_None;
	static FName Get_Side_Metadata_Get_Module_Metadata_4_Name = NAME_None;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Name = NAME_None;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Name = NAME_None;
	static FName FWD_TwoBoneLimb_Get_Module_Metadata_5_Name = NAME_None;
	static FName FWD_TwoBoneLimb_Get_Module_Metadata_3_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Name = NAME_None;
	static FName FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag = NAME_None;
	static FName CONSTR_TwoBoneLimb_Format_Name_2_suffix = NAME_None;
	static FName ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Basename = NAME_None;
	static FName CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix = NAME_None;
	static FName INV_TwoBoneLimb_Get_Module_Metadata_Name = NAME_None;
	static FName INV_TwoBoneLimb_SetAnimationChannel_Channel = NAME_None;
	static FName INV_TwoBoneLimb_FindItemsWithMetadataTag_Tag = NAME_None;
	static FName INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag = NAME_None;
	static FName INV_TwoBoneLimb_Get_Metadata_Name = NAME_None;
	static FName INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Tag = NAME_None;
	static FName RigVMModel_Deprecated___RigVMFunction_UserDefinedEvent_EventName = NAME_None;
	static FName ConstructionGraph___Create_Sockets_SetMetadataTag_4_1_Tag = NAME_None;
	static FName ConstructionGraph___Create_Sockets_Concat_1_1_B = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName CONSTR_TwoBoneLimb_SetMetadataTag_Tag = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Name = NAME_None;
	static FName ConstructionGraph___Create_Sockets_Get_Module_Metadata_3_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Name = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	static FName ConstructionGraph___Get_Axis_Get_Module_Metadata_2_1_Name = NAME_None;
	static FName ConstructionGraph___CONSTR_TwoBoneLimb_Basename = NAME_None;
	static FName CONSTR_TwoBoneLimb_Add_Null_Below_1_New_Suffix = NAME_None;
	static FName CONNECT_Arm_If_1_True = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix = NAME_None;
	static FName CONNECT_Arm_If_True = NAME_None;
	static FName ConstructionGraph___Get_Module_Metadata_4_1_Name = NAME_None;
	static FName CONNECT_Arm_If_1_False = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_3_Name = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_2_Name = NAME_None;
	static FName CONNECT_Arm_Connect_to_Module_Metadata_Module_Metadata_Name = NAME_None;
	static FName CONNECT_Arm_Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_1_Name = NAME_None;
	static FName CONNECT_Arm_If_False = NAME_None;
	static FName CONNECT_Arm_If_2_False = NAME_None;
	static FName ConstructionGraph___Get_Module_Metadata_3_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Optional_Suffix = NAME_None;
	static FName Get_Module_Metadata_3_1_Name = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Add_Null_Below_New_Suffix = NAME_None;
	static FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	static FName CONSTR_TwoBoneLimb_Format_Name_1_1_suffix = NAME_None;
	static FName ConstructionGraph___Get_Module_Metadata_1_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Format_Name_suffix = NAME_None;
	static FName ConstructionGraph___Get_Module_Metadata_Name = NAME_None;
	static FName Get_Module_Metadata_1_Name = NAME_None;
	static FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	static FName LocalVariable__FunctionLibrary___CONSTR_TwoBoneLimb_VariableNode_34_Value = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Name = NAME_None;
	static FName CONNECT_Arm_If_2_True = NAME_None;
	static FName RigVMModel_Deprecated___RigVMFunction_UserDefinedEvent_1_EventName = NAME_None;
	static FName CONSTR_TwoBoneLimb_Concat_3_Concat_3_B = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Set_Module_Metadata_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FTransformFilter FWD_TwoBoneLimb_ParentConstraint_2_Filter;
	static double Get_Side_Metadata_Greater_4_B = 0.0;
	static double ConstructionGraph___CollapseNode_Divide_B = 0.0;
	static double FWD_TwoBoneLimb_Mirror_Threshold = 0.0;
	static FRigVMDebugDrawSettings IKTwoBone_DebugLineItemSpace_DebugDrawSettings;
	static float FWD_TwoBoneLimb_If_True = 0.f;
	static float LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 0.f;
	static float LocalVariableDefault__FindClosestBone_closestDistanceSoFar = 0.f;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static float Match_2_Bones_IK_onto_FK_ComputePoleVector_OffsetFactor = 0.f;
	static int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index = 0;
	static int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index = 0;
	static float FWD_TwoBoneLimb_Softness_MathFloatMul_5_B = 0.f;
	static int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index = 0;
	static float Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 0.f;
	static float FWD_TwoBoneLimb_IKTwoBone_Line_Thickness = 0.f;
	static float ComputePoleVector_MathVectorScale_3_Factor = 0.f;
	static float ComputePoleVector_DebugTransformMutableItemSpace_Scale = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 0;
	static float Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 0.f;
	static float FWD_TwoBoneLimb_If_1_False = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = 0;
	static float FWD_TwoBoneLimb_Softness_MathFloatGreater_B = 0.f;
	static float ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Default = 0.f;
	static float IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight = 0.f;
	static FFilterOptionPerAxis FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter;
	static FFilterOptionPerAxis FWD_TwoBoneLimb_PV_Follow_Twist_Lock;
	static FRigUnit_RotationConstraint_AdvancedSettings FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings;
	static FRigUnit_ParentConstraint_AdvancedSettings FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings;
	static FRigUnit_HierarchyAddAnimationChannelSingleLimitSettings CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_LimitsEnabled;
	static FRigUnit_RotationConstraint_AdvancedSettings FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_AdvancedSettings;
	static ERigUnitDebugTransformMode ComputePoleVector_DebugTransformMutableItemSpace_Mode = (ERigUnitDebugTransformMode)0;
	static EEulerRotationOrder ComputePoleVector_MathQuaternionToEuler_RotationOrder = (EEulerRotationOrder)0;
	static ERigControlLayeredCombineMode CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode = (ERigControlLayeredCombineMode)0;
	static FRigUnit_HierarchyAddAnimationChannelEmptyLimitSettings CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled;
	static ERigElementType Has_Socket_CollectionChildrenArray_TypeToSearch = (ERigElementType)0;
	static EControlRigVectorKind IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind = (EControlRigVectorKind)0;
	static ERigMetaDataNameSpace Get_Side_Metadata_Get_Module_Metadata_4_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigMetaDataNameSpace ConstructionGraph___Get_Module_Metadata_1_NameSpace = (ERigMetaDataNameSpace)0;
	static bool IKTwoBone_ProjectTransformToNewParent_bChildInitial = true;
	static ERigMetaDataNameSpace FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigVMTransformSpace ConstructionGraph___If_False = (ERigVMTransformSpace)0;
	static bool FWD_TwoBoneLimb_GetTransform_1_1_bInitial = true;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigElementType ConstructionGraph___Create_Sockets_CollectionChildrenArray_2_1_TypeToSearch = (ERigElementType)0;
	static bool Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform = true;
	static ERigVMTransformSpace IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space = (ERigVMTransformSpace)0;
	static bool Parent_Set_Transform_bInitial = true;
	static bool IKTwoBone_ProjectTransformToNewParent_bNewParentInitial = true;
	static ERigVMTransformSpace FWD_TwoBoneLimb_GetTransform_1_1_Space = (ERigVMTransformSpace)0;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace FWD_TwoBoneLimb_57e15b20_01b53ba8_Literals

// Work memory for FWD_TwoBoneLimb_57e15b20_01b53ba8.
USTRUCT()
struct FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work() = default;

	// Inner callable work memory for Get_Side_Metadata_9c46a1d5_1d1c929f (callsite at instruction 144).
	FRigUnit_Get_Side_Metadata_9c46a1d5_1d1c929f_Work Get_Side_Metadata_9c46a1d5_1d1c929f_Work_144;
	// Inner callable work memory for IKTwoBone_d0b1c39d_3fbea959 (callsite at instruction 172).
	FRigUnit_IKTwoBone_d0b1c39d_3fbea959_Work IKTwoBone_d0b1c39d_3fbea959_Work_172;
	// Inner callable work memory for Project_to_New_Parents_bc5c9122_0f5bffa2 (callsite at instruction 173).
	FRigUnit_Project_to_New_Parents_bc5c9122_0f5bffa2_Work Project_to_New_Parents_bc5c9122_0f5bffa2_Work_173;
	// Inner callable work memory for Match_2_Bones_IK_onto_FK_a36e141c_754eca20 (callsite at instruction 227).
	FRigUnit_Match_2_Bones_IK_onto_FK_a36e141c_754eca20_Work Match_2_Bones_IK_onto_FK_a36e141c_754eca20_Work_227;
	// Inner callable work memory for FindClosestBone_b2163490_86dab4e6 (callsite at instruction 246).
	FRigUnit_FindClosestBone_b2163490_86dab4e6_Work FindClosestBone_b2163490_86dab4e6_Work_246;
	// Inner callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 287).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_287;

	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_ProjectTransformToNewParent_1_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_GetTransform_3_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_GetTransform_1_1_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_ProjectTransformToNewParent_Transform = FTransform::Identity;
	FRigUnit_AimConstraint_WorldUp FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO;
	FQuat FWD_TwoBoneLimb_Set_Transform_1_Value = FQuat::Identity;
	FVector FWD_TwoBoneLimb_Softness_MathVectorDistance_B = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Subtract_2_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Subtract_2_B = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Subtract_2_A = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_1_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Softness_MathVectorDistance_A = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_2_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_IKTwoBone_Secondary_Axis__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_1_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Get_Module_Metadata_4_Value = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_IKTwoBone_Primary_Axis__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Unit_1_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_2_Result = FVector::ZeroVector;
	FVector LocalVariable__FWD_TwoBoneLimb_Mirror_Axis = FVector::ZeroVector;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedParent;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element;
	TArray<FRigElementKey> FWD_TwoBoneLimb_Get_Module_Metadata_5_Value;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element;
	FRigElementKey LocalVariable__FWD_TwoBoneLimb_Effector_Null;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element;
	TArray<FRigElementKey> FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Value;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element;
	FRigElementKey LocalVariable__FWD_TwoBoneLimb_Effector_Ori;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_ParentConstraint_1_ParentCaches;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedChild;
	TArray<bool> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_bIsInitialized;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO;
	FRigElementKey FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ParentConstraint_2_ChildCache;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_ParentConstraint_2_ParentCaches;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_Parents__IO;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_ParentConstraint_ParentCaches;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedChild;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_GetTransform_1_1_CachedIndex;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element;
	TArray<FRigElementKey> LocalVariable__FWD_TwoBoneLimb_Aim_Follow_Bones;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_SetControlVisibility_CachedControlIndices;
	FRigElementKey FWD_TwoBoneLimb_FindClosestBone_0_Value;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_SetControlVisibility_2_CachedControlIndices;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedChild;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Set_Transform_CachedIndex;
	TArray<FConstraintParent> FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ChildCache;
	TArray<FRigElementKey> LocalVariable__FWD_TwoBoneLimb_Rig_Bones;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ParentCaches;
	TArray<FConstraintParent> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ChildCache;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ParentCaches;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_SetControlVisibility_2_1_CachedControlIndices;
	FRigElementKey FWD_TwoBoneLimb_At_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element;
	FRigElementKey FWD_TwoBoneLimb_Get_Module_Metadata_3_Value;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Cache;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUpSpaceCache;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ChildCache;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ParentCaches;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_1_Element;
	FRigElementKey FWD_TwoBoneLimb_HierarchyGetParent_Parent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_CachedChild;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_CachedParent;
	TArray<FConstraintParent> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_Parents__IO;
	FRigElementKey FWD_TwoBoneLimb_HierarchyGetParent_1_Parent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_1_CachedChild;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_1_CachedParent;
	FRigElementKey FWD_TwoBoneLimb_At_2_Element;
	FRigElementKey FWD_TwoBoneLimb_HierarchyGetParent_2_1_Parent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ParentConstraint_ChildCache;
	TArray<FRigElementKey> FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Items;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element;
	TArray<FConstraintParent> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ChildCache;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ParentCaches;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_SetControlVisibility_3_CachedControlIndices;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_SetControlVisibility_3_1_CachedControlIndices;
	FRigElementKey LocalVariable__FWD_TwoBoneLimb_Aligned_Null;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_GetTransform_3_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedNewParent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Set_Transform_1_CachedIndex;
	FRigElementKey FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedOldParent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ParentConstraint_1_ChildCache;
	FRigElementKey FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedChild;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedParent;
	FRigElementKey FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_CachedIndex;
	TArray<TArray<FCachedRigElement>> FWD_TwoBoneLimb_SetControlVisibility_1_CachedControlIndices;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_CachedIndex;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun = NAME_None;
	double FWD_TwoBoneLimb_Multiply_2_Result = 0.0;
	double FWD_TwoBoneLimb_Multiply_2_A = 0.0;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_If_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_Result = 0.f;
	float FWD_TwoBoneLimb_If_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_4_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatAdd_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_1_Result = 0.f;
	float FWD_TwoBoneLimb_If_1_1_Result = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	float FWD_TwoBoneLimb_If_False = 0.f;
	float FWD_TwoBoneLimb_If_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_Value = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatGreater_A = 0.f;
	float FWD_TwoBoneLimb_Softness_MathVectorDistance_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatSub_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatNegate_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatExponential_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_2_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMax_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Value = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_4_B = 0.f;
	bool FWD_TwoBoneLimb_Get_Module_Metadata_4_Found = true;
	bool FWD_TwoBoneLimb_Get_Module_Metadata_5_Found = true;
	bool FWD_TwoBoneLimb_If_1_Condition = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Found = true;
	bool FWD_TwoBoneLimb_Get_Module_Metadata_3_Found = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Found = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Found = true;
	bool FWD_TwoBoneLimb_Get_Side_Metadata_Result = true;
	bool FWD_TwoBoneLimb_If_1_1_Condition = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Found = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found = true;
	bool LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side = true;
	bool FWD_TwoBoneLimb_If_Condition = true;
	bool FWD_TwoBoneLimb_Softness_MathFloatGreater_Result = true;
	bool FWD_TwoBoneLimb_Softness_MathFloatGreater_1_Result = true;
	bool FWD_TwoBoneLimb_Softness_MathBoolAnd_Result = true;
	bool FWD_TwoBoneLimb_Softness_If_Condition = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for FWD_TwoBoneLimb_57e15b20_01b53ba8.
USTRUCT()
struct FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties() = default;

	UPROPERTY()
	FVector True_150_1 = FVector::ZeroVector;
	UPROPERTY()
	FVector False_150_2 = FVector::ZeroVector;
	UPROPERTY()
	float True_165_1 = 0.f;
	UPROPERTY()
	float True_171_1 = 0.f;
	UPROPERTY()
	float False_267_2 = 0.f;
	UPROPERTY()
	FRigElementKey True_502_1;
	UPROPERTY()
	FRigElementKey False_502_2;
	UPROPERTY()
	FName True_621_1 = NAME_None;
	UPROPERTY()
	FName False_621_2 = NAME_None;
	UPROPERTY()
	FRigElementKey True_635_1;
	UPROPERTY()
	FRigElementKey False_635_2;
	UPROPERTY()
	FRigElementKey True_1133_1;
	UPROPERTY()
	FRigElementKey False_1133_2;
	UPROPERTY()
	float True_345_1 = 0.f;
	UPROPERTY()
	FName True_523_1 = NAME_None;
	UPROPERTY()
	FName False_523_2 = NAME_None;
	UPROPERTY()
	FVector True_555_1 = FVector::ZeroVector;
	UPROPERTY()
	FTransform True_660_1 = FTransform::Identity;
	UPROPERTY()
	FTransform False_660_2 = FTransform::Identity;
	UPROPERTY()
	FLinearColor True_945_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_945_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_950_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_950_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_955_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_955_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName True_1020_1 = NAME_None;
	UPROPERTY()
	FName False_1020_2 = NAME_None;
	UPROPERTY()
	bool False_1496_2 = true;
	UPROPERTY()
	bool True_1504_1 = true;
	UPROPERTY()
	FVector True_1517_1 = FVector::ZeroVector;
	UPROPERTY()
	FVector False_1517_2 = FVector::ZeroVector;
	UPROPERTY()
	FVector True_1526_1 = FVector::ZeroVector;
	UPROPERTY()
	FVector False_1526_2 = FVector::ZeroVector;
	UPROPERTY()
	float True_1543_1 = 0.f;
	UPROPERTY()
	float False_1543_2 = 0.f;
	UPROPERTY()
	float True_1653_1 = 0.f;
	UPROPERTY()
	float False_1653_2 = 0.f;
	UPROPERTY()
	bool False_1779_2 = true;
	UPROPERTY()
	bool True_1787_1 = true;
};

// Dispatch properties for FWD_TwoBoneLimb_57e15b20_01b53ba8.
USTRUCT()
struct FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties() = default;

	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayIterator_001_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayIterator_001_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_001_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_001_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_001_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_003_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_003_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_003_Default = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_003_Value = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_003_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_004_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_004_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_004_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_004_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_004_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_005_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_005_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_005_Default;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_005_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_005_Found = true;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_010_Array;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_010_Clone;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_012_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_012_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_012_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_012_Result = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_013_Condition = true;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_013_True = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_013_False = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_013_Result = 0.f;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_020_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_020_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_020_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_020_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_020_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_020_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_020_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_022_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_022_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_022_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_022_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_022_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_022_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_014_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_014_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_014_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_014_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_024_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_024_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_024_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_015_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_015_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_015_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_015_Result = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_025_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_025_Num = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_026_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_026_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_026_Result = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReset_029_Array;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayIterator_002_Array;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_ArrayIterator_002_Element = FTransform::Identity;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_002_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_002_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_002_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_002_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayAdd_030_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayAdd_030_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayAdd_030_Index = 0;
	UPROPERTY()
	FString Invoke_RigDispatch_FromString_031_String;
	UPROPERTY()
	FName Invoke_RigDispatch_FromString_031_Result = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_016_Condition = true;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_016_True = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_016_False = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_016_Result = FTransform::Identity;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_032_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_032_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_032_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_027_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_027_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_027_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_017_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_017_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_017_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_017_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_006_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_006_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_006_Default = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_006_Value = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_006_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_018_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_018_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_018_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_018_Result = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_033_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_033_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_033_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_033_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_034_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_034_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_034_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_034_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_035_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_035_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_035_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_035_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_036_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_036_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_SetModuleMetadata_036_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_036_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_007_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_007_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_007_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_007_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_007_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_028_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_028_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_028_Result = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_021_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_021_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_021_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_021_Cache;
	UPROPERTY()
	float Invoke_RigDispatch_GetMetadata_021_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetMetadata_021_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_021_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_011_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_011_Clone;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayFind_037_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayFind_037_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayFind_037_Index = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_ArrayFind_037_Success = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayRemove_038_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayRemove_038_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_023_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_023_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_023_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_023_Cache;
	UPROPERTY()
	float Invoke_RigDispatch_SetMetadata_023_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_023_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_008_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_008_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_008_Default = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_008_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_008_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_009_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_009_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_009_Default = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_009_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_009_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_019_Condition = true;
	UPROPERTY()
	ERigVMTransformSpace Invoke_RigVMDispatch_If_019_True = (ERigVMTransformSpace)0;
	UPROPERTY()
	ERigVMTransformSpace Invoke_RigVMDispatch_If_019_False = (ERigVMTransformSpace)0;
	UPROPERTY()
	ERigVMTransformSpace Invoke_RigVMDispatch_If_019_Result = (ERigVMTransformSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_4590_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_4590_Clone;
};

// Nativized callable: /ControlRigModules/Modules58/Arm.Arm_C:FWD TwoBoneLimb
USTRUCT(meta=(NativizedCallableHash="1411063451", DisplayName="FWD_TwoBoneLimb (Nativized)"))
struct FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8 : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	UPROPERTY(meta=(Input))
	bool FK_or_IK = true;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> Bones;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> Driven_Bones;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> FK_Controls;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> IK_Controls;
	UPROPERTY(meta=(Input))
	FRigElementKey End_Ctrl;
	UPROPERTY(meta=(Input))
	bool local = true;
	UPROPERTY(meta=(Input))
	double Softness = 0.0;
	UPROPERTY(meta=(Input))
	bool Enable_Stretch = true;
	UPROPERTY(meta=(Input))
	bool Enable_Softness = true;
	UPROPERTY(meta=(Input))
	bool Keep_Aligned = true;
	UPROPERTY(meta=(Input))
	bool Auto_Determine_Axis = true;
	UPROPERTY(meta=(Input))
	FVector Primary_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	FVector Secondary_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	double Mirror_Threshold = 0.0;
	UPROPERTY(meta=(Input))
	FRigElementKey FK_Arm_Rotation_Space;
	UPROPERTY(meta=(Input))
	bool Enable_PV_Follow = true;
	UPROPERTY(meta=(Input))
	FFilterOptionPerAxis PV_Follow_Twist_Lock;
	UPROPERTY(meta=(Input))
	FVector PV_Follow_Aim_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	FVector PV_Follow_Up_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	FVector PV_Follow_Aim_Direction = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	bool Debug = true;
	UPROPERTY(meta=(Input))
	bool Attach_Skeleton = true;
	UPROPERTY(meta=(Input))
	bool FK_Space = true;

	UPROPERTY(meta=(Hidden))
	FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work Work;

	UE_API static const FVector& Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_X(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_X(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Y(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Y(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Z(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Z(FVector& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(const FRigUnit_AimConstraint_WorldUp& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(FRigUnit_AimConstraint_WorldUp& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(const FRigUnit_AimConstraint_WorldUp& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(FRigUnit_AimConstraint_WorldUp& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0);
	UE_API static const EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0);
	UE_API static EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FName& Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FName& Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FName& Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FTransform& Resolve_PropertyPath_TArray_FTransform__0(const TArray<FTransform>& Value_0);
	UE_API static FTransform& Resolve_PropertyPath_TArray_FTransform__0(TArray<FTransform>& Value_0);
	UE_API static const double& Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static double& Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const bool& Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static bool& Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(const TArray<FConstraintParent>& Value_0);
	UE_API static float& Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(TArray<FConstraintParent>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const float& Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(const TArray<FConstraintParent>& Value_0);
	UE_API static float& Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(TArray<FConstraintParent>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 28654504u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

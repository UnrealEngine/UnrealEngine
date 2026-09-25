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
#include "IKTwoBone_d0b1c39d_3fbea959_NativizedFn.h"
#include "Nativized/ComputePoleVector_49e17481_9c615a06_NativizedFn.h"
#include "Match_2_Bones_IK_onto_FK_a36e141c_754eca20_NativizedFn.h"
#include "Project_to_New_Parents_bc5c9122_0f5bffa2_NativizedFn.h"
#include "FindClosestBone_b2163490_86dab4e6_NativizedFn.h"
#include "Nativized/Parent_ab59ad2c_487d523a_NativizedFn.h"
#include "Get_Side_Metadata_9c46a1d5_1d1c929f_NativizedFn.h"
#include "FWD_TwoBoneLimb_57e15b20_01b53ba8_NativizedFn.h"
#include "INV_TwoBoneLimb_615bd560_3daed3dd_NativizedFn.h"
#include "Nativized/Add_Null_Above_04af4da2_bbcd5bb5_NativizedFn.h"
#include "Nativized/Control_Stack_at_Position_c073e5b5_d7bcefe2_NativizedFn.h"
#include "Nativized/Control_Stack_at_Item_9ba18fc2_dee584a8_NativizedFn.h"
#include "Format_Name_5ad5388a_eb64c81f_NativizedFn.h"
#include "Offset_Initial_Transform_cb526a58_6df20973_NativizedFn.h"
#include "Nativized/Orient_Bones_38a0dbcb_d70e04fd_NativizedFn.h"
#include "Nativized/Create_Bone_Chain_f5195166_52799948_NativizedFn.h"
#include "Nativized/Add_Null_Below_e1ea8967_1ad505cf_NativizedFn.h"
#include "Is_Right_Side_v2_0e9c63e3_ce5c9b65_NativizedFn.h"
#include "Nativized/Scale_Module_Controls_08834c22_8d4cb142_NativizedFn.h"
#include "Nativized/ColorizeControls_72aa1e0e_9479917d_NativizedFn.h"
#include "Nativized/Axis_to_Bool_8e74e3c4_dc51d1aa_NativizedFn.h"
#include "Nativized/Color_Module_Controls_d3c16e96_6ff05409_NativizedFn.h"
#include "Set_Closest_Bone_60f35dc5_b3fa8be8_NativizedFn.h"
#include "CONSTR_TwoBoneLimb_4184e0d0_bcd20022_NativizedFn.h"
#include "Nativized/Connect_to_Module_Metadata_a86fa811_7638493a_NativizedFn.h"
#include "CONNECT_Arm_de053be8_923e81ce_NativizedFn.h"
#include "Nativized/Debug_Item_9b237be2_8b4c28f1_NativizedFn.h"
#include "FWD_Basic_Twist_Rig_2456f8d3_6a031c88_NativizedFn.h"
#include "CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976_NativizedFn.h"
#include "Has_Socket_75b7137b_0d5902ab_NativizedFn.h"

#include "ArmVM.generated.h"
 
#define UE_API CONTROLRIGMODULES_API

USTRUCT()
struct FArm_FCachedRigElement_Array
{
	GENERATED_BODY()
	RIGVMNATIVIZED_ARRAYTYPE_BODY(FCachedRigElement)

	UPROPERTY()
	TArray<FCachedRigElement> Array;
};

USTRUCT()
struct FArmVM_LiteralMemory : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FArmVM_LiteralMemory() = default;

	FRigUnit_HierarchyAddControlTransform_Settings ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings;
	FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr;
	FRigUnit_AimConstraint_AdvancedSettings FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings;
	FRigUnit_TwoBoneIKSimple_DebugSettings IKTwoBone_TwoBoneIKSimplePerItem_DebugSettings;
	FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	FTransform IKTwoBone_DebugLineItemSpace_WorldOffset = FTransform::Identity;
	FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	FVector RigVMModel_Deprecated___CONSTR_TwoBoneLimb_Secondary_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_PV_Follow_Up_Axis = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_If_True = FVector::ZeroVector;
	FVector Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_If_False = FVector::ZeroVector;
	FVector Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale = FVector::ZeroVector;
	FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_1_Connector;
	FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_2_Connector;
	FRigElementKey CONNECT_Arm_ResolveConnector_Connector;
	FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_2_1_Connector;
	TArray<FConstraintParent> FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_Parents;
	FRigElementKey CONNECT_Arm_Connect_to_Module_Metadata_Connector;
	TArray<FTransform> CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms;
	FRigElementKey FWD_Basic_Twist_Rig_ResolveArrayConnector_Connector;
	FRigElementKey LocalVariableDefault__FindClosestBone_closestBone;
	FRigElementKey FWD_TwoBoneLimb_End_Ctrl;
	FRigElementKey LocalVariableDefault__CONSTR_TwoBoneLimb_Aligned_Ctrl;
	FRigElementKey LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori;
	FLinearColor IKTwoBone_DebugLineItemSpace_Color = FLinearColor(ForceInitToZero);
	TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	FLinearColor ComputePoleVector_DebugTransformMutableItemSpace_Color = FLinearColor(ForceInitToZero);
	TArray<FRigElementKey> LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones;
	TArray<FRigElementKey> ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Spaces;
	FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	FString FWD_TwoBoneLimb_SetControlVisibility_2_Pattern;
	FRigElementKey INV_TwoBoneLimb_ResolveConnector_1_Connector;
	FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_2_Parents;
	FRigElementKey IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorSpace;
	FRigElementKey INV_TwoBoneLimb_ResolveConnector_2_Connector;
	FRigElementKey INV_TwoBoneLimb_ResolveConnector_Connector;
	FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Name = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name = NAME_None;
	FName Get_Side_Metadata_Get_Module_Metadata_4_Name = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Name = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Name = NAME_None;
	FName FWD_TwoBoneLimb_Get_Module_Metadata_5_Name = NAME_None;
	FName FWD_TwoBoneLimb_Get_Module_Metadata_3_Name = NAME_None;
	FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Name = NAME_None;
	FName FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_2_suffix = NAME_None;
	FName ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Basename = NAME_None;
	FName CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix = NAME_None;
	FName INV_TwoBoneLimb_Get_Module_Metadata_Name = NAME_None;
	FName INV_TwoBoneLimb_SetAnimationChannel_Channel = NAME_None;
	FName INV_TwoBoneLimb_FindItemsWithMetadataTag_Tag = NAME_None;
	FName INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag = NAME_None;
	FName INV_TwoBoneLimb_Get_Metadata_Name = NAME_None;
	FName INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Tag = NAME_None;
	FName RigVMModel_Deprecated___RigVMFunction_UserDefinedEvent_EventName = NAME_None;
	FName ConstructionGraph___Create_Sockets_SetMetadataTag_4_1_Tag = NAME_None;
	FName ConstructionGraph___Create_Sockets_Concat_1_1_B = NAME_None;
	FName Add_Null_Above_Replace_New = NAME_None;
	FName CONSTR_TwoBoneLimb_SetMetadataTag_Tag = NAME_None;
	FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	FName ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Name = NAME_None;
	FName ConstructionGraph___Create_Sockets_Get_Module_Metadata_3_1_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Name = NAME_None;
	FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	FName ConstructionGraph___Get_Axis_Get_Module_Metadata_2_1_Name = NAME_None;
	FName ConstructionGraph___CONSTR_TwoBoneLimb_Basename = NAME_None;
	FName CONSTR_TwoBoneLimb_Add_Null_Below_1_New_Suffix = NAME_None;
	FName CONNECT_Arm_If_1_True = NAME_None;
	FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix = NAME_None;
	FName CONNECT_Arm_If_True = NAME_None;
	FName ConstructionGraph___Get_Module_Metadata_4_1_Name = NAME_None;
	FName CONNECT_Arm_If_1_False = NAME_None;
	FName FWD_Basic_Twist_Rig_Get_Metadata_3_Name = NAME_None;
	FName FWD_Basic_Twist_Rig_Get_Metadata_2_Name = NAME_None;
	FName CONNECT_Arm_Connect_to_Module_Metadata_Module_Metadata_Name = NAME_None;
	FName CONNECT_Arm_Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	FName FWD_Basic_Twist_Rig_Get_Metadata_1_Name = NAME_None;
	FName CONNECT_Arm_If_False = NAME_None;
	FName CONNECT_Arm_If_2_False = NAME_None;
	FName ConstructionGraph___Get_Module_Metadata_3_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Optional_Suffix = NAME_None;
	FName Get_Module_Metadata_3_1_Name = NAME_None;
	FName FWD_Basic_Twist_Rig_Get_Metadata_Name = NAME_None;
	FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_Add_Null_Below_New_Suffix = NAME_None;
	FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_1_1_suffix = NAME_None;
	FName ConstructionGraph___Get_Module_Metadata_1_1_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_suffix = NAME_None;
	FName ConstructionGraph___Get_Module_Metadata_Name = NAME_None;
	FName Get_Module_Metadata_1_Name = NAME_None;
	FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	FName LocalVariable__FunctionLibrary___CONSTR_TwoBoneLimb_VariableNode_34_Value = NAME_None;
	FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Name = NAME_None;
	FName CONNECT_Arm_If_2_True = NAME_None;
	FName RigVMModel_Deprecated___RigVMFunction_UserDefinedEvent_1_EventName = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_3_Concat_3_B = NAME_None;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_Set_Module_Metadata_Name = NAME_None;
	FName CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	FTransformFilter FWD_TwoBoneLimb_ParentConstraint_2_Filter;
	double Get_Side_Metadata_Greater_4_B = 0.0;
	double ConstructionGraph___CollapseNode_Divide_B = 0.0;
	double FWD_TwoBoneLimb_Mirror_Threshold = 0.0;
	FRigVMDebugDrawSettings IKTwoBone_DebugLineItemSpace_DebugDrawSettings;
	float FWD_TwoBoneLimb_If_True = 0.f;
	float LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 0.f;
	float LocalVariableDefault__FindClosestBone_closestDistanceSoFar = 0.f;
	float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	float Match_2_Bones_IK_onto_FK_ComputePoleVector_OffsetFactor = 0.f;
	int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index = 0;
	int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index = 0;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_5_B = 0.f;
	int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index = 0;
	float Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 0.f;
	float FWD_TwoBoneLimb_IKTwoBone_Line_Thickness = 0.f;
	float ComputePoleVector_MathVectorScale_3_Factor = 0.f;
	float ComputePoleVector_DebugTransformMutableItemSpace_Scale = 0.f;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 0;
	float Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 0.f;
	float FWD_TwoBoneLimb_If_1_False = 0.f;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = 0;
	float FWD_TwoBoneLimb_Softness_MathFloatGreater_B = 0.f;
	float ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Default = 0.f;
	float IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight = 0.f;
	FFilterOptionPerAxis FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter;
	FFilterOptionPerAxis FWD_TwoBoneLimb_PV_Follow_Twist_Lock;
	FRigUnit_RotationConstraint_AdvancedSettings FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings;
	FRigUnit_ParentConstraint_AdvancedSettings FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings;
	FRigUnit_HierarchyAddAnimationChannelSingleLimitSettings CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_LimitsEnabled;
	FRigUnit_RotationConstraint_AdvancedSettings FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_AdvancedSettings;
	ERigUnitDebugTransformMode ComputePoleVector_DebugTransformMutableItemSpace_Mode = (ERigUnitDebugTransformMode)0;
	EEulerRotationOrder ComputePoleVector_MathQuaternionToEuler_RotationOrder = (EEulerRotationOrder)0;
	ERigControlLayeredCombineMode CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode = (ERigControlLayeredCombineMode)0;
	FRigUnit_HierarchyAddAnimationChannelEmptyLimitSettings CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled;
	ERigElementType Has_Socket_CollectionChildrenArray_TypeToSearch = (ERigElementType)0;
	EControlRigVectorKind IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind = (EControlRigVectorKind)0;
	ERigMetaDataNameSpace Get_Side_Metadata_Get_Module_Metadata_4_NameSpace = (ERigMetaDataNameSpace)0;
	ERigMetaDataNameSpace ConstructionGraph___Get_Module_Metadata_1_NameSpace = (ERigMetaDataNameSpace)0;
	bool IKTwoBone_ProjectTransformToNewParent_bChildInitial = true;
	ERigMetaDataNameSpace FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace = (ERigMetaDataNameSpace)0;
	ERigVMTransformSpace ConstructionGraph___If_False = (ERigVMTransformSpace)0;
	bool FWD_TwoBoneLimb_GetTransform_1_1_bInitial = true;
	ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	ERigElementType ConstructionGraph___Create_Sockets_CollectionChildrenArray_2_1_TypeToSearch = (ERigElementType)0;
	bool Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform = true;
	ERigVMTransformSpace IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space = (ERigVMTransformSpace)0;
	bool Parent_Set_Transform_bInitial = true;
	bool IKTwoBone_ProjectTransformToNewParent_bNewParentInitial = true;
	ERigVMTransformSpace FWD_TwoBoneLimb_GetTransform_1_1_Space = (ERigVMTransformSpace)0;

	virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

USTRUCT()
struct FArmVM_WorkMemory : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FArmVM_WorkMemory() = default;

	FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Entry_PV_Control_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings Control_Stack_at_Position_Entry_Secondary_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Entry_FK_Control_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Entry_Wrist_Control_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings Control_Stack_at_Item_Entry_Secondary_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings Control_Stack_at_Item_Entry_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Entry_IK_Control_Settings;
	FRigUnit_HierarchyAddControlTransform_Settings Control_Stack_at_Position_Entry_Settings;
	FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr;
	FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized CONSTR_TwoBoneLimb_Entry_Module_Settings;
	FMatrix ComputePoleVector_MathMatrixFromVectors_Result = FMatrix::Identity;
	FTransform RigVMModel_Deprecated___CollapseNode_GetTransform_1_Transform = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_ComputePoleVector_1_Transform = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_GetTransform_3_Transform = FTransform::Identity;
	FTransform RigVMModel_Deprecated___CollapseNode_GetTransform_Transform = FTransform::Identity;
	FTransform Add_Null_Above_GetTransform_1_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Position_Entry_Global_Position = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_Entry_Offset_IK_Ctrl_Transform = FTransform::Identity;
	FTransform IKTwoBone_RigUnit_GetTransform_14_1_1_1_Transform = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_Entry_Offset_PV_Control = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_Transform = FTransform::Identity;
	FTransform IKTwoBone_ProjectTransformToNewParent_Transform = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_GetTransform_1_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_Transform = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_GetTransform_5_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Position_Set_Transform_1_1_Value__IO = FTransform::Identity;
	FTransform IKTwoBone_RigUnit_GetTransform_14_1_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Position_GetTransform_Transform = FTransform::Identity;
	FTransform Debug_Item_GetTransform_Transform = FTransform::Identity;
	FTransform IKTwoBone_GetTransform_4_Transform = FTransform::Identity;
	FTransform INV_TwoBoneLimb_GetTransform_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Position_GetTransform_1_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Item_GetTransform_1_Transform = FTransform::Identity;
	FTransform Offset_Initial_Transform_Entry_Transform = FTransform::Identity;
	FTransform Get_Side_Metadata_GetTransform_1_Transform = FTransform::Identity;
	FTransform CONSTR_Basic_Twist_Rig_GetTransform_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Position_GetTransform_2_Transform = FTransform::Identity;
	FTransform INV_TwoBoneLimb_ProjectTransformToNewParent_Transform = FTransform::Identity;
	FTransform CONSTR_TwoBoneLimb_GetTransform_Transform = FTransform::Identity;
	FTransform ConstructionGraph___CollapseNode_GetTransform_1_Transform = FTransform::Identity;
	FTransform Control_Stack_at_Position_Make_Relative_Local = FTransform::Identity;
	FTransform ComputePoleVector_DebugTransformMutableItemSpace_Transform__IO = FTransform::Identity;
	FTransform ComputePoleVector_Return_Transform = FTransform::Identity;
	FTransform ComputePoleVector_GetTransform_1_Transform = FTransform::Identity;
	FTransform Offset_Initial_Transform_GetTransform_1_1_Transform = FTransform::Identity;
	FTransform ColorizeControls_GetTransform_2_1_1_Transform = FTransform::Identity;
	FTransform Add_Null_Below_Entry_Transform = FTransform::Identity;
	FTransform Offset_Initial_Transform_Multiply_Result = FTransform::Identity;
	FTransform ColorizeControls_GetTransform_2_1_Transform = FTransform::Identity;
	FTransform Parent_ProjectTransformToNewParent_Transform = FTransform::Identity;
	FTransform ComputePoleVector_GetTransform_1_1_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_Transform = FTransform::Identity;
	FTransform ColorizeControls_GetTransform_2_Transform = FTransform::Identity;
	FTransform Scale_Module_Controls_SetShapeTransform_Transform__IO = FTransform::Identity;
	FTransform Scale_Module_Controls_GetShapeTransform_Transform = FTransform::Identity;
	FTransform FindClosestBone_GetTransform_1_Transform = FTransform::Identity;
	FTransform ConstructionGraph___CollapseNode_GetTransform_Transform = FTransform::Identity;
	FTransform Is_Right_Side_v2_GetTransform_2_1_1_1_1_Transform = FTransform::Identity;
	FTransform FindClosestBone_GetTransform_Transform = FTransform::Identity;
	FTransform CONSTR_Basic_Twist_Rig_GetTransform_1_Transform = FTransform::Identity;
	FTransform CONSTR_Basic_Twist_Rig_GetTransform_4_Transform = FTransform::Identity;
	FTransform CONSTR_Basic_Twist_Rig_GetTransform_5_Transform = FTransform::Identity;
	FTransform Is_Right_Side_v2_GetTransform_2_1_2_1_Transform = FTransform::Identity;
	FTransform CONSTR_Basic_Twist_Rig_GetTransform_2_Transform = FTransform::Identity;
	FTransform Is_Right_Side_v2_GetTransform_1_1_Transform = FTransform::Identity;
	FTransform Is_Right_Side_v2_GetTransform_2_1_1_1_Transform = FTransform::Identity;
	FTransform Is_Right_Side_v2_GetTransform_2_1_2_Transform = FTransform::Identity;
	FTransform Is_Right_Side_v2_GetTransform_1_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_ProjectTransformToNewParent_1_Transform = FTransform::Identity;
	FTransform Add_Null_Below_DISPATCH_RigVMDispatch_If_Result = FTransform::Identity;
	FTransform Project_to_New_Parents_ProjectTransformToNewParent_12_1_Transform = FTransform::Identity;
	FTransform Add_Null_Below_GetTransform_1_Transform = FTransform::Identity;
	FTransform ComputePoleVector_GetTransform_Transform = FTransform::Identity;
	FTransform ComputePoleVector_MathMatrixToTransform_Result = FTransform::Identity;
	FTransform Orient_Bones_GetTransform_4_1_1_Transform = FTransform::Identity;
	FTransform CONSTR_Basic_Twist_Rig_GetTransform_3_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_GetTransform_3_Transform = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_GetTransform_1_1_Transform = FTransform::Identity;
	FTransform Match_2_Bones_IK_onto_FK_ProjectTransformToNewParent_13_1_Transform = FTransform::Identity;
	FTransform Orient_Bones_Interpolate_Result = FTransform::Identity;
	FTransform Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Transform__IO = FTransform::Identity;
	FTransform FWD_TwoBoneLimb_ProjectTransformToNewParent_Transform = FTransform::Identity;
	FTransform Match_2_Bones_IK_onto_FK_ComputePoleVector_Transform = FTransform::Identity;
	FTransform Orient_Bones_AimBoneMath_Result = FTransform::Identity;
	FTransform Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Element = FTransform::Identity;
	FTransform Orient_Bones_GetTransform_4_1_1_1_Transform = FTransform::Identity;
	FTransform Orient_Bones_GetTransform_1_Transform = FTransform::Identity;
	FTransform Orient_Bones_GetTransform_Transform = FTransform::Identity;
	FRigUnit_AimItem_Target Orient_Bones_AimBoneMath_Primary__IO;
	FRigUnit_AimItem_Target Orient_Bones_AimBoneMath_Secondary__IO;
	FRigUnit_AimConstraint_WorldUp FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO;
	FQuat ComputePoleVector_MathQuaternionFromEuler_Result = FQuat::Identity;
	FQuat ComputePoleVector_MathQuaternionToEuler_Value = FQuat::Identity;
	FQuat FWD_TwoBoneLimb_Set_Transform_1_Value = FQuat::Identity;
	FVector Get_Module_Metadata_1_Value = FVector::ZeroVector;
	FVector CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_1_B = FVector::ZeroVector;
	FVector ComputePoleVector_MathQuaternionToEuler_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorUnit_3_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorCross_1_1_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorUnit_1_Result = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Axis_Get_Module_Metadata_2_Value = FVector::ZeroVector;
	FVector ConstructionGraph___CollapseNode_RigVMFunction_MathVectorDistance_A = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorCross_1_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorScale_3_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_3_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorScale_2_Result = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Axis_If_1_False = FVector::ZeroVector;
	FVector CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_1_A = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Axis_If_2_Result = FVector::ZeroVector;
	FVector CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_2_B = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Axis_Get_Module_Metadata_2_1_Value = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorUnit_2_Result = FVector::ZeroVector;
	FVector CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_2_A = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorScale_1_Result = FVector::ZeroVector;
	FVector CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_B = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_2_Result = FVector::ZeroVector;
	FVector CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_A = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorScale_Result = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Axis_If_2_False = FVector::ZeroVector;
	FVector FindClosestBone_MathVectorDistance_A = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Axis_If_1_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorUnit_Result = FVector::ZeroVector;
	FVector FindClosestBone_MathVectorDistance_B = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_A = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_1_Result = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_1_B = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorSub_1_A = FVector::ZeroVector;
	FVector ComputePoleVector_MathVectorAdd_Result = FVector::ZeroVector;
	FVector ConstructionGraph___CollapseNode_RigVMFunction_MathVectorDistance_B = FVector::ZeroVector;
	FVector ComputePoleVector_Entry_Origin_Scale = FVector::ZeroVector;
	FVector ConstructionGraph___Add_Result = FVector::ZeroVector;
	FVector ConstructionGraph___Get_Module_Metadata_3_Value = FVector::ZeroVector;
	FVector IKTwoBone_DebugLineItemSpace_B = FVector::ZeroVector;
	FVector Get_Side_Metadata_Multiply_4_A = FVector::ZeroVector;
	FVector Get_Side_Metadata_Get_Module_Metadata_4_Value = FVector::ZeroVector;
	FVector IKTwoBone_DebugLineItemSpace_A = FVector::ZeroVector;
	FVector Get_Side_Metadata_Multiply_4_Result = FVector::ZeroVector;
	FVector CONNECT_Arm_Get_Module_Metadata_3_Value = FVector::ZeroVector;
	FVector IKTwoBone_TwoBoneIKSimplePerItem_PoleVector = FVector::ZeroVector;
	FVector RigVMModel_Deprecated___CollapseNode_RigVMFunction_MathVectorDistance_A = FVector::ZeroVector;
	FVector IKTwoBone_Entry_scale = FVector::ZeroVector;
	FVector RigVMModel_Deprecated___CollapseNode_RigVMFunction_MathVectorDistance_B = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Add_Result = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Add_A = FVector::ZeroVector;
	FVector RigVMModel_Deprecated___Add_Result = FVector::ZeroVector;
	FVector RigVMModel_Deprecated___Get_Module_Metadata_3_Value = FVector::ZeroVector;
	FVector RigVMModel_Deprecated___Get_Module_Metadata_2_Value = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Softness_MathVectorDistance_B = FVector::ZeroVector;
	FVector Orient_Bones_Entry_Primary_Axis = FVector::ZeroVector;
	FVector Orient_Bones_Entry_Secondary_Axis = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Multiply_1_Result = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Multiply_Result = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_If_Result = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Value = FVector::ZeroVector;
	FVector LocalVariable__CONSTR_TwoBoneLimb_Mirror_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Subtract_2_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Entry_Primary_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Entry_Secondary_Axis = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Entry_Offset_Elbow_Bone = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Subtract_2_B = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Subtract_2_A = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Entry_Secondary_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Entry_PV_Follow_Aim_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Entry_PV_Follow_Up_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Entry_PV_Follow_Aim_Direction = FVector::ZeroVector;
	FVector CONSTR_TwoBoneLimb_Entry_Primary_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_1_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Softness_MathVectorDistance_A = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_2_B__IO = FVector::ZeroVector;
	FVector IKTwoBone_Entry_Secondary_Axis = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___1_1_1_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_Result = FVector::ZeroVector;
	FVector LocalVariable__Orient_Bones_Secondary_Target = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___1_1_1_1_B__IO = FVector::ZeroVector;
	FVector Orient_Bones_DISPATCH_RigVMDispatch_If_True = FVector::ZeroVector;
	FVector Color_Module_Controls_Get_Module_Metadata_4_1_Value = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___1_1_B__IO = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___1_1_1_1_1_2_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result = FVector::ZeroVector;
	FVector Scale_Module_Controls_Multiply_1_Multiply_1_Result = FVector::ZeroVector;
	FVector Axis_to_Bool_Entry_Value = FVector::ZeroVector;
	FVector Scale_Module_Controls_Multiply_1_Multiply_1_A = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___B__IO = FVector::ZeroVector;
	FVector Orient_Bones_DISPATCH_RigVMDispatch_If_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_IKTwoBone_Secondary_Axis__IO = FVector::ZeroVector;
	FVector Scale_Module_Controls_Multiply_1_Multiply_1_1_B = FVector::ZeroVector;
	FVector Scale_Module_Controls_Multiply_1_Multiply_1_B = FVector::ZeroVector;
	FVector Create_Bone_Chain_Entry_Secondary_Axis = FVector::ZeroVector;
	FVector IKTwoBone_Entry_Primary_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True__IO = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___1_1_1_1_1_1_B__IO = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Dot___1_1_1_1_1_B__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_1_B__IO = FVector::ZeroVector;
	FVector Scale_Module_Controls_Multiply_1_Multiply_1_1_Result = FVector::ZeroVector;
	FVector LocalVariable__Is_Right_Side_v2_vector_pos = FVector::ZeroVector;
	FVector Is_Right_Side_v2_Entry_Mirror_Plane = FVector::ZeroVector;
	FVector Axis_to_Bool_RigVMFunction_MathVectorMake_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Get_Module_Metadata_4_Value = FVector::ZeroVector;
	FVector Create_Bone_Chain_Entry_Primary_Axis = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_IKTwoBone_Primary_Axis__IO = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Unit_1_Result = FVector::ZeroVector;
	FVector FWD_TwoBoneLimb_Multiply_1_2_Result = FVector::ZeroVector;
	FVector LocalVariable__FWD_TwoBoneLimb_Mirror_Axis = FVector::ZeroVector;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedParent;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element;
	TArray<FRigElementKey> FWD_TwoBoneLimb_Get_Module_Metadata_5_Value;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element;
	TArray<FCachedRigElement> Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedNewParent;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element;
	FRigElementKey LocalVariable__FWD_TwoBoneLimb_Effector_Null;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element;
	TArray<FCachedRigElement> Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedOldParent;
	TArray<FRigElementKey> FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Value;
	FRigElementKey FWD_TwoBoneLimb_Entry_FK_Arm_Rotation_Space;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element;
	TArray<FCachedRigElement> Project_to_New_Parents_ProjectTransformToNewParent_12_1_CachedChild;
	FRigElementKey LocalVariable__FWD_TwoBoneLimb_Effector_Ori;
	FRigElementKey Project_to_New_Parents_ArrayIterator_3_Element;
	FRigElementKey Parent_Entry_Child;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO;
	TArray<FCachedRigElement> FindClosestBone_GetTransform_1_CachedIndex;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_ParentConstraint_1_ParentCaches;
	TArray<FCachedRigElement> FindClosestBone_GetTransform_CachedIndex;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element;
	TArray<FCachedRigElement> Parent_ProjectTransformToNewParent_CachedOldParent;
	FRigElementKey FindClosestBone_ArrayIterator_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedChild;
	TArray<bool> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_bIsInitialized;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO;
	FRigElementKey FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ParentConstraint_2_ChildCache;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_ParentConstraint_2_ParentCaches;
	TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_Parents__IO;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_ParentConstraint_ParentCaches;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedChild;
	FRigElementKey FWD_TwoBoneLimb_Entry_End_Ctrl;
	TArray<FRigElementKey> FWD_TwoBoneLimb_Entry_Driven_Bones;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_GetTransform_1_1_CachedIndex;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element;
	TArray<FCachedRigElement> Parent_Set_Transform_CachedIndex;
	FRigElementKey Project_to_New_Parents_ArrayGetAtIndex_6_Element;
	TArray<FRigElementKey> LocalVariable__FWD_TwoBoneLimb_Aim_Follow_Bones;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value;
	TArray<FRigElementKey> Project_to_New_Parents_Entry_Parents;
	TArray<FCachedRigElement> Get_Side_Metadata_GetTransform_1_CachedIndex;
	TArray<FCachedRigElement> Match_2_Bones_IK_onto_FK_ProjectTransformToNewParent_13_1_CachedNewParent;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element;
	TArray<FRigElementKey> FWD_TwoBoneLimb_Entry_IK_Controls;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element;
	FRigElementKey FindClosestBone_Return_Value;
	TArray<FCachedRigElement> Match_2_Bones_IK_onto_FK_ProjectTransformToNewParent_13_1_CachedChild;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element;
	FRigElementKey Match_2_Bones_IK_onto_FK_ArrayGetAtIndex_2_Element;
	TArray<FRigElementKey> Project_to_New_Parents_Entry_Children;
	TArray<FCachedRigElement> Match_2_Bones_IK_onto_FK_SetTransform_4_1_CachedIndex;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_SetControlVisibility_CachedControlIndices;
	TArray<FCachedRigElement> Match_2_Bones_IK_onto_FK_SetTransform_4_CachedIndex;
	TArray<FCachedRigElement> Match_2_Bones_IK_onto_FK_ProjectTransformToNewParent_13_1_CachedOldParent;
	FRigElementKey FWD_TwoBoneLimb_FindClosestBone_0_Value;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_SetControlVisibility_2_CachedControlIndices;
	TArray<FCachedRigElement> Parent_ProjectTransformToNewParent_CachedChild;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value;
	FRigElementKey Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedChild;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Set_Transform_CachedIndex;
	FRigElementKey FindClosestBone_Entry_Item;
	TArray<FConstraintParent> FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ChildCache;
	TArray<FRigElementKey> LocalVariable__FWD_TwoBoneLimb_Rig_Bones;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ParentCaches;
	TArray<FConstraintParent> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO;
	TArray<FRigElementKey> FindClosestBone_Entry_Bones;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ChildCache;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ParentCaches;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_SetControlVisibility_2_1_CachedControlIndices;
	FRigElementKey FWD_TwoBoneLimb_At_Element;
	FRigElementKey Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element;
	FRigElementKey Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element;
	FRigElementKey FWD_TwoBoneLimb_Get_Module_Metadata_3_Value;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Cache;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value;
	FRigElementKey Parent_Entry_New_Parent;
	TArray<FCachedRigElement> Project_to_New_Parents_SetTransform_10_1_1_1_2_1_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUpSpaceCache;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ChildCache;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ParentCaches;
	FRigElementKey Match_2_Bones_IK_onto_FK_Entry_Pole_Vector_Control;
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
	TArray<FCachedRigElement> Parent_ProjectTransformToNewParent_CachedNewParent;
	TArray<FRigElementKey> FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Items;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element;
	TArray<FConstraintParent> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ChildCache;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ParentCaches;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_SetControlVisibility_3_CachedControlIndices;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_SetControlVisibility_3_1_CachedControlIndices;
	FRigElementKey LocalVariable__FWD_TwoBoneLimb_Aligned_Null;
	FRigElementKey Match_2_Bones_IK_onto_FK_Entry_IK_Control;
	FRigElementKey Get_Side_Metadata_Entry_Item;
	TArray<FRigElementKey> FWD_TwoBoneLimb_Entry_Bones;
	TArray<FRigElementKey> FWD_TwoBoneLimb_Entry_FK_Controls;
	FRigElementKey FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element;
	TArray<FRigElementKey> Match_2_Bones_IK_onto_FK_Entry_Bones;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_GetTransform_3_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedNewParent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Set_Transform_1_CachedIndex;
	FRigElementKey FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element;
	TArray<FCachedRigElement> ComputePoleVector_GetTransform_1_1_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_CachedIndex;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedOldParent;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_ParentConstraint_1_ChildCache;
	TArray<FCachedRigElement> ComputePoleVector_GetTransform_CachedIndex;
	TArray<FCachedRigElement> ComputePoleVector_GetTransform_1_CachedIndex;
	FRigElementKey ComputePoleVector_Entry_Bone_C;
	FRigElementKey ComputePoleVector_Entry_Bone_B;
	FRigElementKey ComputePoleVector_Entry_Bone_A;
	TArray<FCachedRigElement> IKTwoBone_GetTransform_4_CachedIndex;
	TArray<FCachedRigElement> IKTwoBone_RigUnit_GetTransform_14_1_CachedIndex;
	TArray<FCachedRigElement> IKTwoBone_TwoBoneIKSimplePerItem_CachedPoleVectorSpaceIndex;
	TArray<FCachedRigElement> IKTwoBone_TwoBoneIKSimplePerItem_CachedEffectorItemIndex;
	TArray<FCachedRigElement> IKTwoBone_TwoBoneIKSimplePerItem_CachedItemBIndex;
	TArray<FCachedRigElement> IKTwoBone_TwoBoneIKSimplePerItem_CachedItemAIndex;
	TArray<FCachedRigElement> IKTwoBone_RigUnit_GetTransform_14_1_1_1_CachedIndex;
	TArray<FCachedRigElement> IKTwoBone_ProjectTransformToNewParent_CachedNewParent;
	TArray<FCachedRigElement> IKTwoBone_ProjectTransformToNewParent_CachedOldParent;
	TArray<FCachedRigElement> IKTwoBone_ProjectTransformToNewParent_CachedChild;
	FRigElementKey IKTwoBone_Entry_End_Ctrl;
	FRigElementKey FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element;
	FRigElementKey IKTwoBone_Entry_Bone_C;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_CachedIndex;
	FRigElementKey IKTwoBone_Entry_Bone_B;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedChild;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedParent;
	FRigElementKey FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element;
	FRigElementKey IKTwoBone_Entry_Bone_A;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_CachedIndex;
	TArray<FArm_FCachedRigElement_Array> FWD_TwoBoneLimb_SetControlVisibility_1_CachedControlIndices;
	FRigElementKey IKTwoBone_Entry_Pole_Vector_Node;
	TArray<FCachedRigElement> FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_CachedIndex;
	TArray<FCachedRigElement> ColorizeControls_GetTransform_2_1_CachedIndex;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedChild;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedParent;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_GetTransform_CachedIndex;
	FRigElementKey INV_TwoBoneLimb_Get_Module_Metadata_Value;
	TArray<int32> RigVMModel_Deprecated___GetAnimationChannel_1_CachedChannelHash;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_HierarchyAddSocket_1_1_1_Item;
	TArray<FRigElementKey> INV_TwoBoneLimb_SetAnimationChannel_CachedChannelKey;
	TArray<int32> INV_TwoBoneLimb_SetAnimationChannel_CachedChannelHash;
	TArray<FRigElementKey> INV_TwoBoneLimb_FindItemsWithMetadataTag_Items;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_7_Result;
	FRigElementKey INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element;
	TArray<FCachedRigElement> FWD_Basic_Twist_Rig_Get_Metadata_3_Cache;
	FRigElementKey FWD_Basic_Twist_Rig_Get_Metadata_Value;
	TArray<FCachedRigElement> FWD_Basic_Twist_Rig_Get_Metadata_Cache;
	FRigElementKey CONNECT_Arm_Item_2_Item__IO;
	TArray<FRigElementKey> RigVMModel_Deprecated___GetAnimationChannel_1_CachedChannelKey;
	FRigElementKey INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value;
	FRigElementKey FWD_Basic_Twist_Rig_For_Each_Element;
	TArray<FCachedRigElement> INV_TwoBoneLimb_ProjectTransformToNewParent_CachedChild;
	TArray<FCachedRigElement> INV_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent;
	TArray<FCachedRigElement> INV_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent;
	TArray<FCachedRigElement> INV_TwoBoneLimb_Set_Transform_CachedIndex;
	TArray<FRigElementKey> INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Items;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_GetTransform_1_CachedIndex;
	FRigElementKey INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element;
	TArray<FTransform> Create_Bone_Chain_Entry_Transforms;
	FRigElementKey Add_Null_Below_Entry_Item;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Element;
	TArray<FCachedRigElement> Set_Closest_Bone_Set_Metadata_1_Cache;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Return_Template_Bones;
	TArray<FRigElementKey> FindItemsWithMetadataTag_4_1_1_Items;
	TArray<FRigElementKey> ConstructionGraph___Create_Sockets_FindItemsWithMetadataTag_1_1_Items;
	TArray<FRigElementKey> ConstructionGraph___Create_Sockets_CollectionChildrenArray_1_1_Items;
	FRigElementKey ConstructionGraph___Get_Module_Metadata_Value;
	FRigElementKey ConstructionGraph___CollapseNode_ResolveConnector_1_Result;
	TArray<FRigElementKey> FindItemsWithMetadataTag_4_1_1_1_1_Items;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_Result;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones;
	TArray<FCachedRigElement> Is_Right_Side_v2_GetTransform_2_1_2_CachedIndex;
	FRigElementKey Create_Bone_Chain_Entry_Parent;
	FLinearColor Color_Module_Controls_Entry_RightColor = FLinearColor(ForceInitToZero);
	FLinearColor Color_Module_Controls_DISPATCH_RigVMDispatch_If_2_Result = FLinearColor(ForceInitToZero);
	FRigElementKey ConstructionGraph___ResolveConnector_3_Result;
	TArray<FRigElementKey> ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Spaces__IO;
	FRigElementKey CONSTR_TwoBoneLimb_HierarchyGetParent_1_Parent;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_4_Items;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Control;
	FRigElementKey DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_Element;
	TArray<FRigElementKey> FindItemsWithMetadataTag_4_1_1_1_Items;
	TArray<int32> GetAnimationChannel_3_CachedChannelHash;
	FRigElementKey CONSTR_TwoBoneLimb_At_2_Element;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Secondary;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_5_CachedIndex;
	TArray<FRigElementKey> ConstructionGraph___Create_Sockets_CollectionChildrenArray_3_Items;
	FLinearColor Color_Module_Controls_Entry_CenterColor = FLinearColor(ForceInitToZero);
	TArray<FCachedRigElement> ConstructionGraph___Create_Sockets_HierarchyGetParent_1_CachedChild;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_2_Items;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element;
	TArray<FRigElementKey> ConstructionGraph___CONSTR_TwoBoneLimb_Template_Bones;
	FRigElementKey Create_Bone_Chain_HierarchyAddBone_Item;
	FRigElementKey CONNECT_Arm_Item_2_2_Item__IO;
	FRigElementKey CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Item;
	FRigElementKey CONSTR_TwoBoneLimb_Entry_Start_Bone_Connector;
	FRigElementKey CONSTR_TwoBoneLimb_Entry_Settings_Control_Connector;
	TArray<FCachedRigElement> ConstructionGraph___CollapseNode_GetTransform_CachedIndex;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Entry_PV_Control_Spaces;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element;
	FString Create_Bone_Chain_RigVMFunction_StringPadInteger_Result;
	FRigElementKey LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl;
	FRigElementKey Control_Stack_at_Position_SpawnControl_Item;
	TArray<FRigElementKey> LocalVariable__CONSTR_TwoBoneLimb_Aim_Follow_Bones;
	TArray<FRigElementKey> GetAnimationChannel_4_CachedChannelKey;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_2_1_1_CachedIndex;
	FRigElementKey DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element;
	TArray<FRigElementKey> GetAnimationChannel_3_CachedChannelKey;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_CachedChild;
	FRigElementKey DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element;
	TArray<FArm_FCachedRigElement_Array> CONSTR_TwoBoneLimb_GetTransformItemArray_1_CachedIndex;
	TArray<int32> GetAnimationChannel_2_CachedChannelHash;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedChild;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null;
	FRigElementKey CONSTR_TwoBoneLimb_HierarchyGetParent_2_Parent;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Bottom_Null;
	FRigElementKey Add_Null_Above_Return_Null;
	FRigElementKey ConstructionGraph___Create_Sockets_HierarchyAddSocket_1_2_Item;
	FRigElementKey ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element;
	TArray<FRigElementKey> Color_Module_Controls_Entry_Controls;
	FLinearColor Color_Module_Controls_Entry_LeftColor = FLinearColor(ForceInitToZero);
	TArray<FCachedRigElement> ConstructionGraph___Create_Sockets_SetMetadataTag_4_1_CachedIndex;
	FLinearColor Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Value = FLinearColor(ForceInitToZero);
	FLinearColor Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Value = FLinearColor(ForceInitToZero);
	FRigElementKey INV_TwoBoneLimb_At_Element;
	TArray<FTransform> CONSTR_TwoBoneLimb_GetTransformItemArray_Transforms;
	FRigElementKey ConstructionGraph___Create_Sockets_HierarchyAddSocket_1_1_1_Item;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Position_Secondary;
	TArray<FRigElementKey> ConstructionGraph___Create_Sockets_CollectionChildrenArray_2_1_Items;
	TArray<FRigElementKey> ConstructionGraph___CONSTR_TwoBoneLimb_PV_Control_Spaces__IO;
	TArray<FRigElementKey> Set_Closest_Bone_Entry_Items;
	FRigElementKey Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_2_Element;
	FRigElementKey Set_Closest_Bone_FindClosestBone_1_Value;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control;
	TArray<FCachedRigElement> FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_ChildCache;
	TArray<FCachedRigElement> Control_Stack_at_Position_Set_Transform_CachedIndex;
	TArray<FTransform> CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms__IO;
	FRigElementKey CONSTR_TwoBoneLimb_Entry_Middle_Bone_Connector;
	FRigElementKey CONSTR_TwoBoneLimb_Entry_Parent_Control_Connector;
	FRigElementKey CONSTR_TwoBoneLimb_Entry_Pole_Vector_Parent_Connector;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_4_1_1_1_1_Items;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Entry_IK_Control_Spaces;
	FRigElementKey RigVMModel_Deprecated___DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element;
	FRigElementKey ConstructionGraph___CollapseNode_ResolveConnector_2_Result;
	TArray<FCachedRigElement> FWD_Basic_Twist_Rig_Get_Metadata_2_Cache;
	FRigElementKey CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Item;
	TArray<FRigElementKey> RigVMModel_Deprecated___GetAnimationChannel_4_CachedChannelKey;
	TArray<int32> GetAnimationChannel_1_CachedChannelHash;
	FRigElementKey INV_TwoBoneLimb_At_1_Element;
	FRigElementKey LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_4_1_1_1_Items;
	FRigElementKey LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl;
	FRigElementKey INV_TwoBoneLimb_Get_Metadata_1_Value;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_GetTransform_1_CachedIndex;
	FRigElementKey Control_Stack_at_Position_Return_Control;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_4_1_Result;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_2_1_CachedIndex;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_4_Result;
	FRigElementKey Control_Stack_at_Position_Return_Secondary;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_2_CachedIndex;
	FRigElementKey Control_Stack_at_Position_Return_Bottom_Null;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_ResolveConnector_5_Result;
	TArray<FArm_FCachedRigElement_Array> CONSTR_TwoBoneLimb_GetTransformItemArray_CachedIndex;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_CachedParent;
	FRigElementKey RigVMModel_Deprecated___DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_Element;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_GetTransform_5_CachedIndex;
	FRigElementKey CONSTR_TwoBoneLimb_SpawnAnimationChannel_Item;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_2_2_1_Items;
	TArray<FArm_FCachedRigElement_Array> CONSTR_TwoBoneLimb_SetTransformItemArray_CachedIndex;
	TArray<FRigElementKey> GetAnimationChannel_2_CachedChannelKey;
	TArray<FRigElementKey> RigVMModel_Deprecated___GetAnimationChannel_3_CachedChannelKey;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedParent;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_Result;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary;
	FRigElementKey CONSTR_TwoBoneLimb_Add_Null_Below_Null;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_Element;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Null;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_CachedIndex;
	TArray<FCachedRigElement> FWD_Basic_Twist_Rig_Get_Metadata_1_Cache;
	TArray<FConstraintParent> FWD_Basic_Twist_Rig_PositionConstraintLocalSpaceOffset_Parents__IO;
	TArray<FCachedRigElement> CONNECT_Arm_HierarchyGetParent_CachedParent;
	FRigElementKey CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Element;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_1_CachedIndex;
	TArray<int32> RigVMModel_Deprecated___GetAnimationChannel_4_CachedChannelHash;
	TArray<FCachedRigElement> Control_Stack_at_Position_Set_Transform_1_CachedIndex;
	FRigElementKey Control_Stack_at_Item_Return_Null;
	TArray<FRigElementKey> Orient_Bones_Entry_Bones;
	FRigElementKey RigVMModel_Deprecated___ResolveConnector_7_1_1_Result;
	TArray<FCachedRigElement> CONNECT_Arm_HierarchyGetParent_4_CachedParent;
	FRigElementKey ConstructionGraph___Create_Sockets_ResolveConnector_5_Result;
	TArray<FCachedRigElement> Control_Stack_at_Position_GetTransform_2_CachedIndex;
	TArray<FCachedRigElement> ConstructionGraph___Create_Sockets_HierarchyGetParent_1_CachedParent;
	FLinearColor Color_Module_Controls_DISPATCH_RigVMDispatch_If_Result = FLinearColor(ForceInitToZero);
	FRigElementKey ConstructionGraph___Create_Sockets_HierarchyGetParent_1_Parent;
	FRigElementKey ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Element;
	TArray<FRigElementKey> INV_TwoBoneLimb_FindItemsWithMetadataTag_2_3_Items;
	TArray<FCachedRigElement> Add_Null_Above_HierarchyGetParent_CachedChild;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Position_Bottom_Null;
	TArray<FCachedRigElement> Orient_Bones_HierarchyGetParent_CachedChild;
	FRigElementKey CONSTR_TwoBoneLimb_HierarchyGetParent_Parent;
	TArray<FCachedRigElement> Add_Null_Above_HierarchyGetParent_CachedParent;
	FRigElementKey ConstructionGraph___Create_Sockets_For_Each_1_Element;
	FRigElementKey Control_Stack_at_Position_SpawnControl_1_Item;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Position_Null;
	TArray<FCachedRigElement> Orient_Bones_HierarchyGetParent_1_CachedChild;
	TArray<FCachedRigElement> Orient_Bones_HierarchyGetParent_1_CachedParent;
	FRigElementKey ConstructionGraph___Get_Module_Metadata_1_Value;
	TArray<FRigElementKey> Set_Closest_Bone_Entry_Bones;
	TArray<FArm_FCachedRigElement_Array> FWD_Basic_Twist_Rig_PositionConstraintLocalSpaceOffset_ParentCaches;
	TArray<FTransform> CONSTR_TwoBoneLimb_GetTransformItemArray_1_Transforms;
	FRigElementKey RigVMModel_Deprecated___DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element;
	TArray<FCachedRigElement> INV_TwoBoneLimb_Get_Metadata_Cache;
	FRigElementKey INV_TwoBoneLimb_For_Each_Element;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element;
	FRigElementKey CONNECT_Arm_HierarchyGetParent_4_Parent;
	FRigElementKey CONNECT_Arm_GetCandidates_2_1_1_1_Connector;
	TArray<FCachedRigElement> Control_Stack_at_Position_GetTransform_CachedIndex;
	TArray<FRigElementKey> CONSTR_Basic_Twist_Rig_Entry_Template_Bones;
	FRigElementKey CONNECT_Arm_Item_1_1_1_Item__IO;
	TArray<FRigElementKey> FWD_Basic_Twist_Rig_ResolveArrayConnector_Result;
	TArray<FCachedRigElement> Add_Null_Above_GetTransform_1_CachedIndex;
	FRigElementKey CONSTR_TwoBoneLimb_Entry_End_Bone_Connector;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_4_1_1_Items;
	FRigElementKey Control_Stack_at_Position_If_1_Result;
	TArray<FRigElementKey> CONSTR_Basic_Twist_Rig_ResolveArrayConnector_Result;
	TArray<FCachedRigElement> ConstructionGraph___CollapseNode_GetTransform_1_CachedIndex;
	FRigElementKey Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Result;
	FRigElementKey FWD_Basic_Twist_Rig_Get_Metadata_1_Value;
	FRigElementKey Control_Stack_at_Position_Entry_Parent;
	TArray<FCachedRigElement> Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Cache;
	TArray<FCachedRigElement> Orient_Bones_AimBoneMath_PrimaryCachedSpace;
	TArray<FCachedRigElement> Orient_Bones_AimBoneMath_SecondaryCachedSpace;
	TArray<bool> Orient_Bones_AimBoneMath_bIsInitialized;
	TArray<FCachedRigElement> Orient_Bones_Set_Transform_1_CachedIndex;
	TArray<FCachedRigElement> Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Cache;
	TArray<FArm_FCachedRigElement_Array> FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_ParentCaches;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Bottom_Null;
	FRigElementKey CONNECT_Arm_HierarchyGetParent_1_Parent;
	FRigElementKey CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_Item;
	TArray<FCachedRigElement> Control_Stack_at_Position_SetMetadataTag_CachedIndex;
	FRigElementKey Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Value;
	TArray<FRigElementKey> GetAnimationChannel_1_CachedChannelKey;
	FRigElementKey Control_Stack_at_Item_Entry_Item;
	TArray<FCachedRigElement> INV_TwoBoneLimb_Get_Metadata_1_Cache;
	FRigElementKey Control_Stack_at_Item_Entry_Parent;
	TArray<FArm_FCachedRigElement_Array> Orient_Bones_GetTransformItemArray_CachedIndex;
	FRigElementKey LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl;
	FRigElementKey CONNECT_Arm_ResolveConnector_3_1_1_2_1_Result;
	TArray<int32> RigVMModel_Deprecated___GetAnimationChannel_2_CachedChannelHash;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element;
	TArray<FRigElementKey> RigVMModel_Deprecated___GetAnimationChannel_2_CachedChannelKey;
	TArray<FCachedRigElement> Orient_Bones_GetTransform_1_CachedIndex;
	FRigElementKey Debug_Item_Entry_Item;
	FRigElementKey ResolveConnector_7_1_1_Result;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_2_2_1_1_Items;
	FRigElementKey RigVMModel_Deprecated___DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element;
	TArray<FRigElementKey> RigVMModel_Deprecated___Create_Sockets_FindItemsWithMetadataTag_1_1_Items;
	TArray<FCachedRigElement> RigVMModel_Deprecated___Create_Sockets_SetMetadataTag_4_1_CachedIndex;
	FRigElementKey Control_Stack_at_Item_Return_Control;
	FRigElementKey INV_TwoBoneLimb_ResolveConnector_1_Result;
	FRigElementKey Control_Stack_at_Position_Return_Null;
	TArray<FRigElementKey> Create_Bone_Chain_Return_Bones;
	FRigElementKey Control_Stack_at_Item_Return_Secondary;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_HierarchyAddSocket_1_2_Item;
	FRigElementKey Control_Stack_at_Item_Return_Bottom_Null;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_1_Result;
	TArray<FCachedRigElement> Debug_Item_GetTransform_CachedIndex;
	FRigElementKey CONSTR_Basic_Twist_Rig_For_Each_Element;
	FRigElementKey CONNECT_Arm_GetCandidates_2_1_1_2_1_Connector;
	TArray<FCachedRigElement> CONNECT_Arm_HierarchyGetParent_CachedChild;
	TArray<int32> RigVMModel_Deprecated___GetAnimationChannel_5_CachedChannelHash;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element;
	TArray<FRigElementKey> RigVMModel_Deprecated___GetAnimationChannel_5_CachedChannelKey;
	TArray<FCachedRigElement> Is_Right_Side_v2_GetTransform_1_CachedIndex;
	FRigElementKey CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Item;
	TArray<FCachedRigElement> INV_TwoBoneLimb_GetTransform_CachedIndex;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_4_1_Items;
	FRigElementKey CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Item;
	TArray<FCachedRigElement> Control_Stack_at_Item_GetTransform_1_CachedIndex;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_Set_Transform_2_CachedIndex;
	FRigElementKey RigVMModel_Deprecated___DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element;
	FRigElementKey Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Element;
	FRigElementKey CONSTR_Basic_Twist_Rig_FindClosestBone_1_Value;
	TArray<FCachedRigElement> INV_TwoBoneLimb_Set_Transform_1_CachedIndex;
	TArray<int32> RigVMModel_Deprecated___GetAnimationChannel_3_CachedChannelHash;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_GetTransform_3_CachedIndex;
	TArray<FRigElementKey> RigVMModel_Deprecated___Create_Sockets_CollectionChildrenArray_3_Items;
	TArray<FCachedRigElement> Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Cache;
	FRigElementKey Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Bones;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_2_Result;
	FRigElementKey INV_TwoBoneLimb_At_2_Element;
	TArray<FCachedRigElement> INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_Bottom_Null;
	TArray<FRigElementKey> CONSTR_Basic_Twist_Rig_Clone_Clone;
	FRigElementKey CONSTR_TwoBoneLimb_Add_Null_Below_1_Null;
	TArray<FRigElementKey> FindItemsWithMetadataTag_2_2_1_1_Items;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_5_Items;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Element;
	FRigElementKey Add_Null_Below_Return_Null;
	FRigElementKey Add_Null_Above_Entry_Item;
	FRigElementKey CONSTR_Basic_Twist_Rig_FindClosestBone_0_Value;
	FRigElementKey CONNECT_Arm_ResolveConnector_3_1_1_1_Result;
	TArray<FRigElementKey> INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Items;
	FRigElementKey INV_TwoBoneLimb_ResolveConnector_2_Result;
	FRigElementKey Offset_Initial_Transform_Entry_Item;
	FRigElementKey CONNECT_Arm_ResolveConnector_3_1_1_2_Result;
	TArray<FCachedRigElement> Add_Null_Below_GetTransform_1_CachedIndex;
	FRigElementKey CONNECT_Arm_Item_2_1_Item__IO;
	FRigElementKey Is_Right_Side_v2_Entry_Item;
	TArray<FRigElementKey> RigVMModel_Deprecated___FindItemsWithMetadataTag_2_2_2_Items;
	TArray<FRigElementKey> CONNECT_Arm_GetCandidates_2_1_1_2_1_Candidates;
	TArray<FCachedRigElement> Control_Stack_at_Position_GetTransform_1_CachedIndex;
	TArray<FCachedRigElement> Offset_Initial_Transform_GetTransform_1_1_CachedIndex;
	TArray<FCachedRigElement> RigVMModel_Deprecated___Create_Sockets_HierarchyGetParent_1_CachedParent;
	TArray<FCachedRigElement> RigVMModel_Deprecated___Create_Sockets_HierarchyGetParent_1_CachedChild;
	TArray<FRigElementKey> RigVMModel_Deprecated___DISPATCH_RigDispatch_GetModuleMetadata_1_Value;
	FRigElementKey CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_Element;
	TArray<FCachedRigElement> Offset_Initial_Transform_Set_Transform_1_1_CachedIndex;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_HierarchyGetParent_1_Parent;
	TArray<FRigElementKey> CONNECT_Arm_GetCandidates_2_1_1_2_Candidates;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Element;
	FRigElementKey CONNECT_Arm_HierarchyGetParent_Parent;
	TArray<FCachedRigElement> FWD_Basic_Twist_Rig_PositionConstraintLocalSpaceOffset_ChildCache;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Secondary;
	TArray<FRigElementKey> RigVMModel_Deprecated___Create_Sockets_CollectionChildrenArray_1_1_Items;
	TArray<int32> RigVMModel_Deprecated___GetAnimationChannel_CachedChannelHash;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_GetTransform_CachedIndex;
	TArray<FRigElementKey> RigVMModel_Deprecated___GetAnimationChannel_CachedChannelKey;
	FRigElementKey CONNECT_Arm_GetCandidates_2_1_1_2_Connector;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_Set_Transform_1_CachedIndex;
	FRigElementKey Add_Null_Above_HierarchyGetParent_Parent;
	TArray<FCachedRigElement> CONNECT_Arm_HierarchyGetParent_4_CachedChild;
	FLinearColor Color_Module_Controls_DISPATCH_RigVMDispatch_If_1_Result = FLinearColor(ForceInitToZero);
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Null;
	FLinearColor Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Value = FLinearColor(ForceInitToZero);
	TArray<FCachedRigElement> Control_Stack_at_Position_Set_Transform_1_1_CachedIndex;
	FRigElementKey CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Element;
	TArray<FCachedRigElement> Is_Right_Side_v2_GetTransform_2_1_1_1_CachedIndex;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_GetTransform_4_CachedIndex;
	TArray<FRigElementKey> CONNECT_Arm_GetCandidates_2_1_1_1_Candidates;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_GetTransform_5_CachedIndex;
	FRigElementKey Orient_Bones_HierarchyGetParent_Parent;
	FRigElementKey CONNECT_Arm_ResolveConnector_Result;
	FRigElementKey CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control;
	TArray<FCachedRigElement> Orient_Bones_HierarchyGetParent_CachedParent;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_Set_Metadata_Cache;
	TArray<FCachedRigElement> Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Cache;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_GetTransform_2_CachedIndex;
	FRigElementKey Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Value;
	FRigElementKey ConstructionGraph___Create_Sockets_ResolveConnector_4_1_Result;
	FRigElementKey DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element;
	TArray<FRigElementKey> ConstructionGraph___Create_Sockets_Get_Module_Metadata_3_1_Value;
	FRigElementKey Orient_Bones_HierarchyGetParent_1_Parent;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_GetTransform_3_CachedIndex;
	TArray<FCachedRigElement> Is_Right_Side_v2_GetTransform_1_1_CachedIndex;
	FRigElementKey Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Element;
	TArray<FRigElementKey> Connect_to_Module_Metadata_GetCandidates_1_Candidates;
	FRigElementKey ConstructionGraph___Get_Module_Metadata_1_1_Value;
	FRigElementKey Control_Stack_at_Position_Add_Null_Above_Null;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_For_Each_1_Element;
	TArray<FCachedRigElement> Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Cache;
	FRigElementKey Connect_to_Module_Metadata_GetCandidates_1_Connector;
	TArray<FRigElementKey> FindItemsWithMetadataTag_4_1_Items;
	FRigElementKey RigVMModel_Deprecated___Create_Sockets_ResolveConnector_4_1_Result;
	FRigElementKey CONSTR_TwoBoneLimb_For_Each_1_1_Element;
	FRigElementKey RigVMModel_Deprecated___ResolveConnector_7_1_Result;
	TArray<FCachedRigElement> Is_Right_Side_v2_GetTransform_2_1_2_1_CachedIndex;
	FRigElementKey INV_TwoBoneLimb_ResolveConnector_Result;
	FRigElementKey Connect_to_Module_Metadata_Entry_Connector;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_1_Items;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_Set_Metadata_1_Cache;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_Set_Metadata_2_Cache;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Result;
	TArray<FRigElementKey> RigVMModel_Deprecated___Create_Sockets_CollectionChildrenArray_2_1_Items;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Element;
	TArray<FCachedRigElement> CONSTR_Basic_Twist_Rig_Set_Metadata_3_Cache;
	TArray<FCachedRigElement> Is_Right_Side_v2_GetTransform_2_1_1_1_1_CachedIndex;
	FLinearColor CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor = FLinearColor(ForceInitToZero);
	FLinearColor CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor = FLinearColor(ForceInitToZero);
	FLinearColor CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor = FLinearColor(ForceInitToZero);
	FRigElementKey Has_Socket_Entry_Item;
	TArray<FRigElementKey> Has_Socket_CollectionChildrenArray_Items;
	FRigElementKey CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_False__IO;
	TArray<FRigElementKey> RigVMModel_Deprecated___Create_Sockets_Get_Module_Metadata_3_1_Value;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedParent;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedChild;
	FRigElementKey CONSTR_TwoBoneLimb_HierarchyGetParent_5_Parent;
	TArray<FRigElementKey> Scale_Module_Controls_Entry_Controls;
	FRigElementKey CONSTR_TwoBoneLimb_At_Element;
	TArray<FRigElementKey> GetAnimationChannel_5_CachedChannelKey;
	TArray<FCachedRigElement> Orient_Bones_GetTransform_4_1_1_CachedIndex;
	FRigElementKey Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Element;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Finalize_Controls_FindItemsWithMetadataTag_3_Items;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_1_Items;
	TArray<FRigElementKey> CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_2_3_Items;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element;
	FRigElementKey RigVMModel_Deprecated___ResolveConnector_3_Result;
	TArray<FCachedRigElement> Scale_Module_Controls_GetShapeTransform_CachedControlIndex;
	TArray<FCachedRigElement> CONNECT_Arm_HierarchyGetParent_1_CachedParent;
	FRigElementKey ResolveConnector_7_1_Result;
	TArray<FCachedRigElement> Orient_Bones_GetTransform_4_1_1_1_CachedIndex;
	FRigElementKey Control_Stack_at_Position_HierarchyAddNull_1_Item;
	TArray<FRigElementKey> RigVMModel_Deprecated___CONSTR_TwoBoneLimb_Template_Bones;
	FRigElementKey CONSTR_TwoBoneLimb_ResolveConnector_8_Result;
	TArray<FCachedRigElement> Scale_Module_Controls_SetShapeTransform_CachedControlIndex;
	TArray<FRigElementKey> ColorizeControls_Entry_controls;
	FLinearColor ColorizeControls_Entry_CenterColor = FLinearColor(ForceInitToZero);
	FLinearColor ColorizeControls_Entry_LeftColor = FLinearColor(ForceInitToZero);
	FLinearColor ColorizeControls_Entry_RightColor = FLinearColor(ForceInitToZero);
	TArray<FRigElementKey> RigVMModel_Deprecated___CONSTR_TwoBoneLimb_PV_Control_Spaces__IO;
	FRigElementKey RigVMModel_Deprecated___Get_Module_Metadata_1_Value;
	FRigElementKey RigVMModel_Deprecated___Get_Module_Metadata_1_1_Value;
	FRigElementKey RigVMModel_Deprecated___Get_Module_Metadata_Value;
	TArray<FRigElementKey> ColorizeControls_Entry_ignore_ctrls;
	TArray<FRigElementKey> GetAnimationChannel_CachedChannelKey;
	TArray<int32> GetAnimationChannel_CachedChannelHash;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Element;
	TArray<FRigElementKey> ColorizeControls_ArrayDifference_Result;
	TArray<FCachedRigElement> CONNECT_Arm_HierarchyGetParent_1_CachedChild;
	FRigElementKey ColorizeControls_ArrayIterator_Element;
	TArray<FRigElementKey> DISPATCH_RigDispatch_GetModuleMetadata_1_Value;
	TArray<FRigElementKey> FindItemsWithMetadataTag_2_2_2_Items;
	TArray<FRigElementKey> FindItemsWithMetadataTag_4_Items;
	TArray<FCachedRigElement> Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Cache;
	FRigElementKey ColorizeControls_GetTransform_2_Item__IO;
	TArray<FConstraintParent> FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_Parents__IO;
	TArray<FCachedRigElement> ColorizeControls_GetTransform_2_CachedIndex;
	FRigElementKey INV_TwoBoneLimb_Get_Metadata_Value;
	FRigElementKey ColorizeControls_GetTransform_2_1_Item__IO;
	TArray<FRigElementKey> RigVMModel_Deprecated___CONSTR_TwoBoneLimb_IK_Control_Spaces__IO;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element;
	TArray<FCachedRigElement> Orient_Bones_Set_Transform_CachedIndex;
	FRigElementKey ColorizeControls_GetTransform_2_1_1_Item__IO;
	TArray<FTransform> Orient_Bones_GetTransformItemArray_Transforms;
	TArray<FCachedRigElement> ColorizeControls_GetTransform_2_1_1_CachedIndex;
	FRigElementKey CONSTR_TwoBoneLimb_For_Each_1_Element;
	TArray<int32> GetAnimationChannel_5_CachedChannelHash;
	FRigElementKey LocalVariable__CONSTR_TwoBoneLimb_Effector_Null;
	FRigElementKey Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element;
	TArray<FCachedRigElement> ColorizeControls_SetControlColor_1_CachedControlIndex;
	FRigElementKey DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element;
	TArray<FCachedRigElement> Orient_Bones_GetTransform_CachedIndex;
	TArray<FCachedRigElement> ColorizeControls_SetControlColor_1_1_CachedControlIndex;
	TArray<FCachedRigElement> RigVMModel_Deprecated___CollapseNode_GetTransform_1_CachedIndex;
	FRigElementKey RigVMModel_Deprecated___CollapseNode_ResolveConnector_1_Result;
	TArray<FCachedRigElement> RigVMModel_Deprecated___CollapseNode_GetTransform_CachedIndex;
	FRigElementKey CONNECT_Arm_Item_2_1_1_Item__IO;
	TArray<FCachedRigElement> ColorizeControls_SetControlColor_1_1_1_CachedControlIndex;
	FRigElementKey RigVMModel_Deprecated___CollapseNode_ResolveConnector_2_Result;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_Set_Transform_CachedIndex;
	TArray<FCachedRigElement> CONSTR_TwoBoneLimb_SetMetadataTag_3_CachedIndex;
	TArray<FRigElementKey> FindItemsWithMetadataTag_2_2_1_Items;
	TArray<int32> GetAnimationChannel_4_CachedChannelHash;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_Result = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName Is_Right_Side_v2_BranchNode_4_BlockToRun = NAME_None;
	FName GetAnimationChannel_3_Control = NAME_None;
	FName Add_Null_Above_Entry_New_Suffix = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_BlockToRun = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_1_2_1_1_2_BlockToRun = NAME_None;
	FName Add_Null_Above_Entry_Replace_Suffix = NAME_None;
	FName Is_Right_Side_v2_BranchNode_1_1_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_1_Result = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_1_1_Result = NAME_None;
	FName CONNECT_Arm_If_Result = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_For_Each_1_BlockToRun = NAME_None;
	FName GetAnimationChannel_2_Control = NAME_None;
	FName Is_Right_Side_v2_BranchNode_2_1_BlockToRun = NAME_None;
	FName INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_BranchNode_2_BlockToRun = NAME_None;
	FName FindClosestBone_ArrayIterator_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_Concat_2_Result = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_RigVMFunction_ControlFlowBranch_3_1_BlockToRun = NAME_None;
	FName Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_Concat_2_1_Result = NAME_None;
	FName Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___DISPATCH_RigDispatch_GetModuleMetadata_Value = NAME_None;
	FName INV_TwoBoneLimb_SetAnimationChannel_Control = NAME_None;
	FName Is_Right_Side_v2_BranchNode_4_1_BlockToRun = NAME_None;
	FName INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_Branch_BlockToRun = NAME_None;
	FName Add_Null_Above_Replace_Name = NAME_None;
	FName INV_TwoBoneLimb_For_Each_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_Concat_1_1_Result = NAME_None;
	FName Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_BlockToRun = NAME_None;
	FName CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_BlockToRun = NAME_None;
	FName Connect_to_Module_Metadata_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_1_2_1_1_1_BlockToRun = NAME_None;
	FName Add_Null_Above_Replace_Result = NAME_None;
	FName Is_Right_Side_v2_BranchNode_1_1_1_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___GetAnimationChannel_Control = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___GetAnimationChannel_3_Control = NAME_None;
	FName Connect_to_Module_Metadata_Entry_Module_Metadata_Name = NAME_None;
	FName RigVMModel_Deprecated___RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName Add_Null_Above_Concat_Result = NAME_None;
	FName Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
	FName Is_Right_Side_v2_BranchNode_2_1_1_BlockToRun = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_3_1_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_RigVMFunction_ControlFlowBranch_2_1_BlockToRun = NAME_None;
	FName Orient_Bones_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_BranchNode_1_BlockToRun = NAME_None;
	FName CONNECT_Arm_If_1_Result = NAME_None;
	FName Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_5_1_2_1_BlockToRun = NAME_None;
	FName Debug_Item_Branch_BlockToRun = NAME_None;
	FName Scale_Module_Controls_SetShapeTransform_Control = NAME_None;
	FName RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_Concat_1_1_Result = NAME_None;
	FName GetAnimationChannel_Control = NAME_None;
	FName DISPATCH_RigDispatch_GetModuleMetadata_Value = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_Entry_Name = NAME_None;
	FName Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun = NAME_None;
	FName ColorizeControls_Branch_2_BlockToRun = NAME_None;
	FName ColorizeControls_ArrayIterator_BlockToRun = NAME_None;
	FName CONSTR_Basic_Twist_Rig_For_Each_BlockToRun = NAME_None;
	FName Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	FName ColorizeControls_BranchNode_BlockToRun = NAME_None;
	FName ColorizeControls_BranchNode_1_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___CONSTR_TwoBoneLimb_Current_Side_Name = NAME_None;
	FName ColorizeControls_BranchNode_2_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___GetAnimationChannel_4_Control = NAME_None;
	FName FWD_Basic_Twist_Rig_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName ColorizeControls_Branch_BlockToRun = NAME_None;
	FName ColorizeControls_SetControlColor_1_Control = NAME_None;
	FName Control_Stack_at_Item_Entry_Name = NAME_None;
	FName ColorizeControls_Branch_1_BlockToRun = NAME_None;
	FName ColorizeControls_Branch_1_1_BlockToRun = NAME_None;
	FName Create_Bone_Chain_Entry_Name = NAME_None;
	FName RigVMModel_Deprecated___GetAnimationChannel_2_Control = NAME_None;
	FName ConstructionGraph___Create_Sockets_RigVMFunction_ControlFlowBranch_2_1_BlockToRun = NAME_None;
	FName Create_Bone_Chain_Entry_Optional_Suffix = NAME_None;
	FName ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_BlockToRun = NAME_None;
	FName ConstructionGraph___Create_Sockets_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName ConstructionGraph___Create_Sockets_Concat_2_A = NAME_None;
	FName ConstructionGraph___Create_Sockets_Concat_2_Result = NAME_None;
	FName ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	FName CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_BlockToRun = NAME_None;
	FName ConstructionGraph___Create_Sockets_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	FName FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_Concat_2_A = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_1_2_1_1_2_1_BlockToRun = NAME_None;
	FName Control_Stack_at_Item_Entry_Control_Suffix = NAME_None;
	FName Control_Stack_at_Item_Entry_Null_Suffix = NAME_None;
	FName ConstructionGraph___Create_Sockets_For_Each_1_BlockToRun = NAME_None;
	FName ConstructionGraph___Create_Sockets_RigVMFunction_ControlFlowBranch_3_1_BlockToRun = NAME_None;
	FName Create_Bone_Chain_Concat_Concat_3_Result = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_Concat_2_Result = NAME_None;
	FName ConstructionGraph___Create_Sockets_Concat_1_1_A = NAME_None;
	FName ConstructionGraph___Create_Sockets_Concat_1_1_Result = NAME_None;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_False = NAME_None;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result = NAME_None;
	FName Create_Bone_Chain_Concat_1_Concat_Result = NAME_None;
	FName Control_Stack_at_Position_Entry_Control_Suffix = NAME_None;
	FName Create_Bone_Chain_DISPATCH_RigDispatch_FromString_Result = NAME_None;
	FName Create_Bone_Chain_Concat_1_Concat_1_Result = NAME_None;
	FName RigVMModel_Deprecated___GetAnimationChannel_5_Control = NAME_None;
	FName Create_Bone_Chain_Concat_1_Concat_2_Result = NAME_None;
	FName Create_Bone_Chain_Concat_1_Concat_3_Result = NAME_None;
	FName Control_Stack_at_Position_Entry_Null_Suffix = NAME_None;
	FName RigVMModel_Deprecated___GetAnimationChannel_1_Control = NAME_None;
	FName Create_Bone_Chain_DISPATCH_RigVMDispatch_If_Result = NAME_None;
	FName Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_For_Each_1_BlockToRun = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_3_2_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun = NAME_None;
	FName Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	FName ConstructionGraph___CONSTR_TwoBoneLimb_Current_Side_Name = NAME_None;
	FName CONNECT_Arm_If_2_Result = NAME_None;
	FName Control_Stack_at_Item_If_False = NAME_None;
	FName CONSTR_TwoBoneLimb_Entry_Basename = NAME_None;
	FName CONSTR_TwoBoneLimb_Entry_IK_Control_Basename = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	FName Control_Stack_at_Item_If_Result = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_5_1_2_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_Return_Current_Side_Name = NAME_None;
	FName ComputePoleVector_Branch_BlockToRun = NAME_None;
	FName Create_Bone_Chain_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName Create_Bone_Chain_Concat_Concat_Result = NAME_None;
	FName Create_Bone_Chain_Concat_Concat_1_Result = NAME_None;
	FName Format_Name_Return_Result = NAME_None;
	FName Control_Stack_at_Position_Concat_Result = NAME_None;
	FName Create_Bone_Chain_Concat_Concat_2_Result = NAME_None;
	FName Format_Name_Entry_prefix = NAME_None;
	FName Project_to_New_Parents_ArrayIterator_3_BlockToRun = NAME_None;
	FName GetAnimationChannel_1_Control = NAME_None;
	FName Format_Name_Entry_name = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_5_1_1_BlockToRun = NAME_None;
	FName Add_Null_Below_Entry_New_Suffix = NAME_None;
	FName LocalVariable__CONSTR_TwoBoneLimb_name_prefix = NAME_None;
	FName Add_Null_Below_Entry_Replace_Suffix = NAME_None;
	FName Format_Name_Entry_side = NAME_None;
	FName LocalVariable__CONSTR_TwoBoneLimb_fk_ik_Switch = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	FName Format_Name_Entry_suffix = NAME_None;
	FName LocalVariable__CONSTR_TwoBoneLimb_Template_Bone_Chain_Name = NAME_None;
	FName Add_Null_Below_Replace_Name = NAME_None;
	FName Format_Name_Concat_4_Concat_4_Result = NAME_None;
	FName Add_Null_Below_Replace_Result = NAME_None;
	FName Add_Null_Below_Concat_Result = NAME_None;
	FName Format_Name_Concat_4_Concat_4_1_Result = NAME_None;
	FName Control_Stack_at_Position_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName GetAnimationChannel_4_Control = NAME_None;
	FName FWD_Basic_Twist_Rig_For_Each_BlockToRun = NAME_None;
	FName CONNECT_Arm_RigVMFunction_ControlFlowBranch_3_BlockToRun = NAME_None;
	FName FindClosestBone_Branch_BlockToRun = NAME_None;
	FName RigVMModel_Deprecated___Create_Sockets_Concat_1_1_A = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_Result = NAME_None;
	FName CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	FName GetAnimationChannel_5_Control = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_2_A = NAME_None;
	FName CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_2_Result = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_3_Concat_3_A = NAME_None;
	FName CONSTR_TwoBoneLimb_Format_Name_2_Result = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_3_Concat_3_1_Result = NAME_None;
	FName CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun = NAME_None;
	FName CONSTR_TwoBoneLimb_Concat_3_Concat_3_Result = NAME_None;
	double ConstructionGraph___CollapseNode_Divide_A = 0.0;
	double RigVMModel_Deprecated___CollapseNode_Multiply_Result = 0.0;
	double Get_Side_Metadata_Greater_1_2_A = 0.0;
	double RigVMModel_Deprecated___CollapseNode_Divide_Result = 0.0;
	double RigVMModel_Deprecated___CollapseNode_Multiply_B = 0.0;
	double ConstructionGraph___CollapseNode_Multiply_B = 0.0;
	double Axis_to_Bool_Greater_1_A = 0.0;
	double Is_Right_Side_v2_Greater_2_1_A = 0.0;
	double ConstructionGraph___CollapseNode_Multiply_A = 0.0;
	double Color_Module_Controls_Greater_2_A = 0.0;
	double Get_Side_Metadata_Greater_2_2_A = 0.0;
	double Scale_Module_Controls_Entry_Local_Scale = 0.0;
	double RigVMModel_Deprecated___CollapseNode_Divide_A = 0.0;
	double Is_Right_Side_v2_Greater_1_1_A = 0.0;
	double FWD_TwoBoneLimb_Multiply_2_Result = 0.0;
	double Scale_Module_Controls_Entry_Global_Scale = 0.0;
	double Color_Module_Controls_Greater_1_A = 0.0;
	double ConstructionGraph___CollapseNode_Divide_Result = 0.0;
	double Is_Right_Side_v2_Greater_1_A = 0.0;
	double Is_Right_Side_v2_Greater_A = 0.0;
	double Color_Module_Controls_Greater_A = 0.0;
	double Axis_to_Bool_Greater_2_A = 0.0;
	double FWD_TwoBoneLimb_Entry_Mirror_Threshold = 0.0;
	double Is_Right_Side_v2_Greater_2_2_A = 0.0;
	double ConstructionGraph___CollapseNode_Multiply_Result = 0.0;
	double FWD_TwoBoneLimb_Entry_Softness = 0.0;
	double FWD_TwoBoneLimb_Softness = 0.0;
	double Axis_to_Bool_Greater_A = 0.0;
	double RigVMModel_Deprecated___CollapseNode_Multiply_A = 0.0;
	double Is_Right_Side_v2_Greater_2_A = 0.0;
	double Is_Right_Side_v2_Less_2_1_1_1_1_2_A = 0.0;
	double Is_Right_Side_v2_Less_2_1_1_1_1_1_A = 0.0;
	double Is_Right_Side_v2_Less_2_1_1_1_1_A = 0.0;
	double RigVMModel_Deprecated___FWD_TwoBoneLimb_Softness = 0.0;
	double Is_Right_Side_v2_Less_A = 0.0;
	double FWD_TwoBoneLimb_Multiply_2_A = 0.0;
	double CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Global_Scale = 0.0;
	double CONSTR_Basic_Twist_Rig_Divide_B = 0.0;
	double Get_Side_Metadata_Greater_4_A = 0.0;
	double CONSTR_Basic_Twist_Rig_Divide_Result = 0.0;
	double CONSTR_Basic_Twist_Rig_Divide_1_Result = 0.0;
	double CONSTR_Basic_Twist_Rig_Divide_A = 0.0;
	double CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Local_Scale = 0.0;
	double CONSTR_Basic_Twist_Rig_Divide_1_A = 0.0;
	double CONSTR_Basic_Twist_Rig_Divide_1_B = 0.0;
	int32 Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_2_Index = 0;
	float ColorizeControls_MathFloatMul_Result = 0.f;
	int32 Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_2_Count = 0;
	int32 CONSTR_TwoBoneLimb_For_Each_1_Index = 0;
	int32 CONSTR_TwoBoneLimb_For_Each_1_Count = 0;
	int32 CONSTR_TwoBoneLimb_For_Each_1_1_Index = 0;
	float CONSTR_TwoBoneLimb_Entry_PV_Offset_Factor = 0.f;
	int32 Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
	float CONSTR_TwoBoneLimb_For_Each_1_Ratio = 0.f;
	float LocalVariable__ColorizeControls_isNegative = 0.f;
	float LocalVariable__ColorizeControls_position = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_If_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_Result = 0.f;
	float FWD_TwoBoneLimb_If_1_Result = 0.f;
	float Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	int32 Scale_Module_Controls_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	float CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value = 0.f;
	float Is_Right_Side_v2_Dot___1_1_1_Result = 0.f;
	float ColorizeControls_ArrayIterator_Ratio = 0.f;
	int32 CONSTR_TwoBoneLimb_For_Each_1_1_Count = 0;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_4_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatAdd_Result = 0.f;
	int32 ColorizeControls_ArrayIterator_Count = 0;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_3_1_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_1_Result = 0.f;
	float Is_Right_Side_v2_Dot___1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_2_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_1_1_1_Result = 0.f;
	float FWD_TwoBoneLimb_If_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_3_1_Result = 0.f;
	int32 ColorizeControls_ArrayIterator_Index = 0;
	float CONSTR_TwoBoneLimb_For_Each_1_1_Ratio = 0.f;
	float Is_Right_Side_v2_Dot___1_1_1_1_Result = 0.f;
	float Set_Closest_Bone_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio = 0.f;
	int32 CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index = 0;
	float Is_Right_Side_v2_Cast_2_1_1_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_1_1_1_1_1_Result = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Index = 0;
	float Is_Right_Side_v2_Cast_3_1_1_1_Result = 0.f;
	int32 Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Index = 0;
	int32 Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Count = 0;
	float Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_ArrayIterator_4_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Count = 0;
	float Is_Right_Side_v2_Dot___Result = 0.f;
	float Is_Right_Side_v2_Cast_2_Result = 0.f;
	float Is_Right_Side_v2_Cast_1_Result = 0.f;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Ratio = 0.f;
	float Is_Right_Side_v2_Cast_Result = 0.f;
	float Is_Right_Side_v2_Dot___1_1_1_1_1_2_Result = 0.f;
	int32 CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Count = 0;
	float Is_Right_Side_v2_Cast_2_1_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_1_1_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_2_1_1_1_1_1_2_Result = 0.f;
	float Is_Right_Side_v2_Cast_1_1_1_1_1_1_2_Result = 0.f;
	float Is_Right_Side_v2_Cast_3_1_1_1_1_2_Result = 0.f;
	float Is_Right_Side_v2_Cast_2_1_1_1_1_1_Result = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Index = 0;
	float Is_Right_Side_v2_Dot___1_1_1_1_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_2_1_1_1_1_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_1_1_1_1_1_1_1_Result = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Count = 0;
	float Is_Right_Side_v2_Cast_3_1_1_1_1_1_Result = 0.f;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Ratio = 0.f;
	float Is_Right_Side_v2_Dot___1_1_1_1_1_Result = 0.f;
	float CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Ratio = 0.f;
	float Is_Right_Side_v2_Cast_1_1_1_1_1_1_Result = 0.f;
	float Is_Right_Side_v2_Cast_3_1_1_1_1_Result = 0.f;
	int32 CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_Index = 0;
	int32 CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_Count = 0;
	float CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio = 0.f;
	int32 Create_Bone_Chain_Add_1_Result = 0;
	int32 Create_Bone_Chain_Subtract_1_1_1_Result = 0;
	float Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio = 0.f;
	int32 Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Count = 0;
	int32 Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_2_Index = 0;
	int32 Create_Bone_Chain_Add_Index = 0;
	float Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	int32 Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	int32 Create_Bone_Chain_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Index = 0;
	float Create_Bone_Chain_Entry_Debug_Scale = 0.f;
	float Create_Bone_Chain_Entry_Debug_Thickness = 0.f;
	int32 CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Index = 0;
	int32 CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Count = 0;
	float CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Ratio = 0.f;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Ratio = 0.f;
	float Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Ratio = 0.f;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count = 0;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
	int32 Orient_Bones_Add_Result = 0;
	int32 FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	float FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	int32 Orient_Bones_Subtract_Result = 0;
	float Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio = 0.f;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Count = 0;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_1_Index = 0;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetNum_Num = 0;
	float FWD_TwoBoneLimb_If_False = 0.f;
	float FWD_TwoBoneLimb_If_Result = 0.f;
	float Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	int32 CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Index = 0;
	int32 CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Count = 0;
	float CONNECT_Arm_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Ratio = 0.f;
	int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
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
	float Debug_Item_Entry_Scale = 0.f;
	float Debug_Item_Entry_Thickness = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result = 0.f;
	float FWD_TwoBoneLimb_Softness_MathFloatMax_Result = 0.f;
	float INV_TwoBoneLimb_For_Each_Ratio = 0.f;
	int32 INV_TwoBoneLimb_For_Each_Count = 0;
	int32 INV_TwoBoneLimb_For_Each_Index = 0;
	int32 FWD_Basic_Twist_Rig_Num_Num = 0;
	float INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio = 0.f;
	int32 INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Count = 0;
	int32 INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Index = 0;
	float FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Value = 0.f;
	int32 FWD_Basic_Twist_Rig_For_Each_Index = 0;
	int32 FWD_Basic_Twist_Rig_For_Each_Count = 0;
	float FWD_Basic_Twist_Rig_For_Each_Ratio = 0.f;
	float INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	int32 INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	int32 INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
	float FWD_TwoBoneLimb_Softness_MathFloatMul_4_B = 0.f;
	float RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Ratio = 0.f;
	float FWD_Basic_Twist_Rig_Get_Metadata_3_Value = 0.f;
	float ConstructionGraph___CollapseNode_If_False = 0.f;
	float RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio = 0.f;
	int32 RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Count = 0;
	float ComputePoleVector_MathVectorDot_Result = 0.f;
	int32 ConstructionGraph___Create_Sockets_Find_1_Index = 0;
	float ComputePoleVector_MathFloatDiv_Result = 0.f;
	int32 ConstructionGraph___Create_Sockets_For_Each_1_Count = 0;
	int32 FindClosestBone_ArrayIterator_Count = 0;
	float ComputePoleVector_MathVectorLength_1_Result = 0.f;
	float RigVMModel_Deprecated___CollapseNode_If_False = 0.f;
	float CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_1_Result = 0.f;
	float RigVMModel_Deprecated___GetAnimationChannel_2_Value = 0.f;
	float CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_2_Result = 0.f;
	float CONSTR_Basic_Twist_Rig_For_Each_Ratio = 0.f;
	float Project_to_New_Parents_ArrayIterator_3_Ratio = 0.f;
	int32 FindClosestBone_ArrayIterator_Index = 0;
	float RigVMModel_Deprecated___CollapseNode_Get_Module_Metadata_2_Value = 0.f;
	float ConstructionGraph___CollapseNode_RigVMFunction_MathVectorDistance_Result = 0.f;
	float ConstructionGraph___CollapseNode_If_Result = 0.f;
	int32 ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Index = 0;
	int32 CONSTR_Basic_Twist_Rig_For_Each_Count = 0;
	float CONSTR_Basic_Twist_Rig_Set_Metadata_Value = 0.f;
	float ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio = 0.f;
	float ComputePoleVector_MathVectorLength_Result = 0.f;
	float RigVMModel_Deprecated___CONSTR_TwoBoneLimb_PV_Offset_Factor = 0.f;
	float ComputePoleVector_Entry_OffsetFactor = 0.f;
	int32 CONSTR_Basic_Twist_Rig_Find_Index = 0;
	int32 ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayGetNum_1_Num = 0;
	int32 Project_to_New_Parents_ArrayIterator_3_Index = 0;
	float FWD_Basic_Twist_Rig_Get_Metadata_2_Value = 0.f;
	float IKTwoBone_Entry_Line_Thickness = 0.f;
	float IKTwoBone_Entry_Stretch_Maximum_Ratio = 0.f;
	float ComputePoleVector_MathFloatDiv_1_Result = 0.f;
	float RigVMModel_Deprecated___Create_Sockets_For_Each_1_Ratio = 0.f;
	float CONSTR_Basic_Twist_Rig_Set_Metadata_1_Value = 0.f;
	float ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Value = 0.f;
	int32 RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index = 0;
	int32 ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count = 0;
	float IKTwoBone_Entry_Item_BLength = 0.f;
	int32 Has_Socket_DISPATCH_RigVMDispatch_ArrayGetNum_Num = 0;
	int32 RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Index = 0;
	float LocalVariable__FindClosestBone_closestDistanceSoFar = 0.f;
	float ConstructionGraph___Create_Sockets_For_Each_1_Ratio = 0.f;
	float ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Ratio = 0.f;
	float RigVMModel_Deprecated___CollapseNode_If_Result = 0.f;
	float FindClosestBone_MathVectorDistance_Result = 0.f;
	int32 RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayGetNum_1_Num = 0;
	int32 RigVMModel_Deprecated___Create_Sockets_Find_1_Index = 0;
	float FindClosestBone_ArrayIterator_Ratio = 0.f;
	int32 RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Count = 0;
	float ConstructionGraph___CONSTR_TwoBoneLimb_PV_Offset_Factor = 0.f;
	float GetAnimationChannel_2_Value = 0.f;
	int32 ConstructionGraph___Create_Sockets_For_Each_1_Index = 0;
	int32 Project_to_New_Parents_ArrayIterator_3_Count = 0;
	int32 ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_2_Count = 0;
	int32 ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_ArrayIterator_1_1_Index = 0;
	int32 RigVMModel_Deprecated___Create_Sockets_For_Each_1_Index = 0;
	float RigVMModel_Deprecated___CollapseNode_RigVMFunction_MathVectorDistance_Result = 0.f;
	float IKTwoBone_Entry_Item_ALength = 0.f;
	float ComputePoleVector_MathVectorDot_1_Result = 0.f;
	float CONSTR_Basic_Twist_Rig_RigVMFunction_MathVectorDistance_Result = 0.f;
	float IKTwoBone_Entry_Stretch_Start_Ratio = 0.f;
	int32 CONSTR_Basic_Twist_Rig_For_Each_Index = 0;
	int32 RigVMModel_Deprecated___Create_Sockets_For_Each_1_Count = 0;
	FFilterOptionPerAxis FWD_Basic_Twist_Rig_Entry_Filter;
	FFilterOptionPerAxis FWD_TwoBoneLimb_Entry_PV_Follow_Twist_Lock;
	bool ConstructionGraph___Get_Axis_Get_Module_Metadata_2_1_Found = true;
	bool ConstructionGraph___Get_Axis_RigVMFunction_MathBoolNot_Result = true;
	bool Get_Module_Metadata_3_1_Found = true;
	bool Get_Module_Metadata_3_1_Value = true;
	bool CONSTR_TwoBoneLimb_Entry_FK_IK_Default = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_1_Success = true;
	bool CONNECT_Arm_Connect_to_Module_Metadata_1_Found = true;
	bool GetAnimationChannel_Value = true;
	bool ConstructionGraph___CollapseNode_If_Condition = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_Success = true;
	bool ResolveConnector_7_1_bIsConnected = true;
	bool RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_CoreEquals_1_1_Result = true;
	bool FWD_TwoBoneLimb_Entry_Enable_PV_Follow = true;
	bool CONSTR_TwoBoneLimb_Set_Module_Metadata_Success = true;
	bool CONNECT_Arm_ResolveConnector_3_1_1_1_bIsConnected = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success = true;
	bool DISPATCH_RigDispatch_GetModuleMetadata_Found = true;
	bool CONNECT_Arm_Connect_to_Module_Metadata_Found = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Success = true;
	bool FWD_TwoBoneLimb_Entry_FK_Space = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_6_Success = true;
	bool CONNECT_Arm_Is_Right_Side_v2_Right_Side = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_5_Success = true;
	bool FWD_TwoBoneLimb_Get_Module_Metadata_4_Found = true;
	bool DISPATCH_RigDispatch_GetModuleMetadata_1_Found = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_2_Success = true;
	bool CONNECT_Arm_Get_Module_Metadata_3_Found = true;
	bool CONNECT_Arm_Connect_to_Module_Metadata_1_1_1_2_Found = true;
	bool CONNECT_Arm_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_1_Result = true;
	bool FWD_Basic_Twist_Rig_Get_Metadata_2_Found = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Success = true;
	bool GetAnimationChannel_5_Value = true;
	bool CONNECT_Arm_ResolveConnector_bIsConnected = true;
	bool Get_Side_Metadata_Greater_4_Result = true;
	bool ConstructionGraph___Get_Module_Metadata_3_Found = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_Result = true;
	bool CONNECT_Arm_DISPATCH_RigVMDispatch_CoreEquals_3_1_2_Result = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_4_Result = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_8_bIsConnected = true;
	bool LocalVariable__CONNECT_Arm_is_on_right_side = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Condition = true;
	bool ConstructionGraph___ResolveConnector_3_bIsConnected = true;
	bool ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_Success = true;
	bool CONSTR_Basic_Twist_Rig_Set_Metadata_Success = true;
	bool FWD_Basic_Twist_Rig_ResolveArrayConnector_bIsConnected = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_5_Result = true;
	bool Color_Module_Controls_RigVMFunction_MathBoolOr_1_Result = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_7_bIsConnected = true;
	bool Get_Side_Metadata_Greater_1_2_Result = true;
	bool Get_Side_Metadata_RigVMFunction_MathBoolOr_RigVMFunction_MathBoolOr_Result = true;
	bool Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_CoreEquals_Result = true;
	bool CONSTR_Basic_Twist_Rig_Find_Success = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_4_2_bIsConnected = true;
	bool Get_Side_Metadata_Greater_2_2_Result = true;
	bool FindClosestBone_Entry_Initial = true;
	bool GetAnimationChannel_3_Value = true;
	bool FWD_TwoBoneLimb_Get_Module_Metadata_5_Found = true;
	bool FWD_TwoBoneLimb_Entry_FK_or_IK = true;
	bool CONNECT_Arm_ResolveConnector_3_1_1_2_bIsConnected = true;
	bool CONNECT_Arm_Connect_to_Module_Metadata_1_1_1_1_Found = true;
	bool Get_Side_Metadata_Get_Module_Metadata_4_Found = true;
	bool FWD_TwoBoneLimb_Entry_local = true;
	bool ConstructionGraph___Get_Axis_RigVMFunction_MathBoolOr_1_Result = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_4_1_Value = true;
	bool FWD_TwoBoneLimb_If_1_Condition = true;
	bool RigVMModel_Deprecated___ResolveConnector_3_bIsConnected = true;
	bool ConstructionGraph___Get_Axis_If_2_Condition = true;
	bool RigVMModel_Deprecated___Create_Sockets_Find_1_Success = true;
	bool CONSTR_TwoBoneLimb_Entry_Orient_to_World = true;
	bool Is_Right_Side_v2_Less_1_1_1_Result = true;
	bool Is_Right_Side_v2_Less_1_1_Result = true;
	bool ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Found = true;
	bool Is_Right_Side_v2_Less_2_1_1_1_1_2_Result = true;
	bool FWD_TwoBoneLimb_Entry_Enable_Stretch = true;
	ERigVMTransformSpace CONSTR_TwoBoneLimb_Entry_Offset_Elbow_Bone_Space = (ERigVMTransformSpace)0;
	bool RigVMModel_Deprecated___Create_Sockets_DISPATCH_RigVMDispatch_CoreEquals_2_Result = true;
	bool Is_Right_Side_v2_Greater_1_1_Result = true;
	bool RigVMModel_Deprecated___Create_Sockets_RigVMFunction_MathBoolNot_1_Result = true;
	bool ConstructionGraph___CollapseNode_ResolveConnector_2_bIsConnected = true;
	bool Is_Right_Side_v2_Return_Right_Side = true;
	bool Add_Null_Below_DISPATCH_RigVMDispatch_If_Condition = true;
	bool FWD_TwoBoneLimb_Entry_Debug = true;
	bool FWD_Basic_Twist_Rig_Entry_Active = true;
	bool ConstructionGraph___CollapseNode_ResolveConnector_1_bIsConnected = true;
	bool Connect_to_Module_Metadata_DISPATCH_RigDispatch_GetModuleMetadata_Found = true;
	bool CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition = true;
	bool Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Found = true;
	bool CONSTR_TwoBoneLimb_Is_Right_Side_v2_Right_Side = true;
	bool Get_Side_Metadata_Return_Result = true;
	bool GetAnimationChannel_4_Value = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Found = true;
	bool FWD_TwoBoneLimb_Get_Module_Metadata_3_Found = true;
	bool Set_Closest_Bone_Set_Metadata_1_Success = true;
	bool ConstructionGraph___Get_Module_Metadata_Found = true;
	bool Color_Module_Controls_If_2_Result = true;
	bool ConstructionGraph___Get_Module_Metadata_1_1_Found = true;
	bool Color_Module_Controls_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_1_Result = true;
	bool ConstructionGraph___Get_Module_Metadata_1_Found = true;
	bool Color_Module_Controls_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_Result = true;
	bool ConstructionGraph___Create_Sockets_ResolveConnector_5_bIsConnected = true;
	bool ComputePoleVector_Entry_Draw_Transform = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_4_bIsConnected = true;
	ERigVMTransformSpace ConstructionGraph___If_Result = (ERigVMTransformSpace)0;
	bool ConstructionGraph___RigVMFunction_MathBoolOr_Result = true;
	bool ConstructionGraph___Get_Module_Metadata_4_1_Value = true;
	bool ConstructionGraph___Get_Module_Metadata_4_1_Found = true;
	bool Color_Module_Controls_RigVMFunction_MathBoolOr_2_Result = true;
	bool Color_Module_Controls_Less_2_Result = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_bIsConnected = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_4_1_bIsConnected = true;
	bool ConstructionGraph___Create_Sockets_Get_Module_Metadata_3_1_Found = true;
	bool Color_Module_Controls_Greater_2_Result = true;
	bool ConstructionGraph___Create_Sockets_Find_1_Success = true;
	bool Connect_to_Module_Metadata_DISPATCH_RigVMDispatch_CoreEquals_2_Result = true;
	bool Color_Module_Controls_Less_1_Result = true;
	bool FWD_Basic_Twist_Rig_Get_Metadata_Found = true;
	bool Color_Module_Controls_Greater_1_Result = true;
	bool CONNECT_Arm_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_2_Result = true;
	bool Color_Module_Controls_RigVMFunction_MathBoolOr_Result = true;
	bool Color_Module_Controls_Less_Result = true;
	bool Color_Module_Controls_Greater_Result = true;
	bool Color_Module_Controls_Get_Module_Metadata_4_1_Found = true;
	bool CONNECT_Arm_DISPATCH_RigVMDispatch_CoreEquals_3_1_2_1_Result = true;
	bool CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Found = true;
	bool FWD_TwoBoneLimb_Entry_Enable_Softness = true;
	bool Connect_to_Module_Metadata_Return_Found = true;
	bool ConstructionGraph___Create_Sockets_RigVMFunction_MathBoolAnd_1_Result = true;
	bool ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_CoreEquals_2_Result = true;
	bool If_2_Result = true;
	bool Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Found = true;
	bool Color_Module_Controls_DISPATCH_RigVMDispatch_If_2_Condition = true;
	bool ConstructionGraph___Create_Sockets_RigVMFunction_MathBoolNot_1_Result = true;
	bool ConstructionGraph___Create_Sockets_DISPATCH_RigVMDispatch_CoreEquals_1_1_Result = true;
	bool Axis_to_Bool_Less_1_Result = true;
	bool Color_Module_Controls_DISPATCH_RigVMDispatch_If_1_Condition = true;
	bool Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Found = true;
	bool Color_Module_Controls_DISPATCH_RigVMDispatch_If_Condition = true;
	bool Axis_to_Bool_Greater_1_Result = true;
	bool Color_Module_Controls_RigVMFunction_MathBoolNot_Result = true;
	bool Color_Module_Controls_Entry_Override = true;
	bool Axis_to_Bool_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_1_Result = true;
	bool Get_Module_Metadata_1_Found = true;
	ERigMetaDataNameSpace Connect_to_Module_Metadata_Entry_Module_Metadata_NameSpace = (ERigMetaDataNameSpace)0;
	bool CONNECT_Arm_Connect_to_Module_Metadata_1_1_1_Found = true;
	bool Axis_to_Bool_RigVMFunction_MathBoolOr_3_RigVMFunction_MathBoolOr_3_Result = true;
	bool Axis_to_Bool_Less_2_Result = true;
	bool ConstructionGraph___Create_Sockets_Has_Socket_1_Result = true;
	bool Axis_to_Bool_Greater_2_Result = true;
	bool Axis_to_Bool_Less_Result = true;
	bool Axis_to_Bool_Greater_Result = true;
	bool If_2_Condition = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Found = true;
	bool LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side = true;
	bool Axis_to_Bool_Return_Is_Negative = true;
	bool Axis_to_Bool_Return_Z = true;
	bool ResolveConnector_7_1_1_bIsConnected = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_bIsConnected = true;
	bool FindClosestBone_MathFloatLessEqual_Result = true;
	bool CONSTR_Basic_Twist_Rig_ResolveArrayConnector_bIsConnected = true;
	bool Debug_Item_Entry_Active = true;
	bool Axis_to_Bool_Return_Y = true;
	bool If_3_Result = true;
	bool RigVMModel_Deprecated___CollapseNode_Get_Module_Metadata_2_Found = true;
	bool If_3_Condition = true;
	bool CONSTR_Basic_Twist_Rig_Set_Metadata_1_Success = true;
	bool RigVMModel_Deprecated___CollapseNode_If_Condition = true;
	bool Axis_to_Bool_Return_X = true;
	bool GetAnimationChannel_1_Value = true;
	bool FWD_TwoBoneLimb_Entry_Keep_Aligned = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_2_bIsConnected = true;
	bool CONNECT_Arm_Connect_to_Module_Metadata_2_1_Found = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Found = true;
	bool RigVMModel_Deprecated___CollapseNode_ResolveConnector_2_bIsConnected = true;
	bool FWD_TwoBoneLimb_Entry_Auto_Determine_Axis = true;
	bool ColorizeControls_MathBoolOr_Result = true;
	bool CONSTR_TwoBoneLimb_Entry_Enable_PV_Follow = true;
	bool CONSTR_Basic_Twist_Rig_Set_Metadata_2_Success = true;
	bool IKTwoBone_Entry_debug = true;
	bool ColorizeControls_MathFloatEquals_Result = true;
	bool CONSTR_TwoBoneLimb_Entry_Enable_Softness = true;
	bool RigVMModel_Deprecated___CollapseNode_ResolveConnector_1_bIsConnected = true;
	bool ColorizeControls_MathFloatIsNearlyZero_Result = true;
	bool CONSTR_TwoBoneLimb_Entry_Enable_Keep_Aligned = true;
	bool CONSTR_TwoBoneLimb_ResolveConnector_1_bIsConnected = true;
	bool CONNECT_Arm_ResolveConnector_3_1_1_2_1_bIsConnected = true;
	bool ColorizeControls_MathFloatLess_Result = true;
	bool CONSTR_TwoBoneLimb_Entry_Local_Default = true;
	bool ColorizeControls_MathFloatGreater_Result = true;
	bool ConstructionGraph___Get_Axis_RigVMFunction_MathBoolOr_2_Result = true;
	bool CONSTR_Basic_Twist_Rig_Set_Metadata_3_Success = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_3_Found = true;
	ERigVMTransformSpace RigVMModel_Deprecated___If_Result = (ERigVMTransformSpace)0;
	bool RigVMModel_Deprecated___RigVMFunction_MathBoolOr_Result = true;
	bool FWD_TwoBoneLimb_Get_Side_Metadata_Result = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_4_1_Found = true;
	bool ConstructionGraph___Get_Axis_RigVMFunction_MathBoolNot_1_Result = true;
	bool FWD_TwoBoneLimb_If_1_1_Condition = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition = true;
	bool RigVMModel_Deprecated___DISPATCH_RigDispatch_SetModuleMetadata_Success = true;
	bool RigVMModel_Deprecated___Create_Sockets_Get_Module_Metadata_3_1_Found = true;
	bool Is_Right_Side_v2_Greater_2_2_Result = true;
	bool ColorizeControls_Entry_Negative = true;
	bool Is_Right_Side_v2_Greater_2_1_Result = true;
	bool Is_Right_Side_v2_Greater_2_Result = true;
	bool RigVMModel_Deprecated___Create_Sockets_ResolveConnector_4_1_bIsConnected = true;
	bool ConstructionGraph___Get_Axis_Get_Module_Metadata_2_Found = true;
	bool CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_Override = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_Found = true;
	bool Is_Right_Side_v2_Less_1_Result = true;
	bool Is_Right_Side_v2_Less_Result = true;
	bool ColorizeControls_Entry_Z_Plane = true;
	bool Project_to_New_Parents_Entry_Propagate_to_Children = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_1_1_Found = true;
	bool ColorizeControls_Entry_Y_Plane = true;
	bool Is_Right_Side_v2_Less_2_1_1_1_1_1_Result = true;
	bool RigVMModel_Deprecated___Create_Sockets_RigVMFunction_MathBoolAnd_1_Result = true;
	bool ConstructionGraph___Get_Axis_If_1_Condition = true;
	bool Has_Socket_Return_Result = true;
	bool Is_Right_Side_v2_Less_2_1_1_1_1_Result = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_1_Found = true;
	bool ColorizeControls_Entry_X_Plane = true;
	bool CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = true;
	bool Is_Right_Side_v2_Greater_1_Result = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Found = true;
	bool Is_Right_Side_v2_Greater_Result = true;
	bool CONNECT_Arm_Connect_to_Module_Metadata_2_Found = true;
	bool RigVMModel_Deprecated___Create_Sockets_ResolveConnector_5_bIsConnected = true;
	bool CONNECT_Arm_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_2_1_Result = true;
	bool Add_Null_Below_Entry_Use_Transform = true;
	bool Create_Bone_Chain_DISPATCH_RigVMDispatch_If_2_1_1_Condition = true;
	bool CONNECT_Arm_DISPATCH_RigVMDispatch_CoreEquals_3_1_1_Result = true;
	bool FWD_Basic_Twist_Rig_Get_Metadata_1_Found = true;
	bool FWD_TwoBoneLimb_Entry_Attach_Skeleton = true;
	bool FWD_Basic_Twist_Rig_Greater_Result = true;
	bool Create_Bone_Chain_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_Result = true;
	bool Create_Bone_Chain_DISPATCH_RigVMDispatch_If_Condition = true;
	bool RigVMModel_Deprecated___Create_Sockets_Has_Socket_1_Result = true;
	bool Create_Bone_Chain_EndsWith_Result = true;
	bool FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found = true;
	bool Create_Bone_Chain_Entry_Enable_Orient_Bones = true;
	EControlRigVectorKind Create_Bone_Chain_Entry_Kind = (EControlRigVectorKind)0;
	bool Create_Bone_Chain_Entry_Debug = true;
	bool FWD_Basic_Twist_Rig_Get_Metadata_3_Found = true;
	bool LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side = true;
	bool ComputePoleVector_Entry_Initial = true;
	bool Orient_Bones_DISPATCH_RigDispatch_GetMetadata_Found = true;
	bool Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_Result = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_3_1_Found = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_3_1_Value = true;
	bool FWD_TwoBoneLimb_If_Condition = true;
	bool RigVMModel_Deprecated___GetAnimationChannel_Value = true;
	bool Orient_Bones_DISPATCH_RigVMDispatch_If_Condition = true;
	bool RigVMModel_Deprecated___ResolveConnector_7_1_bIsConnected = true;
	bool Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_Result = true;
	bool Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Success = true;
	bool RigVMModel_Deprecated___DISPATCH_RigDispatch_GetModuleMetadata_Found = true;
	EControlRigVectorKind Orient_Bones_Entry_Kind = (EControlRigVectorKind)0;
	bool Orient_Bones_Entry_Debug = true;
	bool FWD_TwoBoneLimb_Softness_MathFloatGreater_Result = true;
	bool RigVMModel_Deprecated___DISPATCH_RigDispatch_GetModuleMetadata_1_Found = true;
	ERigVMTransformSpace Offset_Initial_Transform_Entry_Space = (ERigVMTransformSpace)0;
	bool Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Success = true;
	bool Control_Stack_at_Item_If_Condition = true;
	bool RigVMModel_Deprecated___GetAnimationChannel_5_Value = true;
	bool Control_Stack_at_Item_DISPATCH_RigDispatch_CoreNotEquals_Result = true;
	bool FWD_TwoBoneLimb_Softness_MathFloatGreater_1_Result = true;
	bool Control_Stack_at_Item_Entry_Tag_Controls = true;
	bool Control_Stack_at_Item_Entry_Orient_to_World = true;
	bool Control_Stack_at_Item_Entry_Zero_Controls = true;
	bool ConstructionGraph___Create_Sockets_ResolveConnector_4_1_bIsConnected = true;
	bool FWD_TwoBoneLimb_Softness_MathBoolAnd_Result = true;
	bool Control_Stack_at_Item_Entry_Add_Secondary_Control = true;
	bool Control_Stack_at_Item_Entry_Add_Bottom_Null = true;
	bool Control_Stack_at_Item_Entry_Add_Null = true;
	bool FWD_TwoBoneLimb_Softness_If_Condition = true;
	bool Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Success = true;
	bool RigVMModel_Deprecated___GetAnimationChannel_3_Value = true;
	bool Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Success = true;
	bool Control_Stack_at_Position_If_1_Condition = true;
	bool Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Success = true;
	bool Control_Stack_at_Position_Entry_Tag_Controls = true;
	bool Control_Stack_at_Position_Entry_Orient_to_World = true;
	bool RigVMModel_Deprecated___GetAnimationChannel_4_Value = true;
	bool Control_Stack_at_Position_Entry_Zero_Controls = true;
	bool Control_Stack_at_Position_Entry_Add_Secondary_Control = true;
	bool Control_Stack_at_Position_Entry_Add_Bottom_Null = true;
	bool Control_Stack_at_Position_Entry_Add_Null = true;
	bool INV_TwoBoneLimb_Get_Metadata_1_Found = true;
	bool RigVMModel_Deprecated___If_2_Result = true;
	bool RigVMModel_Deprecated___Get_Module_Metadata_2_Found = true;
	bool IKTwoBone_Entry_Enable_Stretch = true;
	bool RigVMModel_Deprecated___If_2_Condition = true;
	bool INV_TwoBoneLimb_ResolveConnector_2_bIsConnected = true;
	bool RigVMModel_Deprecated___ResolveConnector_7_1_1_bIsConnected = true;
	bool RigVMModel_Deprecated___If_3_Result = true;
	bool RigVMModel_Deprecated___If_3_Condition = true;
	bool RigVMModel_Deprecated___GetAnimationChannel_1_Value = true;
	bool INV_TwoBoneLimb_ResolveConnector_1_bIsConnected = true;
	bool INV_TwoBoneLimb_ResolveConnector_bIsConnected = true;
	bool INV_TwoBoneLimb_Get_Metadata_Found = true;
	bool INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found = true;
	bool INV_TwoBoneLimb_Get_Module_Metadata_Found = true;
	// Extracted callable work memory for ComputePoleVector_49e17481_9c615a06 (callsite at instruction 64).
	FRigUnit_ComputePoleVector_49e17481_9c615a06_Work ComputePoleVector_49e17481_9c615a06_Work_64;
	// Extracted callable work memory for Get_Side_Metadata_9c46a1d5_1d1c929f (callsite at instruction 144).
	FRigUnit_Get_Side_Metadata_9c46a1d5_1d1c929f_Work Get_Side_Metadata_9c46a1d5_1d1c929f_Work_144;
	// Extracted callable work memory for IKTwoBone_d0b1c39d_3fbea959 (callsite at instruction 172).
	FRigUnit_IKTwoBone_d0b1c39d_3fbea959_Work IKTwoBone_d0b1c39d_3fbea959_Work_172;
	// Extracted callable work memory for Project_to_New_Parents_bc5c9122_0f5bffa2 (callsite at instruction 173).
	FRigUnit_Project_to_New_Parents_bc5c9122_0f5bffa2_Work Project_to_New_Parents_bc5c9122_0f5bffa2_Work_173;
	// Extracted callable work memory for Match_2_Bones_IK_onto_FK_a36e141c_754eca20 (callsite at instruction 227).
	FRigUnit_Match_2_Bones_IK_onto_FK_a36e141c_754eca20_Work Match_2_Bones_IK_onto_FK_a36e141c_754eca20_Work_227;
	// Extracted callable work memory for FindClosestBone_b2163490_86dab4e6 (callsite at instruction 246).
	FRigUnit_FindClosestBone_b2163490_86dab4e6_Work FindClosestBone_b2163490_86dab4e6_Work_246;
	// Extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 287).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_287;
	// Extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 409).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_409;
	// Extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 416).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_416;
	// Extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 419).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_419;
	// Extracted callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 422).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_422;
	// Extracted callable work memory for Add_Null_Above_04af4da2_bbcd5bb5 (callsite at instruction 484).
	FRigUnit_Add_Null_Above_04af4da2_bbcd5bb5_Work Add_Null_Above_04af4da2_bbcd5bb5_Work_484;
	// Extracted callable work memory for Control_Stack_at_Position_c073e5b5_d7bcefe2 (callsite at instruction 524).
	FRigUnit_Control_Stack_at_Position_c073e5b5_d7bcefe2_Work Control_Stack_at_Position_c073e5b5_d7bcefe2_Work_524;
	// Extracted callable work memory for Orient_Bones_38a0dbcb_d70e04fd (callsite at instruction 642).
	FRigUnit_Orient_Bones_38a0dbcb_d70e04fd_Work Orient_Bones_38a0dbcb_d70e04fd_Work_642;
	// Extracted callable work memory for ColorizeControls_72aa1e0e_9479917d (callsite at instruction 975).
	FRigUnit_ColorizeControls_72aa1e0e_9479917d_Work ColorizeControls_72aa1e0e_9479917d_Work_975;
	// Extracted callable work memory for FindClosestBone_b2163490_86dab4e6 (callsite at instruction 982).
	FRigUnit_FindClosestBone_b2163490_86dab4e6_Work FindClosestBone_b2163490_86dab4e6_Work_982;
	// Extracted callable work memory for Is_Right_Side_v2_0e9c63e3_ce5c9b65 (callsite at instruction 1014).
	FRigUnit_Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work_1014;
	// Extracted callable work memory for Create_Bone_Chain_f5195166_52799948 (callsite at instruction 1033).
	FRigUnit_Create_Bone_Chain_f5195166_52799948_Work Create_Bone_Chain_f5195166_52799948_Work_1033;
	// Extracted callable work memory for Orient_Bones_38a0dbcb_d70e04fd (callsite at instruction 1040).
	FRigUnit_Orient_Bones_38a0dbcb_d70e04fd_Work Orient_Bones_38a0dbcb_d70e04fd_Work_1040;
	// Extracted callable work memory for Create_Bone_Chain_f5195166_52799948 (callsite at instruction 1048).
	FRigUnit_Create_Bone_Chain_f5195166_52799948_Work Create_Bone_Chain_f5195166_52799948_Work_1048;
	// Extracted callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 1054).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1054;
	// Extracted callable work memory for Add_Null_Below_e1ea8967_1ad505cf (callsite at instruction 1058).
	FRigUnit_Add_Null_Below_e1ea8967_1ad505cf_Work Add_Null_Below_e1ea8967_1ad505cf_Work_1058;
	// Extracted callable work memory for Add_Null_Below_e1ea8967_1ad505cf (callsite at instruction 1061).
	FRigUnit_Add_Null_Below_e1ea8967_1ad505cf_Work Add_Null_Below_e1ea8967_1ad505cf_Work_1061;
	// Extracted callable work memory for Format_Name_5ad5388a_eb64c81f (callsite at instruction 1068).
	FRigUnit_Format_Name_5ad5388a_eb64c81f_Work Format_Name_5ad5388a_eb64c81f_Work_1068;
	// Extracted callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 1069).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1069;
	// Extracted callable work memory for Offset_Initial_Transform_cb526a58_6df20973 (callsite at instruction 1083).
	FRigUnit_Offset_Initial_Transform_cb526a58_6df20973_Work Offset_Initial_Transform_cb526a58_6df20973_Work_1083;
	// Extracted callable work memory for Format_Name_5ad5388a_eb64c81f (callsite at instruction 1085).
	FRigUnit_Format_Name_5ad5388a_eb64c81f_Work Format_Name_5ad5388a_eb64c81f_Work_1085;
	// Extracted callable work memory for ComputePoleVector_49e17481_9c615a06 (callsite at instruction 1111).
	FRigUnit_ComputePoleVector_49e17481_9c615a06_Work ComputePoleVector_49e17481_9c615a06_Work_1111;
	// Extracted callable work memory for Format_Name_5ad5388a_eb64c81f (callsite at instruction 1112).
	FRigUnit_Format_Name_5ad5388a_eb64c81f_Work Format_Name_5ad5388a_eb64c81f_Work_1112;
	// Extracted callable work memory for Control_Stack_at_Position_c073e5b5_d7bcefe2 (callsite at instruction 1113).
	FRigUnit_Control_Stack_at_Position_c073e5b5_d7bcefe2_Work Control_Stack_at_Position_c073e5b5_d7bcefe2_Work_1113;
	// Extracted callable work memory for Offset_Initial_Transform_cb526a58_6df20973 (callsite at instruction 1117).
	FRigUnit_Offset_Initial_Transform_cb526a58_6df20973_Work Offset_Initial_Transform_cb526a58_6df20973_Work_1117;
	// Extracted callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 1139).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1139;
	// Extracted callable work memory for Set_Closest_Bone_60f35dc5_b3fa8be8 (callsite at instruction 1181).
	FRigUnit_Set_Closest_Bone_60f35dc5_b3fa8be8_Work Set_Closest_Bone_60f35dc5_b3fa8be8_Work_1181;
	// Extracted callable work memory for Scale_Module_Controls_08834c22_8d4cb142 (callsite at instruction 1186).
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142_Work Scale_Module_Controls_08834c22_8d4cb142_Work_1186;
	// Extracted callable work memory for Color_Module_Controls_d3c16e96_6ff05409 (callsite at instruction 1203).
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409_Work Color_Module_Controls_d3c16e96_6ff05409_Work_1203;
	// Extracted callable work memory for Format_Name_5ad5388a_eb64c81f (callsite at instruction 1208).
	FRigUnit_Format_Name_5ad5388a_eb64c81f_Work Format_Name_5ad5388a_eb64c81f_Work_1208;
	// Extracted callable work memory for Is_Right_Side_v2_0e9c63e3_ce5c9b65 (callsite at instruction 1250).
	FRigUnit_Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work_1250;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1253).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1253;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1254).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1254;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1255).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1255;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1256).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1256;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1260).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1260;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1294).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1294;
	// Extracted callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1329).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1329;
	// Extracted callable work memory for Debug_Item_9b237be2_8b4c28f1 (callsite at instruction 1407).
	FRigUnit_Debug_Item_9b237be2_8b4c28f1_Work Debug_Item_9b237be2_8b4c28f1_Work_1407;
	// Extracted callable work memory for FindClosestBone_b2163490_86dab4e6 (callsite at instruction 1420).
	FRigUnit_FindClosestBone_b2163490_86dab4e6_Work FindClosestBone_b2163490_86dab4e6_Work_1420;
	// Extracted callable work memory for FindClosestBone_b2163490_86dab4e6 (callsite at instruction 1424).
	FRigUnit_FindClosestBone_b2163490_86dab4e6_Work FindClosestBone_b2163490_86dab4e6_Work_1424;
	// Extracted callable work memory for FWD_TwoBoneLimb_57e15b20_01b53ba8 (callsite at instruction 1505).
	FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work FWD_TwoBoneLimb_57e15b20_01b53ba8_Work_1505;
	// Extracted callable work memory for FWD_Basic_Twist_Rig_2456f8d3_6a031c88 (callsite at instruction 1506).
	FRigUnit_FWD_Basic_Twist_Rig_2456f8d3_6a031c88_Work FWD_Basic_Twist_Rig_2456f8d3_6a031c88_Work_1506;
	// Extracted callable work memory for CONSTR_TwoBoneLimb_4184e0d0_bcd20022 (callsite at instruction 1563).
	FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Work CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Work_1563;
	// Extracted callable work memory for CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976 (callsite at instruction 1564).
	FRigUnit_CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976_Work CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976_Work_1564;
	// Extracted callable work memory for Has_Socket_75b7137b_0d5902ab (callsite at instruction 1618).
	FRigUnit_Has_Socket_75b7137b_0d5902ab_Work Has_Socket_75b7137b_0d5902ab_Work_1618;
	// Extracted callable work memory for CONNECT_Arm_de053be8_923e81ce (callsite at instruction 1632).
	FRigUnit_CONNECT_Arm_de053be8_923e81ce_Work CONNECT_Arm_de053be8_923e81ce_Work_1632;
	// Extracted callable work memory for INV_TwoBoneLimb_615bd560_3daed3dd (callsite at instruction 1635).
	FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_Work INV_TwoBoneLimb_615bd560_3daed3dd_Work_1635;
	// Extracted callable work memory for CONSTR_TwoBoneLimb_4184e0d0_bcd20022 (callsite at instruction 1673).
	FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Work CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Work_1673;
	// Extracted callable work memory for CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976 (callsite at instruction 1674).
	FRigUnit_CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976_Work CONSTR_Basic_Twist_Rig_23ab322f_0f4b0976_Work_1674;
	// Extracted callable work memory for Has_Socket_75b7137b_0d5902ab (callsite at instruction 1728).
	FRigUnit_Has_Socket_75b7137b_0d5902ab_Work Has_Socket_75b7137b_0d5902ab_Work_1728;
	// Extracted callable work memory for FWD_TwoBoneLimb_57e15b20_01b53ba8 (callsite at instruction 1788).
	FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work FWD_TwoBoneLimb_57e15b20_01b53ba8_Work_1788;
	// Extracted callable work memory for FWD_Basic_Twist_Rig_2456f8d3_6a031c88 (callsite at instruction 1789).
	FRigUnit_FWD_Basic_Twist_Rig_2456f8d3_6a031c88_Work FWD_Basic_Twist_Rig_2456f8d3_6a031c88_Work_1789;

	virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

USTRUCT()
struct FArmVM_DispatchProperties
{
	GENERATED_BODY()
 
	FArmVM_DispatchProperties() = default;
 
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

USTRUCT()
struct FArmVM_LazyProperties
{
	GENERATED_BODY()
 
	FArmVM_LazyProperties() = default;
 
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

UCLASS()
class UArmVM final : public URigVMNativized
{
	GENERATED_BODY()
public:

	typedef FArmVM_LiteralMemory FLiteral;
	typedef FArmVM_WorkMemory FWork;
	typedef FArmVM_DispatchProperties FDispatchProperties;
	typedef FArmVM_LazyProperties FLazyProperties;

	UE_API UArmVM();
	UE_API virtual ~UArmVM() override;
 
	virtual uint32 GetVMHash() const override { return 3252322638; }

	UE_API virtual bool AreUserDefinedTypeLayoutsValid() const override;
	UE_API virtual const TArray<FName>& GetEntryNames() const override;
 	UE_API virtual void SetExternalVariablesInstanceData(FRigVMExtendedExecuteContext& InExecuteContext, const TArray<FRigVMExternalVariable>& InExternalVariables, bool bAllowNullMemory = false) override;
 	UE_API virtual bool InitializeInstance(FRigVMExtendedExecuteContext& InExecuteContext, bool bCopyMemory = true) override;
	UE_API virtual ERigVMExecuteResult ExecuteVM(FRigVMExtendedExecuteContext& InExecuteContext, const FName& InEntryName) override;

protected:
	class FVariables : public FRigVMNativizedVMVariables
	{
	public:
		FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized* Module_Settings = nullptr;
		FRigUnit_HierarchyAddControlTransform_Settings* IK_Shape_Settings = nullptr;
		FRigUnit_HierarchyAddControlTransform_Settings* PV_Shape_Settings = nullptr;
		FRigUnit_HierarchyAddControlTransform_Settings* FK_Shape_Settings = nullptr;
		FTransform* Offset_IK_Ctrl = nullptr;
		FTransform* Offset_PV_Control = nullptr;
		FVector* Elbow_Bone_Offset = nullptr;
		float* Pole_Vector_Position = nullptr;
		bool* Auto_Determine_Axis = nullptr;
		bool* Use_Custom_Axis = nullptr;
		bool* Elbow_Bone_Offset_Global_Space = nullptr;
		bool* Orient_IK_to_World = nullptr;
		bool* FK_IK_Default = nullptr;
		bool* Local_Default = nullptr;
		bool* Enable_Keep_Aligned = nullptr;
		bool* Enable_PV_Follow = nullptr;
		bool* Enable_Softness = nullptr;
		FRigElementKey* pv_control = nullptr;
		FRigElementKey* foot_control = nullptr;
		FRigElementKey* follow_null = nullptr;
		TArray<FRigElementKey>* Finger_Leaf_Bones = nullptr;
		FRigElementKey* Shoulder_Bone = nullptr;
		FRigElementKey* Hand_Bone = nullptr;
		FRigElementKey* Elbow_Bone = nullptr;
		FName* prefix = nullptr;
		TArray<FRigElementKey>* Array = nullptr;
		FName* Side = nullptr;
		bool* Auto_Shoulder___Experiment = nullptr;
		TArray<FRigElementKey>* Template_Bones = nullptr;
		FFilterOptionPerAxis* Twist_Bone_Axis = nullptr;
		bool* Is_Right_Side = nullptr;
		bool* Debug_Twist_Rigs = nullptr;
		FVector* FinalPrimaryAxis = nullptr;
		FVector* FinalSecondaryAxis = nullptr;
		TArray<FRigElementKey>* Auto_Shoulder_Bones = nullptr;
		FVector* Shoulder_IK_PV_Pos = nullptr;
		FRigElementKey* Shoulder_Control = nullptr;
		FRigElementKey* Clavicle_Control = nullptr;
	};

	struct FContext : FRigVMNativizedContext
	{
		FContext(FRigVMExtendedExecuteContext& InExecuteContext, FControlRigExecuteContext& InPublicContext)
		: FRigVMNativizedContext(InExecuteContext, InPublicContext)
		, PublicContext(InPublicContext)
		{
		}

		FControlRigExecuteContext& PublicContext;
		const FLiteral* Literal = nullptr;
		FWork* Work = nullptr;
		FVariables* Variables = nullptr;
	};
 
	struct FVariableInfo
	{
		static inline FLazyName Module_Settings_Name = FLazyName(TEXT("Module Settings"));
		static inline FLazyName Module_Settings_Type = FLazyName(TEXT("FUserDefinedStruct_667239A04102EC4466C71BB1ABE583FC"));
		static inline FLazyName IK_Shape_Settings_Name = FLazyName(TEXT("IK Shape Settings"));
		static inline FLazyName IK_Shape_Settings_Type = FLazyName(TEXT("FRigUnit_HierarchyAddControlTransform_Settings"));
		static inline FLazyName PV_Shape_Settings_Name = FLazyName(TEXT("PV Shape Settings"));
		static inline FLazyName PV_Shape_Settings_Type = FLazyName(TEXT("FRigUnit_HierarchyAddControlTransform_Settings"));
		static inline FLazyName FK_Shape_Settings_Name = FLazyName(TEXT("FK Shape Settings"));
		static inline FLazyName FK_Shape_Settings_Type = FLazyName(TEXT("FRigUnit_HierarchyAddControlTransform_Settings"));
		static inline FLazyName Offset_IK_Ctrl_Name = FLazyName(TEXT("Offset IK Ctrl"));
		static inline FLazyName Offset_IK_Ctrl_Type = FLazyName(TEXT("FTransform"));
		static inline FLazyName Offset_PV_Control_Name = FLazyName(TEXT("Offset PV Control"));
		static inline FLazyName Offset_PV_Control_Type = FLazyName(TEXT("FTransform"));
		static inline FLazyName Elbow_Bone_Offset_Name = FLazyName(TEXT("Elbow Bone Offset"));
		static inline FLazyName Elbow_Bone_Offset_Type = FLazyName(TEXT("FVector"));
		static inline FLazyName Pole_Vector_Position_Name = FLazyName(TEXT("Pole Vector Position"));
		static inline FLazyName Pole_Vector_Position_Type = FLazyName(TEXT("float"));
		static inline FLazyName Auto_Determine_Axis_Name = FLazyName(TEXT("Auto Determine Axis"));
		static inline FLazyName Auto_Determine_Axis_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Use_Custom_Axis_Name = FLazyName(TEXT("Use Custom Axis"));
		static inline FLazyName Use_Custom_Axis_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Elbow_Bone_Offset_Global_Space_Name = FLazyName(TEXT("Elbow Bone Offset Global Space"));
		static inline FLazyName Elbow_Bone_Offset_Global_Space_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Orient_IK_to_World_Name = FLazyName(TEXT("Orient IK to World"));
		static inline FLazyName Orient_IK_to_World_Type = FLazyName(TEXT("bool"));
		static inline FLazyName FK_IK_Default_Name = FLazyName(TEXT("FK IK Default"));
		static inline FLazyName FK_IK_Default_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Local_Default_Name = FLazyName(TEXT("Local Default"));
		static inline FLazyName Local_Default_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Enable_Keep_Aligned_Name = FLazyName(TEXT("Enable Keep Aligned"));
		static inline FLazyName Enable_Keep_Aligned_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Enable_PV_Follow_Name = FLazyName(TEXT("Enable PV Follow"));
		static inline FLazyName Enable_PV_Follow_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Enable_Softness_Name = FLazyName(TEXT("Enable Softness"));
		static inline FLazyName Enable_Softness_Type = FLazyName(TEXT("bool"));
		static inline FLazyName pv_control_Name = FLazyName(TEXT("pv_control"));
		static inline FLazyName pv_control_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName foot_control_Name = FLazyName(TEXT("foot_control"));
		static inline FLazyName foot_control_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName follow_null_Name = FLazyName(TEXT("follow_null"));
		static inline FLazyName follow_null_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName Finger_Leaf_Bones_Name = FLazyName(TEXT("Finger Leaf Bones"));
		static inline FLazyName Finger_Leaf_Bones_Type = FLazyName(TEXT("TArray<FRigElementKey>"));
		static inline FLazyName Shoulder_Bone_Name = FLazyName(TEXT("Shoulder Bone"));
		static inline FLazyName Shoulder_Bone_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName Hand_Bone_Name = FLazyName(TEXT("Hand Bone"));
		static inline FLazyName Hand_Bone_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName Elbow_Bone_Name = FLazyName(TEXT("Elbow Bone"));
		static inline FLazyName Elbow_Bone_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName prefix_Name = FLazyName(TEXT("prefix"));
		static inline FLazyName prefix_Type = FLazyName(TEXT("FName"));
		static inline FLazyName Array_Name = FLazyName(TEXT("Array"));
		static inline FLazyName Array_Type = FLazyName(TEXT("TArray<FRigElementKey>"));
		static inline FLazyName Side_Name = FLazyName(TEXT("Side"));
		static inline FLazyName Side_Type = FLazyName(TEXT("FName"));
		static inline FLazyName Auto_Shoulder___Experiment_Name = FLazyName(TEXT("Auto Shoulder - Experiment"));
		static inline FLazyName Auto_Shoulder___Experiment_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Template_Bones_Name = FLazyName(TEXT("Template Bones"));
		static inline FLazyName Template_Bones_Type = FLazyName(TEXT("TArray<FRigElementKey>"));
		static inline FLazyName Twist_Bone_Axis_Name = FLazyName(TEXT("Twist Bone Axis"));
		static inline FLazyName Twist_Bone_Axis_Type = FLazyName(TEXT("FFilterOptionPerAxis"));
		static inline FLazyName Is_Right_Side_Name = FLazyName(TEXT("Is Right Side"));
		static inline FLazyName Is_Right_Side_Type = FLazyName(TEXT("bool"));
		static inline FLazyName Debug_Twist_Rigs_Name = FLazyName(TEXT("Debug Twist Rigs"));
		static inline FLazyName Debug_Twist_Rigs_Type = FLazyName(TEXT("bool"));
		static inline FLazyName FinalPrimaryAxis_Name = FLazyName(TEXT("FinalPrimaryAxis"));
		static inline FLazyName FinalPrimaryAxis_Type = FLazyName(TEXT("FVector"));
		static inline FLazyName FinalSecondaryAxis_Name = FLazyName(TEXT("FinalSecondaryAxis"));
		static inline FLazyName FinalSecondaryAxis_Type = FLazyName(TEXT("FVector"));
		static inline FLazyName Auto_Shoulder_Bones_Name = FLazyName(TEXT("Auto Shoulder Bones"));
		static inline FLazyName Auto_Shoulder_Bones_Type = FLazyName(TEXT("TArray<FRigElementKey>"));
		static inline FLazyName Shoulder_IK_PV_Pos_Name = FLazyName(TEXT("Shoulder IK PV Pos"));
		static inline FLazyName Shoulder_IK_PV_Pos_Type = FLazyName(TEXT("FVector"));
		static inline FLazyName Shoulder_Control_Name = FLazyName(TEXT("Shoulder Control"));
		static inline FLazyName Shoulder_Control_Type = FLazyName(TEXT("FRigElementKey"));
		static inline FLazyName Clavicle_Control_Name = FLazyName(TEXT("Clavicle Control"));
		static inline FLazyName Clavicle_Control_Type = FLazyName(TEXT("FRigElementKey"));
	};
 
	struct FEntryName
	{
		static inline FLazyName Forwards_Solve = FLazyName(TEXT("Forwards Solve"));
		static inline FLazyName Construction = FLazyName(TEXT("Construction"));
		static inline FLazyName Connector = FLazyName(TEXT("Connector"));
		static inline FLazyName Backwards_Solve = FLazyName(TEXT("Backwards Solve"));
		static inline FLazyName Old_Arm_CONSTR = FLazyName(TEXT("Old Arm CONSTR"));
		static inline FLazyName Old_Arm_FWD = FLazyName(TEXT("Old Arm FWD"));
	};
 
	struct FBlockName
	{
		static inline FLazyName True = FLazyName(TEXT("True"));
		static inline FLazyName False = FLazyName(TEXT("False"));
		static inline FLazyName Completed = FLazyName(TEXT("Completed"));
		static inline FLazyName ExecuteContext = FLazyName(TEXT("ExecuteContext"));
		static inline FLazyName RunInstructions = FLazyName(TEXT("RunInstructions"));
 	};
 
	bool Invoke_RigVMDispatch_ArrayGetAtIndex_000(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const int32& Index,
		const FRigElementKey& Element
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Index_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Element_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Index, Index_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Element, Element_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayIterator_001(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const FRigElementKey& Element,
		const int32& Index,
		const int32& Count,
		const float& Ratio,
		const FName& BlockToRun
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Element_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Index_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Count_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Ratio_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* BlockToRun_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));

		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Element, Element_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Index, Index_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Count, Count_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Ratio, Ratio_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&BlockToRun, BlockToRun_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_003(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const FVector& Default,
		const FVector& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FVector,Value:FVector,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FVector,Value:FVector,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_004(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const FRigElementKey& Default,
		const FRigElementKey& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_005(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const TArray<FRigElementKey>& Default,
		const TArray<FRigElementKey>& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayClone_010(
		FContext& Context,
		const TArray<bool>& Array,
		const TArray<bool>& Clone
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayClone_010_Array));
		static const FProperty* Clone_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayClone_010_Clone));

		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Clone, Clone_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_012(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<FVector>& True,
		const TRigVMNativizedLazyValue<FVector>& False,
		const FVector& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_012_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_012_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_013(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<float>& True,
		const TRigVMNativizedLazyValue<float>& False,
		const float& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_013_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_013_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetMetadata_020(
		FContext& Context,
		const FRigElementKey& Item,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		TArray<FCachedRigElement>& Cache,
		const FRigElementKey& Default,
		const FRigElementKey& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Item_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_Item));
		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_NameSpace));
		static const FProperty* Cache_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_Cache));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_020_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Item, Item_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Cache, Cache_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_SetMetadata_022(
		FContext& Context,
		const FRigElementKey& Item,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		TArray<FCachedRigElement>& Cache,
		const FRigElementKey& Value,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_SetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Value:FRigElementKey,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Item_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_022_Item));
		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_022_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_022_NameSpace));
		static const FProperty* Cache_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_022_Cache));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_022_Value));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_022_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Item, Item_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Cache, Cache_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_014(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<FRigElementKey>& True,
		const TRigVMNativizedLazyValue<FRigElementKey>& False,
		const FRigElementKey& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FRigElementKey,False:FRigElementKey,Result:FRigElementKey"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FRigElementKey,False:FRigElementKey,Result:FRigElementKey' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_014_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_014_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_CoreNotEquals_024(
		FContext& Context,
		const FName& A,
		const FName& B,
		const bool& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_CoreNotEquals::A:FName,B:FName,Result:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreNotEquals::A:FName,B:FName,Result:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* A_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreNotEquals_024_A));
		static const FProperty* B_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreNotEquals_024_B));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreNotEquals_024_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&A, A_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&B, B_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_015(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<FName>& True,
		const TRigVMNativizedLazyValue<FName>& False,
		const FName& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FName,False:FName,Result:FName"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FName,False:FName,Result:FName' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_015_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_015_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayGetNum_025(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const int32& Num
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_025_Array));
		static const FProperty* Num_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_025_Num));

		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Num, Num_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_CoreEquals_026(
		FContext& Context,
		const int32& A,
		const int32& B,
		const bool& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* A_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_A));
		static const FProperty* B_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_B));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&A, A_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&B, B_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayReset_029(
		FContext& Context,
		const TArray<FRigElementKey>& Array
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayReset::Array:TArray<FRigElementKey>"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayReset::Array:TArray<FRigElementKey>' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayReset_029_Array));

		TArray<FRigVMMemoryHandle, TInlineAllocator<1>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayIterator_002(
		FContext& Context,
		const TArray<FTransform>& Array,
		const FTransform& Element,
		const int32& Index,
		const int32& Count,
		const float& Ratio,
		const FName& BlockToRun
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FTransform>,Element:FTransform,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FTransform>,Element:FTransform,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_002_Array));
		static const FProperty* Element_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_002_Element));
		static const FProperty* Index_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_002_Index));
		static const FProperty* Count_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_002_Count));
		static const FProperty* Ratio_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_002_Ratio));
		static const FProperty* BlockToRun_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayIterator_002_BlockToRun));

		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Element, Element_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Index, Index_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Count, Count_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Ratio, Ratio_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&BlockToRun, BlockToRun_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayAdd_030(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const FRigElementKey& Element,
		const int32& Index
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayAdd::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayAdd::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayAdd_030_Array));
		static const FProperty* Element_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayAdd_030_Element));
		static const FProperty* Index_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayAdd_030_Index));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Element, Element_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Index, Index_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_FromString_031(
		FContext& Context,
		const FString& String,
		const FName& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_FromString::String:FString,Result:FName"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_FromString::String:FString,Result:FName' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* String_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_FromString_031_String));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_FromString_031_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&String, String_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_016(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<FTransform>& True,
		const TRigVMNativizedLazyValue<FTransform>& False,
		const FTransform& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FTransform,False:FTransform,Result:FTransform"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FTransform,False:FTransform,Result:FTransform' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_016_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_016_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayDifference_032(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const TArray<FRigElementKey>& Other,
		const TArray<FRigElementKey>& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayDifference::Array:TArray<FRigElementKey>,Other:TArray<FRigElementKey>,Result:TArray<FRigElementKey>"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayDifference::Array:TArray<FRigElementKey>,Other:TArray<FRigElementKey>,Result:TArray<FRigElementKey>' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayDifference_032_Array));
		static const FProperty* Other_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayDifference_032_Other));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayDifference_032_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Other, Other_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_CoreEquals_027(
		FContext& Context,
		const float& A,
		const float& B,
		const bool& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:float,B:float,Result:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:float,B:float,Result:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* A_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_027_A));
		static const FProperty* B_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_027_B));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_027_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&A, A_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&B, B_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_017(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<bool>& True,
		const TRigVMNativizedLazyValue<bool>& False,
		const bool& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:bool,False:bool,Result:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:bool,False:bool,Result:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_017_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_017_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_006(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const FLinearColor& Default,
		const FLinearColor& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FLinearColor,Value:FLinearColor,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FLinearColor,Value:FLinearColor,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_006_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_006_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_006_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_006_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_006_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_018(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<FLinearColor>& True,
		const TRigVMNativizedLazyValue<FLinearColor>& False,
		const FLinearColor& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FLinearColor,False:FLinearColor,Result:FLinearColor"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FLinearColor,False:FLinearColor,Result:FLinearColor' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_018_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_018_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_SetModuleMetadata_033(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const FRigElementKey& Value,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_SetModuleMetadata_034(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const FName& Value,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FName,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FName,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_NameSpace));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_Value));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_SetModuleMetadata_035(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const bool& Value,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:bool,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:bool,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_NameSpace));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_Value));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_SetModuleMetadata_036(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const TArray<FRigElementKey>& Value,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_NameSpace));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Value));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_007(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const float& Default,
		const float& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_CoreEquals_028(
		FContext& Context,
		const FRigElementKey& A,
		const FRigElementKey& B,
		const bool& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:FRigElementKey,B:FRigElementKey,Result:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:FRigElementKey,B:FRigElementKey,Result:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* A_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_028_A));
		static const FProperty* B_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_028_B));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_CoreEquals_028_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&A, A_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&B, B_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetMetadata_021(
		FContext& Context,
		const FRigElementKey& Item,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		TArray<FCachedRigElement>& Cache,
		const float& Default,
		const float& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:float,Value:float,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:float,Value:float,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Item_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_Item));
		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_NameSpace));
		static const FProperty* Cache_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_Cache));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetMetadata_021_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Item, Item_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Cache, Cache_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayClone_011(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const TArray<FRigElementKey>& Clone
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<FRigElementKey>,Clone:TArray<FRigElementKey>"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<FRigElementKey>,Clone:TArray<FRigElementKey>' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayClone_011_Array));
		static const FProperty* Clone_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayClone_011_Clone));

		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Clone, Clone_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayFind_037(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const FRigElementKey& Element,
		const int32& Index,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayFind::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayFind::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayFind_037_Array));
		static const FProperty* Element_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayFind_037_Element));
		static const FProperty* Index_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayFind_037_Index));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayFind_037_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Element, Element_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Index, Index_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayRemove_038(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const int32& Index
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayRemove::Array:TArray<FRigElementKey>,Index:int32"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayRemove::Array:TArray<FRigElementKey>,Index:int32' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayRemove_038_Array));
		static const FProperty* Index_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayRemove_038_Index));

		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Index, Index_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_SetMetadata_023(
		FContext& Context,
		const FRigElementKey& Item,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		TArray<FCachedRigElement>& Cache,
		const float& Value,
		const bool& Success
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_SetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Value:float,Success:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Value:float,Success:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Item_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_023_Item));
		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_023_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_023_NameSpace));
		static const FProperty* Cache_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_023_Cache));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_023_Value));
		static const FProperty* Success_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_SetMetadata_023_Success));

		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Item, Item_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Cache, Cache_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Success, Success_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_008(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const FName& Default,
		const FName& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FName,Value:FName,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FName,Value:FName,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_008_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_008_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_008_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_008_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_008_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigDispatch_GetModuleMetadata_009(
		FContext& Context,
		const FName& Name,
		const ERigMetaDataNameSpace& NameSpace,
		const bool& Default,
		const bool& Value,
		const bool& Found
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:bool,Value:bool,Found:bool"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:bool,Value:bool,Found:bool' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Name_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_009_Name));
		static const FProperty* NameSpace_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_009_NameSpace));
		static const FProperty* Default_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_009_Default));
		static const FProperty* Value_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_009_Value));
		static const FProperty* Found_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigDispatch_GetModuleMetadata_009_Found));

		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Name, Name_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&NameSpace, NameSpace_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Default, Default_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Value, Value_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Found, Found_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_If_019(
		FContext& Context,
		const bool& Condition,
		const TRigVMNativizedLazyValue<ERigVMTransformSpace>& True,
		const TRigVMNativizedLazyValue<ERigVMTransformSpace>& False,
		const ERigVMTransformSpace& Result
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:ERigVMTransformSpace,False:ERigVMTransformSpace,Result:ERigVMTransformSpace"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:ERigVMTransformSpace,False:ERigVMTransformSpace,Result:ERigVMTransformSpace' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Condition_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_019_Condition));
		static const FProperty* Result_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_If_019_Result));

		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Condition, Condition_Property, nullptr));
		MemoryHandles.Add(True.GetMemoryHandle());
		MemoryHandles.Add(False.GetMemoryHandle());
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Result, Result_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
	bool Invoke_RigVMDispatch_ArrayClone_4590(
		FContext& Context,
		const TArray<FRigElementKey>& Array,
		const TArray<FRigElementKey>& Clone
	) const {
		static const FName DispatchName(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>"));
		const FRigVMFunction* Function = Context.ExecuteContext.FindDispatchFunction(DispatchName);
		if (!ensureMsgf(Function && Function->Factory && Function->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>' not found or invalid"))) return false;
		const FRigVMDispatchFactory* Factory = Function->Factory;

		static const FProperty* Array_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Array));
		static const FProperty* Clone_Property = FDispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FDispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Clone));

		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles;
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Array, Array_Property, nullptr));
		MemoryHandles.Add(FRigVMMemoryHandle((uint8*)&Clone, Clone_Property, nullptr));
		FRigVMPredicateBranchArray Predicates;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard(Context.ExecuteContext.Factory, Factory);
		(*Function->FunctionPtr)(Context.ExecuteContext, MemoryHandles, Predicates);
		return true;
	}
 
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
 

	ERigVMExecuteResult RunBlock_0228_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0229_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0232_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0233_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0234_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0235_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0236_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0237_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0238_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0239_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0240_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0242_ExecuteContext(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0244_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0245_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0247_ExecuteContext(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0249_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0250_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0252_ExecuteContext(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0254_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0255_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0257_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0258_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0259_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0260_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0262_ExecuteContext(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0264_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0265_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0267_ExecuteContext(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0269_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0270_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0272_ExecuteContext(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0274_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0275_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0277_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0278_False(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0281_True(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0311_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0312_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0313_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0314_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0315_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0316_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0317_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0318_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0319_RunInstructions(
		FContext& Context
	);
 
	ERigVMExecuteResult RunBlock_0320_RunInstructions(
		FContext& Context
	);
 
 
	UE_API ERigVMExecuteResult ExecuteEntry_Forwards_Solve(FContext& Context);
	UE_API ERigVMExecuteResult ExecuteEntry_Construction(FContext& Context);
	UE_API ERigVMExecuteResult ExecuteEntry_Connector(FContext& Context);
	UE_API ERigVMExecuteResult ExecuteEntry_Backwards_Solve(FContext& Context);
	UE_API ERigVMExecuteResult ExecuteEntry_Old_Arm_CONSTR(FContext& Context);
	UE_API ERigVMExecuteResult ExecuteEntry_Old_Arm_FWD(FContext& Context);
	UE_API ERigVMExecuteResult InvokeEntryByName(FContext& Context, const FName& InEntryName);
};
 
#undef UE_API

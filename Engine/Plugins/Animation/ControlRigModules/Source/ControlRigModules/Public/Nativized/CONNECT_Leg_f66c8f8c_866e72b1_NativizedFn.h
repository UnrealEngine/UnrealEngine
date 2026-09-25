// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#pragma once

#include <RigVMCore/RigVMCore.h>
#include <RigVMModule.h>
#include <RigVMFunctions/Execution/RigVMFunction_Sequence.h>
#include <RigVMFunctions/RigVMFunction_ControlFlow.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TransformConstraint.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <Units/Hierarchy/RigUnit_ProjectTransformToNewParent.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TwoBoneIKSimple.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugLine.h>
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
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <RigVMFunctions/RigVMFunction_String.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <Units/Hierarchy/RigUnit_ControlChannel.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"
#include "Is_Right_Side_v2_0e9c63e3_ce5c9b65_NativizedFn.h"
#include "Nativized/Connect_to_Module_Metadata_a86fa811_7638493a_NativizedFn.h"
#include "Nativized/Find_first_in_Hierarchy_4591d800_441c2cab_NativizedFn.h"

#include "CONNECT_Leg_f66c8f8c_866e72b1_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for CONNECT_Leg_f66c8f8c_866e72b1. Initialized lazily on first execute.
namespace CONNECT_Leg_f66c8f8c_866e72b1_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings ConstructionGraph___Create_TwoBoneLimb_from_Arm_CONSTR_TwoBoneLimb_Leg_Wrist_Control_Settings;
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings;
	static FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr;
	static FRigUnit_AimConstraint_AdvancedSettings FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings;
	static FRigUnit_TwoBoneIKSimple_DebugSettings IKTwoBone_TwoBoneIKSimplePerItem_DebugSettings;
	static FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	static FTransform Debug_Item_DebugTransformMutableItemSpace_WorldOffset = FTransform::Identity;
	static FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	static FVector CONSTR_TwoBoneLimb_If_True = FVector::ZeroVector;
	static FVector FWD_TwoBoneLimb_PV_Follow_Up_Axis = FVector::ZeroVector;
	static FVector ConstructionGraph___Create_TwoBoneLimb_from_Arm_CONSTR_TwoBoneLimb_Leg_Secondary_Axis = FVector::ZeroVector;
	static FVector CONSTR_TwoBoneLimb_If_False = FVector::ZeroVector;
	static FVector Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector::ZeroVector;
	static FVector Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale = FVector::ZeroVector;
	static FRigElementKey FWD_Basic_Twist_Rig_Get_Metadata_Default;
	static TArray<FConstraintParent> FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_Parents;
	static FRigElementKey LocalVariableDefault__CONSTR_TwoBoneLimb_Aligned_Ctrl;
	static FRigElementKey CONNECT_Leg_Connect_to_Module_Metadata_1_Connector;
	static FString ConstructionGraph___Spawn_Socket_HierarchyAddSocket_1_1_Description;
	static TArray<FRigElementKey> ConstructionGraph___Create_TwoBoneLimb_from_Arm_CONSTR_TwoBoneLimb_Leg_IK_Control_Spaces;
	static FRigElementKey FWD_TwoBoneLimb_FK_Arm_Rotation_Space;
	static FRigElementKey FWD_TwoBoneLimb_End_Ctrl;
	static FRigElementKey FWD_Basic_Twist_Rig_ResolveArrayConnector_Connector;
	static FRigElementKey INV_TwoBoneLimb_ResolveConnector_2_Connector;
	static FRigElementKey IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorSpace;
	static FRigElementKey INV_TwoBoneLimb_ResolveConnector_1_Connector;
	static FLinearColor IKTwoBone_DebugLineItemSpace_Color = FLinearColor(ForceInitToZero);
	static FRigElementKey INV_TwoBoneLimb_ResolveConnector_Connector;
	static FRigElementKey CONNECT_Leg_Item_2_2_Item;
	static FRigElementKey CONNECT_Leg_Item_2_1_1_Item;
	static FRigElementKey CONNECT_Leg_Item_2_1_Item;
	static TArray<FName> CONNECT_Leg_Find_first_in_Hierarchy_Ignore;
	static TArray<FName> CONNECT_Leg_Find_first_in_Hierarchy_Search_for;
	static TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	static FRigElementKey CONNECT_Leg_Item_2_Item;
	static FRigElementKey LocalVariableDefault__FindClosestBone_closestBone;
	static FRigElementKey CONNECT_Leg_Connect_to_Module_Metadata_2_Connector;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static FString FWD_TwoBoneLimb_SetControlVisibility_2_Pattern;
	static TArray<FConstraintParent> FWD_TwoBoneLimb_ParentConstraint_2_Parents;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static FRigElementKey CONNECT_Leg_Connect_to_Module_Metadata_Connector;
	static FRigElementKey CONNECT_Leg_ResolveConnector_3_1_1_2_Connector;
	static TArray<FTransform> CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms;
	static FLinearColor Debug_Item_DebugTransformMutableItemSpace_Color = FLinearColor(ForceInitToZero);
	static TArray<FRigElementKey> LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones;
	static FRigElementKey LocalVariableDefault__Find_first_in_Hierarchy_found_item;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Name = NAME_None;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Name = NAME_None;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name = NAME_None;
	static FName FWD_TwoBoneLimb_Get_Module_Metadata_5_Name = NAME_None;
	static FName Get_Side_Metadata_Get_Module_Metadata_4_Name = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_2_Name = NAME_None;
	static FName FWD_TwoBoneLimb_Get_Module_Metadata_3_Name = NAME_None;
	static FName FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Name = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_1_Name = NAME_None;
	static FName FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag = NAME_None;
	static FName CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Name = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_1_Name = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName ConstructionGraph___Set_Outgoing_Metadata_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Control_Stack_at_Position_SetMetadataTag_Tag = NAME_None;
	static FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_Name = NAME_None;
	static FName ConstructionGraph___Spawn_Socket_Concat_1_B = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Name = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_3_3_Name = NAME_None;
	static FName CONNECT_Leg_Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	static FName CONNECT_Leg_If_False = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Format_Name_1_1_suffix = NAME_None;
	static FName CONSTR_TwoBoneLimb_SetMetadataTag_Tag = NAME_None;
	static FName DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	static FName CONNECT_Leg_CollectionNameSearchArray_1_1_PartialName = NAME_None;
	static FName CONNECT_Leg_If_1_True = NAME_None;
	static FName ConstructionGraph___Spawn_Effector_Null_Format_Name_Concat_4_Concat_4_2_B = NAME_None;
	static FName CONNECT_Leg_If_2_True = NAME_None;
	static FName CONNECT_Leg_If_2_False = NAME_None;
	static FName CONNECT_Leg_If_True = NAME_None;
	static FName CONNECT_Leg_If_1_False = NAME_None;
	static FName LocalVariable__FunctionLibrary___CONSTR_TwoBoneLimb_VariableNode_34_Value = NAME_None;
	static FName Get_Module_Metadata_3_1_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	static FName CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Optional_Suffix = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_4_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName ConstructionGraph___Create_TwoBoneLimb_from_Arm_CONSTR_TwoBoneLimb_Leg_IK_Control_Basename = NAME_None;
	static FName CONSTR_TwoBoneLimb_Add_Null_Below_1_New_Suffix = NAME_None;
	static FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	static FName Set_Closest_Bone_Set_Metadata_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Format_Name_suffix = NAME_None;
	static FName ConstructionGraph___Create_TwoBoneLimb_from_Arm_CONSTR_TwoBoneLimb_Leg_Basename = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_3_Name = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_2_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Name = NAME_None;
	static FName CONNECT_Leg_Connect_to_Module_Metadata_1_1_1_1_1_Module_Metadata_Name = NAME_None;
	static FName FWD_Basic_Twist_Rig_Get_Metadata_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Format_Name_2_suffix = NAME_None;
	static FName CONSTR_TwoBoneLimb_SetMetadataTag_5_Tag = NAME_None;
	static FName CONSTR_TwoBoneLimb_Concat_3_Concat_3_B = NAME_None;
	static FName CONSTR_TwoBoneLimb_SetMetadataTag_3_Tag = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_5_Name = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_4_1_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Set_Module_Metadata_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FName CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix = NAME_None;
	static FName CONSTR_TwoBoneLimb_Add_Null_Below_New_Suffix = NAME_None;
	static FName ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_3_2_2_Name = NAME_None;
	static FName CONNECT_Leg_Connect_to_Module_Metadata_Module_Metadata_Name = NAME_None;
	static FTransformFilter FWD_TwoBoneLimb_ParentConstraint_2_Filter;
	static double Get_Side_Metadata_Greater_4_B = 0.0;
	static FRigVMDebugDrawSettings Debug_Item_DebugTransformMutableItemSpace_DebugDrawSettings;
	static double ConstructionGraph___Create_TwoBoneLimb_from_Arm_CollapseNode_Divide_1_B = 0.0;
	static double FWD_TwoBoneLimb_Mirror_Threshold = 0.0;
	static float FWD_Basic_Twist_Rig_Get_Metadata_3_Default = 0.f;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static int32 FWD_Basic_Twist_Rig_Greater_B = 0;
	static float FWD_TwoBoneLimb_If_True = 0.f;
	static float FWD_TwoBoneLimb_Softness_MathFloatMul_5_B = 0.f;
	static float FWD_TwoBoneLimb_IKTwoBone_Line_Thickness = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = 0;
	static float LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 0.f;
	static float LocalVariableDefault__FindClosestBone_closestDistanceSoFar = 0.f;
	static int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index = 0;
	static int32 Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index = 0;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 0;
	static float Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 0.f;
	static float ComputePoleVector_MathVectorScale_3_Factor = 0.f;
	static float ComputePoleVector_DebugTransformMutableItemSpace_Scale = 0.f;
	static float FWD_TwoBoneLimb_Softness_MathFloatGreater_B = 0.f;
	static float ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_2_1_Default = 0.f;
	static float FWD_Basic_Twist_Rig_Debug_Item_Thickness = 0.f;
	static float FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_Weight = 0.f;
	static float FWD_Basic_Twist_Rig_Debug_Item_Scale = 0.f;
	static FFilterOptionPerAxis FWD_Basic_Twist_Rig_PositionConstraintLocalSpaceOffset_Filter;
	static FFilterOptionPerAxis FWD_TwoBoneLimb_PV_Follow_Twist_Lock;
	static FRigUnit_ParentConstraint_AdvancedSettings FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings;
	static FRigUnit_HierarchyAddAnimationChannelSingleLimitSettings CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_LimitsEnabled;
	static FRigUnit_RotationConstraint_AdvancedSettings FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings;
	static FRigUnit_RotationConstraint_AdvancedSettings FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_AdvancedSettings;
	static ERigMetaDataNameSpace Get_Side_Metadata_Get_Module_Metadata_4_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigUnitDebugTransformMode Debug_Item_DebugTransformMutableItemSpace_Mode = (ERigUnitDebugTransformMode)0;
	static EEulerRotationOrder ComputePoleVector_MathQuaternionToEuler_RotationOrder = (EEulerRotationOrder)0;
	static EControlRigVectorKind IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind = (EControlRigVectorKind)0;
	static ERigElementType CONNECT_Leg_CollectionNameSearchArray_1_1_TypeToSearch = (ERigElementType)0;
	static bool Debug_Item_GetTransform_bInitial = true;
	static bool FWD_Basic_Twist_Rig_ResolveArrayConnector_SkipSocket = true;
	static ERigVMTransformSpace Debug_Item_GetTransform_Space = (ERigVMTransformSpace)0;
	static ERigMetaDataNameSpace FWD_Basic_Twist_Rig_Get_Metadata_NameSpace = (ERigMetaDataNameSpace)0;
	static bool Parent_Set_Transform_bInitial = true;
	static bool Debug_Item_DebugTransformMutableItemSpace_bEnabled = true;
	static bool Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform = true;
	static ERigControlLayeredCombineMode CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode = (ERigControlLayeredCombineMode)0;
	static ERigVMTransformSpace ConstructionGraph___Create_TwoBoneLimb_from_Arm_If_2_False = (ERigVMTransformSpace)0;
	static FRigUnit_HierarchyAddAnimationChannelEmptyLimitSettings CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigMetaDataNameSpace ConstructionGraph___Get_Incoming_Metadata_Get_Module_Metadata_1_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigVMTransformSpace FWD_TwoBoneLimb_GetTransform_1_1_Space = (ERigVMTransformSpace)0;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace CONNECT_Leg_f66c8f8c_866e72b1_Literals

// Work memory for CONNECT_Leg_f66c8f8c_866e72b1.
USTRUCT()
struct FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_Work() = default;

	// Inner callable work memory for Is_Right_Side_v2_0e9c63e3_ce5c9b65 (callsite at instruction 1384).
	FRigUnit_Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work_1384;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1387).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1387;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1388).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1388;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1389).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1389;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1394).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1394;
	// Inner callable work memory for Find_first_in_Hierarchy_4591d800_441c2cab (callsite at instruction 1414).
	FRigUnit_Find_first_in_Hierarchy_4591d800_441c2cab_Work Find_first_in_Hierarchy_4591d800_441c2cab_Work_1414;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1431).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1431;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1464).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1464;
	// Inner callable work memory for Connect_to_Module_Metadata_a86fa811_7638493a (callsite at instruction 1499).
	FRigUnit_Connect_to_Module_Metadata_a86fa811_7638493a_Work Connect_to_Module_Metadata_a86fa811_7638493a_Work_1499;

	FVector CONNECT_Leg_Get_Module_Metadata_3_Value = FVector::ZeroVector;
	FRigElementKey CONNECT_Leg_ResolveConnector_3_1_1_2_Result;
	FRigElementKey CONNECT_Leg_Item_2_Item__IO;
	FRigElementKey CONNECT_Leg_ResolveConnector_3_1_1_1_1_Result;
	FRigElementKey CONNECT_Leg_ResolveConnector_3_1_1_1_Result;
	FRigElementKey CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_1_Element;
	TArray<FCachedRigElement> CONNECT_Leg_HierarchyGetParent_1_CachedParent;
	FRigElementKey CONNECT_Leg_GetCandidates_2_1_1_1_1_Connector;
	FRigElementKey CONNECT_Leg_Item_1_1_Item__IO;
	TArray<FRigElementKey> CONNECT_Leg_GetCandidates_2_1_1_1_Candidates;
	TArray<FRigElementKey> CONNECT_Leg_GetCandidates_2_1_1_2_1_Candidates;
	FRigElementKey CONNECT_Leg_Item_2_1_1_Item__IO;
	TArray<FCachedRigElement> CONNECT_Leg_HierarchyGetParent_CachedParent;
	FRigElementKey CONNECT_Leg_HierarchyGetParent_Parent;
	TArray<FRigElementKey> CONNECT_Leg_GetCandidates_2_1_1_1_1_Candidates;
	FRigElementKey CONNECT_Leg_Item_1_1_1_Item__IO;
	FRigElementKey CONNECT_Leg_GetCandidates_2_1_1_1_Connector;
	FRigElementKey CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Element;
	FRigElementKey CONNECT_Leg_Item_2_2_Item__IO;
	FRigElementKey CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Element;
	FRigElementKey CONNECT_Leg_Item_2_1_1_1_Item__IO;
	FRigElementKey CONNECT_Leg_HierarchyGetParent_1_Parent;
	TArray<FCachedRigElement> CONNECT_Leg_HierarchyGetParent_1_CachedChild;
	TArray<FCachedRigElement> CONNECT_Leg_HierarchyGetParent_CachedChild;
	FRigElementKey CONNECT_Leg_GetCandidates_2_1_1_2_1_Connector;
	FRigElementKey CONNECT_Leg_ResolveConnector_3_1_1_2_1_Result;
	FRigElementKey CONNECT_Leg_Item_1_1_1_1_Item__IO;
	FRigElementKey CONNECT_Leg_GetCandidates_2_1_1_Connector;
	TArray<FRigElementKey> CONNECT_Leg_CollectionNameSearchArray_1_1_Items;
	TArray<FRigElementKey> CONNECT_Leg_GetCandidates_2_1_1_Candidates;
	FRigElementKey CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_Element;
	FRigElementKey CONNECT_Leg_ResolveConnector_3_1_1_Result;
	FRigElementKey CONNECT_Leg_Find_first_in_Hierarchy_Item_Found;
	FRigElementKey CONNECT_Leg_Item_2_1_Item__IO;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_5_1_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_1_2_1_1_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_3_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_5_1_2_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_5_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_3_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_If_1_Result = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_5_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_3_2_BlockToRun = NAME_None;
	FName CONNECT_Leg_If_2_Result = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_1_2_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_1_2_1_1_2_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_1_2_1_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_If_Result = NAME_None;
	FName CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_BlockToRun = NAME_None;
	FName CONNECT_Leg_RigVMFunction_ControlFlowBranch_3_BlockToRun = NAME_None;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_1_Index = 0;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_1_Count = 0;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Index = 0;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Count = 0;
	float CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Ratio = 0.f;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_Count = 0;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_Index = 0;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Index = 0;
	float CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_Ratio = 0.f;
	int32 CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_Count = 0;
	float CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_2_1_Ratio = 0.f;
	float CONNECT_Leg_DISPATCH_RigVMDispatch_ArrayIterator_2_1_1_1_1_Ratio = 0.f;
	bool CONNECT_Leg_ResolveConnector_3_1_1_bIsConnected = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_1_1_1_1_Found = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_1_1_1_Found = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_Result = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_3_1_Result = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_1_Result = true;
	bool CONNECT_Leg_ResolveConnector_3_1_1_1_bIsConnected = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_3_1_1_Result = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_1_1_1_2_Found = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_2_1_Result = true;
	bool LocalVariable__CONNECT_Leg_Right_Side = true;
	bool CONNECT_Leg_ResolveConnector_3_1_1_1_1_bIsConnected = true;
	bool CONNECT_Leg_ResolveConnector_3_1_1_2_bIsConnected = true;
	bool CONNECT_Leg_ResolveConnector_3_1_1_2_1_bIsConnected = true;
	bool CONNECT_Leg_Get_Module_Metadata_3_Found = true;
	bool CONNECT_Leg_Is_Right_Side_v2_Right_Side = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_3_1_2_1_Result = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_Found = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_1_1_1_1_1_Found = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_1_Found = true;
	bool CONNECT_Leg_Connect_to_Module_Metadata_2_Found = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_1_1_1_1_1_1_Result = true;
	bool CONNECT_Leg_DISPATCH_RigVMDispatch_CoreEquals_3_1_1_1_Result = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for CONNECT_Leg_f66c8f8c_866e72b1.
USTRUCT()
struct FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_LazyProperties() = default;

	UPROPERTY()
	FVector True_194_1 = FVector::ZeroVector;
	UPROPERTY()
	FVector False_194_2 = FVector::ZeroVector;
	UPROPERTY()
	float True_209_1 = 0.f;
	UPROPERTY()
	float True_215_1 = 0.f;
	UPROPERTY()
	float False_311_2 = 0.f;
	UPROPERTY()
	FRigElementKey True_530_1;
	UPROPERTY()
	FRigElementKey False_530_2;
	UPROPERTY()
	FName True_649_1 = NAME_None;
	UPROPERTY()
	FName False_649_2 = NAME_None;
	UPROPERTY()
	FRigElementKey True_663_1;
	UPROPERTY()
	FRigElementKey False_663_2;
	UPROPERTY()
	FRigElementKey True_1161_1;
	UPROPERTY()
	FRigElementKey False_1161_2;
	UPROPERTY()
	FRigElementKey True_1693_1;
	UPROPERTY()
	FRigElementKey False_1693_2;
	UPROPERTY()
	float True_389_1 = 0.f;
	UPROPERTY()
	float True_1763_1 = 0.f;
	UPROPERTY()
	float False_1763_2 = 0.f;
	UPROPERTY()
	FName True_551_1 = NAME_None;
	UPROPERTY()
	FName False_551_2 = NAME_None;
	UPROPERTY()
	FVector True_583_1 = FVector::ZeroVector;
	UPROPERTY()
	FTransform True_688_1 = FTransform::Identity;
	UPROPERTY()
	FTransform False_688_2 = FTransform::Identity;
	UPROPERTY()
	FLinearColor True_973_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_973_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_978_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_978_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_983_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_983_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName True_1048_1 = NAME_None;
	UPROPERTY()
	FName False_1048_2 = NAME_None;
	UPROPERTY()
	bool True_1255_1 = true;
	UPROPERTY()
	bool False_1255_2 = true;
	UPROPERTY()
	bool True_1634_1 = true;
};

// Dispatch properties for CONNECT_Leg_f66c8f8c_866e72b1.
USTRUCT()
struct FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_DispatchProperties() = default;

	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_000_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_000_Num = 0;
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
	FRigElementKey Invoke_RigDispatch_GetMetadata_004_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_004_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_004_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_004_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_004_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_004_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_004_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_005_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_005_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_005_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_005_Cache;
	UPROPERTY()
	float Invoke_RigDispatch_GetMetadata_005_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetMetadata_005_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_005_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_006_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_006_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_006_Element;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_007_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_007_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_007_Default = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_007_Value = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_007_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_008_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_008_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_008_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_008_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_008_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_009_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_009_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_009_Default;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_009_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_009_Found = true;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_014_Array;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_014_Clone;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_016_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_016_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_016_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_016_Result = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_017_Condition = true;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_017_True = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_017_False = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_017_Result = 0.f;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_015_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_015_Clone;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayFind_024_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayFind_024_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayFind_024_Index = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_ArrayFind_024_Success = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayRemove_025_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayRemove_025_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_026_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_026_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_026_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_026_Cache;
	UPROPERTY()
	float Invoke_RigDispatch_SetMetadata_026_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_026_Success = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_027_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_027_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_027_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_027_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_027_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_027_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_018_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_018_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_018_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_018_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_028_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_028_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_028_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_019_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_019_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_019_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_019_Result = NAME_None;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_029_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_029_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_029_Result = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReset_032_Array;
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
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayAdd_033_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayAdd_033_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayAdd_033_Index = 0;
	UPROPERTY()
	FString Invoke_RigDispatch_FromString_034_String;
	UPROPERTY()
	FName Invoke_RigDispatch_FromString_034_Result = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_020_Condition = true;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_020_True = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_020_False = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_020_Result = FTransform::Identity;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_035_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_035_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_035_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_030_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_030_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_030_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_021_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_021_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_021_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_021_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_010_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_010_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_010_Default = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_010_Value = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_010_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_022_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_022_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_022_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_022_Result = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_036_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_036_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_036_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_036_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_037_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_037_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_037_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_037_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_038_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_038_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_038_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_038_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_039_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_039_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_SetModuleMetadata_039_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_039_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_011_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_011_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_011_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_011_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_011_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_031_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_031_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_031_Result = true;
	UPROPERTY()
	TArray<FName> Invoke_RigVMDispatch_ArrayIterator_003_Array;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_003_Element = NAME_None;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_003_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_003_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_003_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_003_BlockToRun = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_012_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_012_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_012_Default = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_012_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_012_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_013_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_013_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_013_Default = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_013_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_013_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_023_Condition = true;
	UPROPERTY()
	ERigVMTransformSpace Invoke_RigVMDispatch_If_023_True = (ERigVMTransformSpace)0;
	UPROPERTY()
	ERigVMTransformSpace Invoke_RigVMDispatch_If_023_False = (ERigVMTransformSpace)0;
	UPROPERTY()
	ERigVMTransformSpace Invoke_RigVMDispatch_If_023_Result = (ERigVMTransformSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_4590_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_4590_Clone;
};

// Nativized callable: /ControlRigModules/Modules58/Leg.Leg_C:CONNECT Leg
USTRUCT(meta=(NativizedCallableHash="3587578719", DisplayName="CONNECT_Leg (Nativized)"))
struct FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1 : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;


	UPROPERTY(meta=(Hidden))
	FRigUnit_CONNECT_Leg_f66c8f8c_866e72b1_Work Work;

	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const float& Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(const TArray<FConstraintParent>& Value_0);
	UE_API static float& Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(TArray<FConstraintParent>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const float& Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(const TArray<FConstraintParent>& Value_0);
	UE_API static float& Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(TArray<FConstraintParent>& Value_0);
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
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0);

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 2255385265u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#pragma once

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
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"
#include "Nativized/Control_Stack_at_Item_9ba18fc2_dee584a8_NativizedFn.h"
#include "Nativized/Set_Offset_Transform_from_Current_14cb2555_98b66504_NativizedFn.h"
#include "Setup_Reverse_Foot_b3c5fedb_b85aad4f_NativizedFn.h"
#include "Nativized/Scale_Module_Controls_08834c22_8d4cb142_NativizedFn.h"
#include "Nativized/Color_Module_Controls_d3c16e96_6ff05409_NativizedFn.h"

#include "CONSTR_Foot_b1422c97_fc2d07e7_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for CONSTR_Foot_b1422c97_fc2d07e7. Initialized lazily on first execute.
namespace CONSTR_Foot_b1422c97_fc2d07e7_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings;
	static FRigUnit_HierarchyAddControlFloat_Settings CONSTR_Foot_SpawnControl_Settings;
	static FRigUnit_AimBone_DebugSettings CONSTR_Foot_AimBoneMath_DebugSettings;
	static FTransform Forward_Reverse_Foot_MathTransformMakeRelative_Global = FTransform::Identity;
	static FRigUnit_AimItem_Target CONSTR_Foot_AimBoneMath_Secondary;
	static FQuat CONSTR_Foot_Set_Transform_1_Value = FQuat::Identity;
	static FVector Setup_Reverse_Foot_If_1_True = FVector::ZeroVector;
	static FVector LocalVariableDefault__Is_Right_Side_v2_vector_pos = FVector::ZeroVector;
	static FVector Setup_Reverse_Foot_If_1_False = FVector::ZeroVector;
	static FVector Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector::ZeroVector;
	static FRigElementKey RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Connector;
	static FRigElementKey ConstructionGraph___CONSTR_Foot_Parent_Control_Connector;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_Ignore;
	static FRigElementKey LocalVariableDefault__CONSTR_Foot_heel_bone;
	static FRigElementKey RigVMModel_Post_Forwards_Solve_Graph___Forward_Foot_Toes_Space;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_control;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static TArray<FRigElementKey> Color_Module_Controls_ColorizeControls_ignore_ctrls;
	static TArray<FRigElementKey> Forward_Reverse_Foot_2_BK_Buffers;
	static FLinearColor Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Default = FLinearColor(ForceInitToZero);
	static FRigElementKey CONSTR_Foot_ResolveConnector_3_2_Connector;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_Search_for;
	static TArray<FConstraintParent> RigVMModel_Backwards_Solve_Graph___ParentConstraint_Parents;
	static FString Forward_Reverse_Foot_SetControlVisibility_Pattern;
	static FRigElementKey Control_Stack_at_Position_SpawnControl_Parent;
	static FRigElementKey CONSTR_Foot_ResolveConnector_4_1_Connector;
	static FRigElementKey CONSTR_Foot_ResolveConnector_4_2_Connector;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Name = NAME_None;
	static FName Control_Stack_at_Position_SetMetadataTag_Tag = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName Color_Module_Controls_Get_Module_Metadata_4_1_Name = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_Control_Stack_at_Item_2_1_Control_Suffix = NAME_None;
	static FName LocalVariableDefault__CONSTR_Foot_prefix = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_2_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Name = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = NAME_None;
	static FName CONSTR_Foot_Concat_Concat_B = NAME_None;
	static FName CONSTR_Foot_Concat_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Name = NAME_None;
	static FName CONSTR_Foot_Concat_1_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Name = NAME_None;
	static FName Get_Metadata_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___If_False = NAME_None;
	static FName CONSTR_Foot_Control_Stack_at_Item_Control_Suffix = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_1_1_Name = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___CollectionNameSearchArray_1_1_PartialName = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Name = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Name = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_1_1_Concat_1_B = NAME_None;
	static FName DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName CONSTR_Foot_Control_Stack_at_Item_Null_Suffix = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Name = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_1_Concat_1_B = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___If_True = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Name = NAME_None;
	static FName CONSTR_Foot_Concat_1_1_2_1_Concat_1_B = NAME_None;
	static FTransformFilter RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter;
	static double Forward_Reverse_Foot_Subtract_A = 0.0;
	static double Is_Right_Side_v2_Greater_B = 0.0;
	static double Forward_Reverse_Foot_2_Roll_Blend = 0.0;
	static float Forward_Reverse_Foot_2_Roll_Clamp = 0.f;
	static float LocalVariableDefault__ColorizeControls_position = 0.f;
	static float Forward_Reverse_Foot_MathFloatClamp_1_Maximum = 0.f;
	static float Forward_Reverse_Foot_MathFloatClamp_1_Minimum = 0.f;
	static float LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = 0.f;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static int32 Forward_Reverse_Foot_ArrayGetAtIndex_2_Index = 0;
	static float Forward_Reverse_Foot_RigUnit_SetTransform_Weight = 0.f;
	static int32 Forward_Reverse_Foot_MathIntSub_B = 0;
	static FRigUnit_ParentConstraint_AdvancedSettings RigVMModel_Backwards_Solve_Graph___ParentConstraint_AdvancedSettings;
	static ERigEvent Forward_Foot_SendEvent_2_1_2_Event = (ERigEvent)0;
	static bool Axis_to_Bool_If_2_False = true;
	static ERigMetaDataNameSpace Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static bool CONSTR_Foot_ResolveConnector_4_SkipSocket = true;
	static ERigVMTransformSpace Is_Right_Side_v2_GetTransform_1_Space = (ERigVMTransformSpace)0;
	static ERigElementType RigVMModel_Connector_Event_Graph___CollectionNameSearchArray_1_1_TypeToSearch = (ERigElementType)0;
	static ERigMetaDataNameSpace Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigVMTransformSpace Forward_Reverse_Foot_RigUnit_SetTransform_Space = (ERigVMTransformSpace)0;
	static bool Is_Right_Side_v2_GetTransform_1_bInitial = true;
	static ERigSwitchParentMode RigVMModel_Backwards_Solve_Graph___SwitchParent_Mode = (ERigSwitchParentMode)0;
	static bool LocalVariableDefault__Is_Right_Side_v2_is_on_right = true;
	static ERigMetaDataNameSpace Get_Metadata_NameSpace = (ERigMetaDataNameSpace)0;
	static bool Add_Null_Above_HierarchyGetParent_bDefaultParent = true;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace CONSTR_Foot_b1422c97_fc2d07e7_Literals

// Work memory for CONSTR_Foot_b1422c97_fc2d07e7.
USTRUCT()
struct FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_Work() = default;

	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 656).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_656;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 662).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_662;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 678).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_678;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 686).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_686;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 691).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_691;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 703).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_703;
	// Inner callable work memory for Set_Offset_Transform_from_Current_14cb2555_98b66504 (callsite at instruction 724).
	FRigUnit_Set_Offset_Transform_from_Current_14cb2555_98b66504_Work Set_Offset_Transform_from_Current_14cb2555_98b66504_Work_724;
	// Inner callable work memory for Setup_Reverse_Foot_b3c5fedb_b85aad4f (callsite at instruction 731).
	FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_Work Setup_Reverse_Foot_b3c5fedb_b85aad4f_Work_731;
	// Inner callable work memory for Scale_Module_Controls_08834c22_8d4cb142 (callsite at instruction 746).
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142_Work Scale_Module_Controls_08834c22_8d4cb142_Work_746;
	// Inner callable work memory for Color_Module_Controls_d3c16e96_6ff05409 (callsite at instruction 763).
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409_Work Color_Module_Controls_d3c16e96_6ff05409_Work_763;
	// Inner callable work memory for Set_Offset_Transform_from_Current_14cb2555_98b66504 (callsite at instruction 767).
	FRigUnit_Set_Offset_Transform_from_Current_14cb2555_98b66504_Work Set_Offset_Transform_from_Current_14cb2555_98b66504_Work_767;

	FTransform CONSTR_Foot_GetTransform_3_1_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_3_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_4_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_7_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_AimBoneMath_Result = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_6_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_5_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_2_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_1_Transform = FTransform::Identity;
	FTransform CONSTR_Foot_GetTransform_Transform = FTransform::Identity;
	FRigUnit_AimItem_Target CONSTR_Foot_AimBoneMath_Primary__IO;
	FQuat CONSTR_Foot_Set_Transform_3_1_Value = FQuat::Identity;
	FVector CONSTR_Foot_Set_Transform_Value__IO = FVector::ZeroVector;
	TArray<FCachedRigElement> CONSTR_Foot_HierarchyGetParent_CachedChild;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_1_Bottom_Null;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_1_CachedIndex;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_Control;
	FRigElementKey CONSTR_Foot_ResolveConnector_4_1_Result;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_CachedIndex;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_6_CachedIndex;
	FRigElementKey LocalVariable__CONSTR_Foot_foot_roll_null;
	FRigElementKey CONSTR_Foot_HierarchyAddBone_1_Item;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_2_CachedIndex;
	TArray<FCachedRigElement> CONSTR_Foot_AimBoneMath_SecondaryCachedSpace;
	FRigElementKey LocalVariable__CONSTR_Foot_foot_ik_null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_1_CachedIndex;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_7_CachedIndex;
	FLinearColor CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor = FLinearColor(ForceInitToZero);
	FRigElementKey CONSTR_Foot_HierarchyAddBone_Item;
	FRigElementKey CONSTR_Foot_ResolveConnector_3_2_Result;
	TArray<FCachedRigElement> CONSTR_Foot_AimBoneMath_PrimaryCachedSpace;
	TArray<bool> CONSTR_Foot_AimBoneMath_bIsInitialized;
	FRigElementKey LocalVariable__CONSTR_Foot_heel_bone;
	FRigElementKey LocalVariable__CONSTR_Foot_heel_null;
	FRigElementKey LocalVariable__CONSTR_Foot_foot_control_parent;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_2_Null;
	FRigElementKey CONSTR_Foot_ResolveConnector_4_Result;
	FRigElementKey CONSTR_Foot_ResolveConnector_3_Result;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_CachedIndex;
	FRigElementKey CONSTR_Foot_ResolveConnector_Result;
	FRigElementKey CONSTR_Foot_ResolveConnector_3_3_Result;
	FRigElementKey CONSTR_Foot_ResolveConnector_2_1_Result;
	TArray<FCachedRigElement> CONSTR_Foot_HierarchyGetParent_CachedParent;
	FRigElementKey LocalVariable__CONSTR_Foot_ball_ik_control;
	FRigElementKey LocalVariable__CONSTR_Foot_heel_ik_control;
	FRigElementKey LocalVariable__CONSTR_Foot_ball_fk_control;
	FRigElementKey LocalVariable__CONSTR_Foot_foot_bone;
	FRigElementKey CONSTR_Foot_ResolveConnector_4_2_Result;
	FLinearColor CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor = FLinearColor(ForceInitToZero);
	TArray<FRigElementKey> CONSTR_Foot_RerouteNode_18_Array;
	FRigElementKey CONSTR_Foot_ResolveConnector_3_1_Result;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_3_1_CachedIndex;
	FRigElementKey CONSTR_Foot_HierarchyAddNull_Item;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_3_CachedIndex;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_2_1_Bottom_Null;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_5_CachedIndex;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_2_1_Secondary;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_2_1_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_2_1_Control;
	FRigElementKey CONSTR_Foot_ResolveConnector_1_1_1_1_1_Result;
	FRigElementKey CONSTR_Foot_SpawnControl_Item;
	FLinearColor CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor = FLinearColor(ForceInitToZero);
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_Secondary;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_2_Bottom_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_2_Secondary;
	FRigElementKey LocalVariable__CONSTR_Foot_foot_roll_control;
	FRigElementKey LocalVariable__CONSTR_Foot_tip_null;
	FRigElementKey LocalVariable__CONSTR_Foot_tip_control;
	FRigElementKey LocalVariable__CONSTR_Foot_foot_bk_null;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_1_1_1_1_CachedIndex;
	FRigElementKey LocalVariable__CONSTR_Foot_ball_bone;
	FRigElementKey LocalVariable__CONSTR_Foot_tip_bone;
	TArray<FRigElementKey> CONSTR_Foot_Finalize_Controls_FindItemsWithMetadataTag_3_Items;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_1_Secondary;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_3_CachedIndex;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_3_1_CachedIndex;
	FRigElementKey CONSTR_Foot_ResolveConnector_1_1_1_Result;
	TArray<FCachedRigElement> CONSTR_Foot_ItemExists_CachedIndex;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_1_1_1_2_CachedIndex;
	FRigElementKey CONSTR_Foot_HierarchyAddNull_2_Item;
	TArray<FCachedRigElement> CONSTR_Foot_GetTransform_4_CachedIndex;
	TArray<FRigElementKey> CONSTR_Foot_RerouteNode_11_Array;
	TArray<FRigElementKey> CONSTR_Foot_RerouteNode_23_Array;
	FRigElementKey CONSTR_Foot_HierarchyAddNull_1_Item;
	FRigElementKey CONSTR_Foot_ResolveConnector_1_1_1_1_Result;
	TArray<FCachedRigElement> CONSTR_Foot_Set_Transform_1_1_1_CachedIndex;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_Bottom_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_Secondary;
	FRigElementKey CONSTR_Foot_HierarchyGetParent_Parent;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_Control;
	FRigElementKey CONSTR_Foot_ResolveConnector_1_Result;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_Bottom_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_Bottom_Null;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_Secondary;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_1_1_Control;
	FRigElementKey CONSTR_Foot_Control_Stack_at_Item_Null;
	FName LocalVariable__CONSTR_Foot_prefix = NAME_None;
	FName CONSTR_Foot_Concat_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FName CONSTR_Foot_Concat_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_1_2_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_Concat_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_1_1_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_Concat_1_Result = NAME_None;
	FName CONSTR_Foot_Concat_1_1_2_Concat_Result = NAME_None;
	double CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Local_Scale = 0.0;
	double CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Global_Scale = 0.0;
	float CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value = 0.f;
	bool CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Success = true;
	bool CONSTR_Foot_ItemExists_Exists = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Success = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Success = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Success = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success = true;
	bool CONSTR_Foot_ResolveConnector_1_1_1_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_1_1_1_1_bIsConnected = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Success = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Success = true;
	bool CONSTR_Foot_ResolveConnector_1_bIsConnected = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Success = true;
	bool CONSTR_Foot_ResolveConnector_bIsConnected = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_2_Success = true;
	bool CONSTR_Foot_ResolveConnector_2_1_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_3_2_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_1_1_1_1_1_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_3_3_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_4_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_4_2_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_3_1_bIsConnected = true;
	bool CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Success = true;
	bool CONSTR_Foot_ResolveConnector_3_bIsConnected = true;
	bool CONSTR_Foot_ResolveConnector_4_1_bIsConnected = true;
	bool CONSTR_Foot_Finalize_Controls_Color_Module_Controls_Override = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for CONSTR_Foot_b1422c97_fc2d07e7.
USTRUCT()
struct FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_LazyProperties() = default;

	UPROPERTY()
	float True_214_1 = 0.f;
	UPROPERTY()
	float False_214_2 = 0.f;
	UPROPERTY()
	FRigElementKey True_336_1;
	UPROPERTY()
	FRigElementKey False_336_2;
	UPROPERTY()
	FTransform True_397_1 = FTransform::Identity;
	UPROPERTY()
	FTransform False_397_2 = FTransform::Identity;
	UPROPERTY()
	float False_264_2 = 0.f;
	UPROPERTY()
	float True_185_1 = 0.f;
	UPROPERTY()
	float False_185_2 = 0.f;
	UPROPERTY()
	FName True_357_1 = NAME_None;
	UPROPERTY()
	FName False_357_2 = NAME_None;
	UPROPERTY()
	FLinearColor True_554_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_554_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_559_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_559_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_564_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_564_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool False_952_2 = true;
	UPROPERTY()
	bool False_1071_2 = true;
};

// Dispatch properties for CONSTR_Foot_b1422c97_fc2d07e7.
USTRUCT()
struct FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties() = default;

	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayIterator_000_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayIterator_000_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_000_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_000_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_000_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_003_Condition = true;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_003_True = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_003_False = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_003_Result = 0.f;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_010_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayClone_010_Clone;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayRemove_011_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayRemove_011_Index = 0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReverse_012_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_013_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_013_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_013_Result = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_016_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_016_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_016_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_016_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_016_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_016_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_004_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_004_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_004_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_004_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_017_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_017_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_017_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_005_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_005_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_005_Result = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_006_Condition = true;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_006_True = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_006_False = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_006_Result = FTransform::Identity;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_019_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_019_Num = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_007_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_007_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_007_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_007_Result = FVector::ZeroVector;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_020_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_020_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_020_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_014_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_014_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_014_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_008_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_008_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_008_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_008_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_021_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_021_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_021_Default = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_021_Value = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_021_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_009_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_009_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_009_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_009_Result = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_022_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_022_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_022_Default = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_022_Value = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_022_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_026_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_026_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_026_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_026_Success = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayMake_027_Values;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayMake_027_Array;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_023_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_023_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_023_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_023_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_023_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_015_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_015_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_015_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_024_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_024_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_024_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_024_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_024_Found = true;
	UPROPERTY()
	TArray<FName> Invoke_RigVMDispatch_ArrayIterator_001_Array;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_001_Element = NAME_None;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_001_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_001_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_001_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_018_A = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_018_B = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_018_Result = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_028_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_028_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_028_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_028_Cache;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_028_Default = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_028_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_028_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_025_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_025_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_025_Default = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_025_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_025_Found = true;
};

// Nativized callable: /ControlRigModules/Modules58/Foot.Foot_C:CONSTR Foot
// No NativizedCallableHash on purpose. The hash is what lets the compiler substitute this struct
// into a bytecode VM, and that path cannot yet hand it a promoted external variable - it would
// pass private work memory instead of the caller's storage. Generated C++ calls StaticExecute
// directly and never consults the hash, so it is unaffected; bytecode VMs keep compiling this
// function inline, where external variables already resolve. Restore the hash once the
// substitution path can bind them.
USTRUCT(meta=(DisplayName="CONSTR_Foot (Nativized)"))
struct FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7 : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Ball_FK_Settings;
	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Ball_IK_Settings;
	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Foot_BK_Settings;
	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Foot_Roll_Settings;
	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Heel_IK_Settings;
	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Tip_Settings;
	UPROPERTY(meta=(Input))
	FRigElementKey Ball_Bone_Connector;
	UPROPERTY(meta=(Input))
	FRigElementKey Foot_Bone_Connector;
	UPROPERTY(meta=(Input))
	FRigElementKey Parent_Control_Connector;

	// External variables. Passed in because this callable has no Context to read them
	// through. ExternalVariable makes each one a mutable input - passed as T& rather than
	// const T& - so a write lands on the caller's storage instead of a copy.
	UPROPERTY(meta=(Input, ExternalVariable="Module Settings"))
	FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized Nativized_Variable_Module_Settings;
	UPROPERTY(meta=(Input, ExternalVariable="foot bk control"))
	FRigElementKey Nativized_Variable_foot_bk_control;
	UPROPERTY(meta=(Input, ExternalVariable="Effector Null"))
	FRigElementKey Nativized_Variable_Effector_Null;
	UPROPERTY(meta=(Input, ExternalVariable="Foot Control"))
	FRigElementKey Nativized_Variable_Foot_Control;
	UPROPERTY(meta=(Input, ExternalVariable="Foot Control Metadata Found"))
	bool Nativized_Variable_Foot_Control_Metadata_Found = true;
	UPROPERTY(meta=(Input, ExternalVariable="FK Parent"))
	FRigElementKey Nativized_Variable_FK_Parent;

	UPROPERTY(meta=(Hidden))
	FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_Work Work;

	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_X(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_X(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Y(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Y(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Z(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Z(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FRotator_Yaw(const FRotator& Value_0);
	UE_API static double& Resolve_PropertyPath_FRotator_Yaw(FRotator& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FRotator_Pitch(const FRotator& Value_0);
	UE_API static double& Resolve_PropertyPath_FRotator_Pitch(FRotator& Value_0);
	UE_API static const double& Resolve_PropertyPath_FRotator_Roll(const FRotator& Value_0);
	UE_API static double& Resolve_PropertyPath_FRotator_Roll(FRotator& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const double& Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static double& Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const bool& Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static bool& Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static float& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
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

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 4230809575u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

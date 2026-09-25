// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#pragma once

#include <RigVMCore/RigVMCore.h>
#include <RigVMModule.h>
#include <Units/Hierarchy/RigUnit_ProjectTransformToNewParent.h>
#include <Units/Hierarchy/RigUnit_SetTransform.h>
#include <RigVMFunctions/Execution/RigVMFunction_Sequence.h>
#include <RigVMFunctions/Math/RigVMFunction_MathBool.h>
#include <Units/Hierarchy/RigUnit_SetControlVisibility.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <RigVMFunctions/RigVMFunction_ControlFlow.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <ControlRigSplineUnits.h>
#include <Units/Debug/RigUnit_DebugTransform.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TransformConstraint.h>
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <Units/Execution/RigUnit_Hierarchy.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugTransform.h>
#include <RigVMFunctions/RigVMFunction_String.h>
#include <RigVMFunctions/Math/RigVMFunction_MathFloat.h>
#include <Units/Hierarchy/RigUnit_BoneName.h>
#include <RigVMFunctions/Math/RigVMFunction_MathVector.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <RigVMFunctions/Math/RigVMFunction_MathDouble.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Hierarchy/RigUnit_ControlChannel.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"
#include "Nativized/Parent_ab59ad2c_487d523a_NativizedFn.h"
#include "Nativized/SplineIK_523edc0b_8a005271_NativizedFn.h"
#include "Project_to_New_Parents_71a52686_0f5bffa2_NativizedFn.h"
#include "Set_IKFK_Visibility_2cfc91e6_34b5fc0e_NativizedFn.h"

#include "FWD_Neck_a82a5929_01f27ec6_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for FWD_Neck_a82a5929_01f27ec6. Initialized lazily on first execute.
namespace FWD_Neck_a82a5929_01f27ec6_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_Neck_Control_Stack_at_Item_2_Secondary_Settings;
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_Neck_Control_Stack_at_Item_Secondary_Settings;
	static FRigUnit_FitChainToCurve_DebugSettings SplineIK_FitChainToSplineCurveItemArray_1_DebugSettings;
	static FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	static FRigUnit_AimBone_DebugSettings SplineIK_AimBoneMath_DebugSettings;
	static FTransform SplineIK_DebugTransformMutableItemSpace_2_WorldOffset = FTransform::Identity;
	static FRigUnit_AimItem_Target SplineIK_AimBoneMath_Secondary;
	static FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	static FControlRigSpline LocalVariableDefault__SplineIK_local_spline;
	static FVector FWD_Neck_SplineIK_0_Secondary_Spline_Direction = FVector::ZeroVector;
	static FVector FWD_Neck_SplineIK_0_Primary_Axis = FVector::ZeroVector;
	static FVector CONSTR_Neck_Create_Bone_Chain_Secondary_Axis = FVector::ZeroVector;
	static FVector SplineIK_FitChainToSplineCurveItemArray_1_SecondaryAxis = FVector::ZeroVector;
	static FVector FWD_Neck_SplineIK_0_Up_Axis = FVector::ZeroVector;
	static TArray<FRigUnit_FitChainToCurve_Rotation> SplineIK_FitChainToSplineCurveItemArray_1_Rotations;
	static FRigElementKey ResolveConnector_7_1_Connector;
	static TArray<FTransform> LocalVariableDefault__SplineIK_template_transforms;
	static FRigElementKey ConstructionGraph___CONSTR_Neck_Neck_Start_Connector;
	static FRigElementKey LocalVariableDefault__Find_first_in_Hierarchy_found_item;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_1_Search_for;
	static TArray<FVector> LocalVariableDefault__SplineIK_offset_positions;
	static TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	static FRigElementKey ConstructionGraph___CONSTR_Neck_Parent_Control_Connector;
	static FRigElementKey ConstructionGraph___CONSTR_Neck_Head_Connector;
	static TArray<FVector> LocalVariableDefault__SplineIK_aim_transforms;
	static FRigElementKey SplineIK_DebugTransformMutableItemSpace_2_Space;
	static FString Set_IKFK_Visibility_SetControlVisibility_2_Pattern;
	static FRigElementKey RigVMModel_Connector_Event_Graph___ResolveConnector_2_Connector;
	static TArray<FConstraintParent> SplineIK_ParentConstraint_Parents;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_control;
	static FRigElementKey FWD_Neck_ProjectTransformToNewParent_1_OldParent;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore;
	static TArray<FRigElementKey> FWD_Neck_Set_IKFK_Visibility_IK_Controls;
	static FLinearColor SplineIK_DrawControlRigSpline_1_Color = FLinearColor(ForceInitToZero);
	static TArray<FConstraintParent> FWD_Neck_ParentConstraint_Parents;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static TArray<FRigElementKey> FWD_Neck_Get_Module_Metadata_2_2_Default;
	static FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Default;
	static TArray<FRigElementKey> FWD_Neck_SplineIK_0_Controls;
	static FName FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Name = NAME_None;
	static FName FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Name = NAME_None;
	static FName FWD_Neck_FindItemsWithMetadataTag_Tag = NAME_None;
	static FName FWD_Neck_Get_Module_Metadata_2_2_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName CONSTR_Neck_SpawnAnimationChannel_2_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	static FName FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_Module_Metadata_Name = NAME_None;
	static FName CONSTR_Neck_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	static FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	static FName FWD_Neck_Get_Module_Metadata_1_Name = NAME_None;
	static FName FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Name = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_1_Name = NAME_None;
	static FName Set_Closest_Bone_Set_Metadata_Name = NAME_None;
	static FName CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	static FName CONSTR_Neck_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_2_B = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Control_Stack_at_Position_SetMetadataTag_Tag = NAME_None;
	static FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName CONSTR_Neck_Format_Name_Concat_4_Concat_4_2_B = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName CONSTR_Neck_Control_Stack_at_Item_1_Name = NAME_None;
	static FName CONSTR_Neck_Format_Name_1_Concat_4_Concat_4_B = NAME_None;
	static FName CONSTR_Neck_Add_Null_Below_New_Suffix = NAME_None;
	static FName CONSTR_Neck_Control_Stack_at_Item_1_Null_Suffix = NAME_None;
	static FName CONSTR_Neck_Control_Stack_at_Item_Null_Suffix = NAME_None;
	static FName CONSTR_Neck_Concat_B = NAME_None;
	static FName CONSTR_Neck_SetMetadataTag_2_Tag = NAME_None;
	static FName CONSTR_Neck_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = NAME_None;
	static FName CONSTR_Neck_SetMetadataTag_1_Tag = NAME_None;
	static FName CONSTR_Neck_Create_Bone_Chain_Optional_Suffix = NAME_None;
	static FName CONSTR_Neck_HierarchyAddNull_Name = NAME_None;
	static FName Color_Module_Controls_Get_Module_Metadata_4_1_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FTransformFilter SplineIK_ParentConstraint_1_Filter;
	static FTransformFilter SplineIK_ParentConstraint_Filter;
	static FRigVMDebugDrawSettings SplineIK_DebugTransformMutableItemSpace_2_DebugDrawSettings;
	static double Axis_to_Bool_Greater_B = 0.0;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 0;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static float ColorizeControls_MathFloatGreater_B = 0.f;
	static float LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = 0.f;
	static int32 SplineIK_MathIntSub_B = 0;
	static float LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 0.f;
	static int32 SplineIK_DrawControlRigSpline_1_Detail = 0;
	static int32 SplineIK_ArrayGetAtIndex_2_Index = 0;
	static float Orient_Bones_Interpolate_T = 0.f;
	static float SplineIK_DebugTransformMutableItemSpace_2_Thickness = 0.f;
	static float SplineIK_DebugTransformMutableItemSpace_2_Scale = 0.f;
	static int32 FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index = 0;
	static float Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 0.f;
	static int32 FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Index = 0;
	static float Parent_Set_Transform_Weight = 0.f;
	static int32 SplineIK_MathIntLess_B = 0;
	static float SplineIK_ControlRigSplineFromPoints_1_Compression = 0.f;
	static int32 SplineIK_FitChainToSplineCurveItemArray_1_SamplingPrecision = 0;
	static FRigUnit_ParentConstraint_AdvancedSettings FWD_Neck_ParentConstraint_AdvancedSettings;
	static FRigUnit_ParentConstraint_AdvancedSettings SplineIK_ParentConstraint_AdvancedSettings;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static bool Parent_ProjectTransformToNewParent_bChildInitial = true;
	static bool Control_Stack_at_Position_Set_Transform_1_bInitial = true;
	static ERigVMTransformSpace Control_Stack_at_Position_SpawnControl_OffsetSpace = (ERigVMTransformSpace)0;
	static ERigUnitDebugTransformMode SplineIK_DebugTransformMutableItemSpace_2_Mode = (ERigUnitDebugTransformMode)0;
	static EControlRigCurveAlignment SplineIK_FitChainToSplineCurveItemArray_1_Alignment = (EControlRigCurveAlignment)0;
	static ERigControlLayeredCombineMode CONSTR_Neck_SpawnAnimationChannel_2_LayeredCombineMode = (ERigControlLayeredCombineMode)0;
	static ERigVMAnimEasingType SplineIK_FitChainToSplineCurveItemArray_1_RotationEaseType = (ERigVMAnimEasingType)0;
	static bool Axis_to_Bool_If_2_False = true;
	static EControlRigCurveAlignment SplineIK_FitChainToSplineCurveItemArray_Alignment = (EControlRigCurveAlignment)0;
	static ERigMetaDataNameSpace Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static EControlRigVectorKind CONSTR_Neck_Create_Bone_Chain_Kind = (EControlRigVectorKind)0;
	static bool Project_to_New_Parents_SetTransform_10_1_1_1_2_1_bInitial = true;
	static ERigElementType RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Type_to_Search = (ERigElementType)0;
	static FRigUnit_HierarchyAddAnimationChannelEmptyLimitSettings CONSTR_Neck_SpawnAnimationChannel_2_LimitsEnabled;
	static ERigVMTransformSpace Parent_Set_Transform_Space = (ERigVMTransformSpace)0;
	static bool Parent_Set_Transform_bInitial = true;
	static ERigMetaDataNameSpace FWD_Neck_FindItemsWithMetadataTag_NameSpace = (ERigMetaDataNameSpace)0;
	static ESplineType FWD_Neck_SplineIK_0_Spline_Mode = (ESplineType)0;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace FWD_Neck_a82a5929_01f27ec6_Literals

// Work memory for FWD_Neck_a82a5929_01f27ec6.
USTRUCT()
struct FRigUnit_FWD_Neck_a82a5929_01f27ec6_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_FWD_Neck_a82a5929_01f27ec6_Work() = default;

	// Inner callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 149).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_149;
	// Inner callable work memory for SplineIK_523edc0b_8a005271 (callsite at instruction 171).
	FRigUnit_SplineIK_523edc0b_8a005271_Work SplineIK_523edc0b_8a005271_Work_171;
	// Inner callable work memory for Project_to_New_Parents_71a52686_0f5bffa2 (callsite at instruction 173).
	FRigUnit_Project_to_New_Parents_71a52686_0f5bffa2_Work Project_to_New_Parents_71a52686_0f5bffa2_Work_173;
	// Inner callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 189).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_189;
	// Inner callable work memory for Set_IKFK_Visibility_2cfc91e6_34b5fc0e (callsite at instruction 194).
	FRigUnit_Set_IKFK_Visibility_2cfc91e6_34b5fc0e_Work Set_IKFK_Visibility_2cfc91e6_34b5fc0e_Work_194;
	// Inner callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 199).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_199;
	// Inner callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 213).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_213;
	// Inner callable work memory for Parent_ab59ad2c_487d523a (callsite at instruction 235).
	FRigUnit_Parent_ab59ad2c_487d523a_Work Parent_ab59ad2c_487d523a_Work_235;

	FTransform FWD_Neck_ProjectTransformToNewParent_1_1_Transform = FTransform::Identity;
	FTransform FWD_Neck_ProjectTransformToNewParent_1_Transform = FTransform::Identity;
	FQuat FWD_Neck_Set_Transform_1_1_Value = FQuat::Identity;
	FQuat FWD_Neck_Set_Transform_1_Value = FQuat::Identity;
	FControlRigSpline FWD_Neck_SplineIK_0_Output_Spline;
	TArray<FRigElementKey> FWD_Neck_FindItemsWithMetadataTag_Items;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element;
	TArray<FRigElementKey> FWD_Neck_Get_Module_Metadata_2_2_Value;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element;
	FRigElementKey FWD_Neck_HierarchyGetParent_Parent;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_CachedParent;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_2_Element;
	TArray<FCachedRigElement> FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Cache;
	FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Value;
	TArray<FRigElementKey> FWD_Neck_SplineIK_0_Controls__IO;
	TArray<FCachedRigElement> FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Cache;
	FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Value;
	TArray<FRigElementKey> FWD_Neck_Get_Module_Metadata_2_Value;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element;
	TArray<FRigElementKey> FWD_Neck_SplineIK_0_Bones__IO;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_Element;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_1_1_Element;
	TArray<FRigElementKey> FWD_Neck_Get_Module_Metadata_2_1_Value;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Element;
	TArray<FCachedRigElement> FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Cache;
	FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Value;
	TArray<FConstraintParent> FWD_Neck_ParentConstraint_Parents__IO;
	TArray<FCachedRigElement> FWD_Neck_ParentConstraint_ChildCache;
	TArray<TArray<FCachedRigElement>> FWD_Neck_ParentConstraint_ParentCaches;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element;
	FRigElementKey FWD_Neck_HierarchyGetParent_2_1_Parent;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_CachedParent;
	TArray<FCachedRigElement> FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Cache;
	FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Value;
	FRigElementKey FWD_Neck_HierarchyGetParent_2_Parent;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_CachedParent;
	TArray<FRigElementKey> FWD_Neck_Set_IKFK_Visibility_IK_Controls__IO;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element;
	TArray<FCachedRigElement> FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Cache;
	FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Value;
	FRigElementKey FWD_Neck_HierarchyGetParent_2_1_1_Parent;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_1_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_1_CachedParent;
	FRigElementKey FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Value;
	TArray<FCachedRigElement> FWD_Neck_ProjectTransformToNewParent_1_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_ProjectTransformToNewParent_1_CachedOldParent;
	TArray<FCachedRigElement> FWD_Neck_ProjectTransformToNewParent_1_CachedNewParent;
	TArray<FCachedRigElement> FWD_Neck_Set_Transform_1_CachedIndex;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element;
	FRigElementKey FWD_Neck_HierarchyGetParent_2_1_2_Parent;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_2_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_2_CachedParent;
	FRigElementKey FWD_Neck_HierarchyGetParent_2_1_1_2_Parent;
	TArray<FCachedRigElement> FWD_Neck_ProjectTransformToNewParent_1_1_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_ProjectTransformToNewParent_1_1_CachedOldParent;
	TArray<FCachedRigElement> FWD_Neck_ProjectTransformToNewParent_1_1_CachedNewParent;
	TArray<FCachedRigElement> FWD_Neck_Set_Transform_1_1_CachedIndex;
	TArray<FRigElementKey> FWD_Neck_Get_Module_Metadata_Value;
	FRigElementKey FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Element;
	TArray<FRigElementKey> FWD_Neck_Get_Module_Metadata_1_Value;
	FRigElementKey FWD_Neck_At_1_Element;
	TArray<FCachedRigElement> FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Cache;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_1_2_CachedChild;
	TArray<FCachedRigElement> FWD_Neck_HierarchyGetParent_2_1_1_2_CachedParent;
	FName FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	FName FWD_Neck_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	FName FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
	FName FWD_Neck_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName FWD_Neck_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FName FWD_Neck_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	int32 FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Index = 0;
	int32 FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Count = 0;
	float FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio = 0.f;
	int32 FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Index = 0;
	int32 FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Count = 0;
	float FWD_Neck_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio = 0.f;
	bool FWD_Neck_Get_Module_Metadata_2_2_Found = true;
	bool FWD_Neck_DISPATCH_RigDispatch_GetMetadata_3_Found = true;
	bool FWD_Neck_DISPATCH_RigDispatch_GetMetadata_2_Found = true;
	bool FWD_Neck_Get_Module_Metadata_2_1_Found = true;
	bool FWD_Neck_Get_Module_Metadata_2_Found = true;
	bool FWD_Neck_DISPATCH_RigDispatch_GetMetadata_Found = true;
	bool FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_Found = true;
	bool FWD_Neck_DISPATCH_RigDispatch_GetMetadata_1_1_Found = true;
	bool FWD_Neck_Get_Module_Metadata_Found = true;
	bool FWD_Neck_DISPATCH_RigDispatch_GetMetadata_4_Found = true;
	bool FWD_Neck_Get_Module_Metadata_1_Found = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for FWD_Neck_a82a5929_01f27ec6.
USTRUCT()
struct FRigUnit_FWD_Neck_a82a5929_01f27ec6_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_FWD_Neck_a82a5929_01f27ec6_LazyProperties() = default;

	UPROPERTY()
	bool True_19_1 = true;
	UPROPERTY()
	bool True_30_1 = true;
	UPROPERTY()
	FRigElementKey True_311_1;
	UPROPERTY()
	FRigElementKey False_311_2;
	UPROPERTY()
	FName True_432_1 = NAME_None;
	UPROPERTY()
	FName False_432_2 = NAME_None;
	UPROPERTY()
	FRigElementKey True_446_1;
	UPROPERTY()
	FRigElementKey False_446_2;
	UPROPERTY()
	FRigElementKey True_793_1;
	UPROPERTY()
	FRigElementKey False_793_2;
	UPROPERTY()
	FName True_332_1 = NAME_None;
	UPROPERTY()
	FName False_332_2 = NAME_None;
	UPROPERTY()
	FTransform True_341_1 = FTransform::Identity;
	UPROPERTY()
	FTransform False_341_2 = FTransform::Identity;
	UPROPERTY()
	FVector True_366_1 = FVector::ZeroVector;
	UPROPERTY()
	FLinearColor True_622_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_622_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_627_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_627_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_632_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_632_2 = FLinearColor(ForceInitToZero);
};

// Dispatch properties for FWD_Neck_a82a5929_01f27ec6.
USTRUCT()
struct FRigUnit_FWD_Neck_a82a5929_01f27ec6_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_FWD_Neck_a82a5929_01f27ec6_DispatchProperties() = default;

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
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_Result = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_011_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_011_Num = 0;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_013_Array;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_013_Clone;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayGetNum_012_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_012_Num = 0;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArraySetNum_014_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetNum_014_Num = 0;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayIterator_001_Array;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_ArrayIterator_001_Element = FTransform::Identity;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_001_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_001_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_001_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArraySetAtIndex_015_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetAtIndex_015_Index = 0;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_ArraySetAtIndex_015_Element = FVector::ZeroVector;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_016_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_016_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_016_Result = true;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayGetAtIndex_004_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_004_Index = 0;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_ArrayGetAtIndex_004_Element = FVector::ZeroVector;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_019_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_019_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_019_Default;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_019_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_019_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_024_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_024_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_024_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_024_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_024_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_024_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_024_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_026_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_026_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_026_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_026_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_026_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_026_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_006_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_006_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_006_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_006_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_028_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_028_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_028_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_007_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_007_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_007_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_007_Result = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_008_Condition = true;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_008_True = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_008_False = FTransform::Identity;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_If_008_Result = FTransform::Identity;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_009_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_009_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_009_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_009_Result = FVector::ZeroVector;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReset_029_Array;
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
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_032_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_032_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_032_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_017_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_017_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_017_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_020_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_020_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_020_Default = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_020_Value = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_020_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_010_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_010_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_010_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_010_Result = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_021_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_021_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_021_Default = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_021_Value = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_021_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_033_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_033_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_SetModuleMetadata_033_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_033_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_034_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_034_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_034_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_034_Success = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_027_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_027_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_027_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_027_Cache;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_027_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_027_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_022_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_022_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_022_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_022_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_022_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_018_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_018_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_018_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_023_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_023_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_023_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_023_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_023_Found = true;
	UPROPERTY()
	TArray<FName> Invoke_RigVMDispatch_ArrayIterator_002_Array;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_002_Element = NAME_None;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_002_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_002_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_002_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_002_BlockToRun = NAME_None;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_025_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_025_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_025_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_025_Cache;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_025_Default = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_025_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_025_Found = true;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayClone_4590_Array;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayClone_4590_Clone;
};

// Nativized callable: /ControlRigModules/Modules58/Neck.Neck_C:FWD Neck
USTRUCT(meta=(NativizedCallableHash="4048131828", DisplayName="FWD_Neck (Nativized)"))
struct FRigUnit_FWD_Neck_a82a5929_01f27ec6 : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> FK_Controls;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> Bones;
	UPROPERTY(meta=(Input))
	FRigElementKey IK_Control;
	UPROPERTY(meta=(Input))
	bool FK_or_IK = true;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> Children;
	UPROPERTY(meta=(Input))
	bool Local = true;
	UPROPERTY(meta=(Input))
	bool Stretch = true;
	UPROPERTY(meta=(Input))
	bool Attach_Skeleton = true;

	UPROPERTY(meta=(Hidden))
	FRigUnit_FWD_Neck_a82a5929_01f27ec6_Work Work;

	UE_API static const FVector& Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__3(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__3(TArray<FRigElementKey>& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0);
	UE_API static const EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0);
	UE_API static EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_X(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_X(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Y(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Y(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Z(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Z(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0);
	UE_API static const float& Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0);
	UE_API static float& Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0);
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
	UE_API static const FName& Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FName& Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 32669382u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

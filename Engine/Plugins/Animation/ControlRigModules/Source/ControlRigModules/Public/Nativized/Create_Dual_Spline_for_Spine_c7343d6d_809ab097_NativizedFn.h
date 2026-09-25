// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#pragma once

#include <RigVMCore/RigVMCore.h>
#include <RigVMModule.h>
#include <Units/Execution/RigUnit_Hierarchy.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <RigVMFunctions/Execution/RigVMFunction_Sequence.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <RigVMFunctions/RigVMFunction_ControlFlow.h>
#include <Units/Hierarchy/RigUnit_SetTransform.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugTransform.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <RigVMFunctions/Math/RigVMFunction_MathBool.h>
#include <RigVMFunctions/Math/RigVMFunction_MathVector.h>
#include <RigVMFunctions/Math/RigVMFunction_MathFloat.h>
#include <ControlRigSplineUnits.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <RigVMFunctions/RigVMFunction_String.h>
#include <Units/Debug/RigUnit_DebugTransform.h>
#include <Units/Highlevel/Hierarchy/RigUnit_TransformConstraint.h>
#include <Units/Hierarchy/RigUnit_BoneName.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <RigVMFunctions/Math/RigVMFunction_MathDouble.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <RigVMFunctions/Execution/RigVMFunction_ForLoop.h>
#include <Units/Hierarchy/RigUnit_ProjectTransformToNewParent.h>
#include <Units/Hierarchy/RigUnit_SetControlVisibility.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Hierarchy/RigUnit_ControlChannel.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"

#include "Create_Dual_Spline_for_Spine_c7343d6d_809ab097_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for Create_Dual_Spline_for_Spine_c7343d6d_809ab097. Initialized lazily on first execute.
namespace Create_Dual_Spline_for_Spine_c7343d6d_809ab097_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings;
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings;
	static FRigUnit_FitChainToCurve_DebugSettings Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_DebugSettings;
	static FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	static FRigUnit_AimBone_DebugSettings Create_Dual_Spline_for_Spine_AimBoneMath_DebugSettings;
	static FTransform Control_Stack_at_Position_SpawnControl_1_OffsetTransform = FTransform::Identity;
	static FRigUnit_AimItem_Target Create_Dual_Spline_for_Spine_AimBoneMath_Secondary;
	static FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	static FVector CONSTR_SpineLimb_TransformFromControlRigSpline_UpVector = FVector::ZeroVector;
	static FVector Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector::ZeroVector;
	static FVector LocalVariableDefault__Orient_Bones_Secondary_Target = FVector::ZeroVector;
	static FControlRigSpline LocalVariableDefault__Create_Dual_Spline_for_Spine_local_spline;
	static FVector CONSTR_SpineLimb_Divide_B = FVector::ZeroVector;
	static TArray<FConstraintParent> FWD_SpineLimb_ParentConstraint_2_Parents;
	static FRigElementKey RigVMModel_Connector_Event_Graph___ResolveConnector_Connector;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static FRigElementKey Control_Stack_at_Position_SpawnControl_Parent;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for;
	static TArray<FConstraintParent> FWD_SpineLimb_ParentConstraint_1_Parents;
	static TArray<FName> RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Ignore;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_control;
	static FRigElementKey LocalVariableDefault__Find_first_in_Hierarchy_found_item;
	static FRigElementKey FWD_SpineLimb_ResolveConnector_1_Connector;
	static FRigElementKey ResolveConnector_1_1_Connector;
	static TArray<FVector> SplineThrough4Points_ControlRigSplineFromPoints_Points;
	static FRigElementKey CONSTR_SpineLimb_ResolveConnector_3_Connector;
	static FString Set_IKFK_Visibility_SetControlVisibility_2_Pattern;
	static FString CONSTR_SpineLimb_Create_Socket_at_Metadata_1_1_Description;
	static TArray<FName> CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Ignore;
	static TArray<FVector> LocalVariableDefault__Compute_Spline_Positions_Positions;
	static TArray<FName> CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Search_for;
	static FRigElementKey Create_Dual_Spline_for_Spine_DebugTransformMutableItemSpace_2_Space;
	static TArray<FName> CONSTR_SpineLimb_Find_first_in_Hierarchy_2_1_Ignore;
	static TArray<FName> CONSTR_SpineLimb_Find_first_in_Hierarchy_2_1_Search_for;
	static FString CONSTR_SpineLimb_Create_Socket_at_Metadata_Description;
	static FRigElementKey CONSTR_SpineLimb_ResolveConnector_4_Connector;
	static TArray<FRigElementKey> CONSTR_SpineLimb_Tag_IK_Spine_Controls_Item;
	static FLinearColor Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static TArray<FConstraintParent> FWD_SpineLimb_ParentConstraint_Parents;
	static TArray<FVector> LocalVariableDefault__Generate_Spline_Points_Final_Points;
	static TArray<FTransform> CONSTR_SpineLimb_DrawTransforms_Transforms;
	static FString CONSTR_SpineLimb_Create_Socket_at_Metadata_2_Description;
	static TArray<FRigElementKey> LocalVariableDefault__Create_Bone_Chain_New_Bones;
	static TArray<FConstraintParent> Create_Dual_Spline_for_Spine_ParentConstraint_Parents;
	static TArray<FRigUnit_FitChainToCurve_Rotation> Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_Rotations;
	static TArray<FTransform> LocalVariableDefault__Create_Dual_Spline_for_Spine_template_transforms;
	static TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static FRigElementKey CONSTR_SpineLimb_ResolveConnector_1_1_1_Connector;
	static TArray<FVector> LocalVariableDefault__Create_Dual_Spline_for_Spine_offset_positions;
	static FName Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Name = NAME_None;
	static FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	static FName Control_Stack_at_Position_SetMetadataTag_Tag = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Tag_IK_Spine_Controls_SetMetadataTag_1_Tag = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	static FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_Concat_5_1_Concat_5_1_A = NAME_None;
	static FName CONSTR_SpineLimb_SetMetadataTag_2_2_Tag = NAME_None;
	static FName CONSTR_SpineLimb_HierarchyAddNull_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_2_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Contains_Search = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_1_Module_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_1_1_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_1_2_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_1_2_Name = NAME_None;
	static FName Set_Closest_Bone_Set_Metadata_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName Color_Module_Controls_Get_Module_Metadata_4_1_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_Module_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Set_Module_Metadata_1_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Contains_3_1_Search = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_1_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_Concat_3_A = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_2_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Bone_Chain_Optional_Suffix = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_1_1_Default = NAME_None;
	static FName CONSTR_SpineLimb_Set_Module_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Position_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Position_Control_Suffix = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Position_Null_Suffix = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Item_1_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Item_1_1_1_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Set_Module_Metadata_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_1_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Position_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Concat_A = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_Control_Stack_at_Position_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_3_Default = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Contains_2_Search = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name = NAME_None;
	static FName CONSTR_SpineLimb_Create_Socket_at_Metadata_Metadata_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_3_Name = NAME_None;
	static FName CONSTR_SpineLimb_Set_Module_Metadata_2_1_Name = NAME_None;
	static FName CONSTR_SpineLimb_SpawnAnimationChannel_Name = NAME_None;
	static FName CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_Name = NAME_None;
	static FTransformFilter Create_Dual_Spline_for_Spine_ParentConstraint_Filter;
	static FTransformFilter Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter;
	static double Axis_to_Bool_Greater_B = 0.0;
	static FRigVMDebugDrawSettings DrawTransforms_DebugTransformMutableItemSpace_DebugDrawSettings;
	static double Generate_Spline_Points_SplineThrough3Points_t = 0.0;
	static int32 Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index = 0;
	static int32 Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index = 0;
	static int32 Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_1_Index = 0;
	static float Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 0.f;
	static int32 Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_True = 0;
	static int32 Compute_Spline_Positions_LessEqual_B = 0;
	static float Orient_Bones_Interpolate_T = 0.f;
	static float SplineThrough4Points_ControlRigSplineFromPoints_Compression = 0.f;
	static int32 Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_SamplingPrecision = 0;
	static float Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Scale = 0.f;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static float ColorizeControls_MathFloatGreater_B = 0.f;
	static int32 SplineThrough4Points_ControlRigSplineFromPoints_SamplesPerSegment = 0;
	static float LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = 0.f;
	static float LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 0.f;
	static int32 Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index = 0;
	static float Create_Dual_Spline_for_Spine_DebugTransformMutableItemSpace_2_Thickness = 0.f;
	static float Control_Stack_at_Position_Set_Transform_1_Weight = 0.f;
	static float SplineThrough4Points_b0t1_MathFloatPow_B = 0.f;
	static FRigUnit_ParentConstraint_AdvancedSettings FWD_SpineLimb_ParentConstraint_AdvancedSettings;
	static FRigUnit_ParentConstraint_AdvancedSettings Create_Dual_Spline_for_Spine_ParentConstraint_AdvancedSettings;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static EControlRigVectorKind CONSTR_SpineLimb_Create_Bone_Chain_Kind = (EControlRigVectorKind)0;
	static bool LocalVariable__FunctionLibrary___Find_first_in_Hierarchy_VariableNode_2_Value = true;
	static bool LocalVariableDefault__Find_first_in_Hierarchy_bad_name = true;
	static bool LocalVariableDefault__Find_first_in_Hierarchy_found = true;
	static ERigControlLayeredCombineMode CONSTR_SpineLimb_SpawnAnimationChannel_LayeredCombineMode = (ERigControlLayeredCombineMode)0;
	static ERigUnitDebugTransformMode Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigElementType CONSTR_SpineLimb_CollectionChildrenArray_TypeToSearch = (ERigElementType)0;
	static FRigUnit_HierarchyAddAnimationChannelEmptyLimitSettings CONSTR_SpineLimb_SpawnAnimationChannel_LimitsEnabled;
	static ESplineType SplineThrough4Points_ControlRigSplineFromPoints_SplineMode = (ESplineType)0;
	static bool Control_Stack_at_Position_Set_Transform_1_bInitial = true;
	static bool Add_Null_Above_HierarchyGetParent_bDefaultParent = true;
	static ERigMetaDataNameSpace Create_Socket_at_Metadata_Get_Module_Metadata_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigVMTransformSpace Control_Stack_at_Position_SpawnControl_OffsetSpace = (ERigVMTransformSpace)0;
	static ERigVMTransformSpace Add_Null_Above_GetTransform_1_Space = (ERigVMTransformSpace)0;
	static EControlRigCurveAlignment Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_Alignment = (EControlRigCurveAlignment)0;
	static ERigMetaDataNameSpace Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigVMAnimEasingType Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_RotationEaseType = (ERigVMAnimEasingType)0;
	static EControlRigCurveAlignment Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_Alignment = (EControlRigCurveAlignment)0;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace Create_Dual_Spline_for_Spine_c7343d6d_809ab097_Literals

// Work memory for Create_Dual_Spline_for_Spine_c7343d6d_809ab097.
USTRUCT()
struct FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_Work() = default;


	FTransform Create_Dual_Spline_for_Spine_ArrayIterator_3_Element = FTransform::Identity;
	FTransform Create_Dual_Spline_for_Spine_GetTransform_Transform = FTransform::Identity;
	FTransform Create_Dual_Spline_for_Spine_AimBoneMath_Result = FTransform::Identity;
	FTransform Create_Dual_Spline_for_Spine_GetTransform_1_Transform = FTransform::Identity;
	FRigUnit_AimItem_Target Create_Dual_Spline_for_Spine_AimBoneMath_Primary__IO;
	FControlRigSpline Create_Dual_Spline_for_Spine_ControlRigSplineFromPoints_1_Spline;
	FVector Create_Dual_Spline_for_Spine_ClosestParameterFromControlRigSpline_Position = FVector::ZeroVector;
	FControlRigSpline Create_Dual_Spline_for_Spine_ControlRigSplineFromPoints_Spline;
	FVector Create_Dual_Spline_for_Spine_MathTransformTransformVector_1_Result = FVector::ZeroVector;
	FVector Create_Dual_Spline_for_Spine_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element = FVector::ZeroVector;
	FVector Create_Dual_Spline_for_Spine_PositionFromControlRigSpline_Position = FVector::ZeroVector;
	FRigElementKey Create_Dual_Spline_for_Spine_ArrayGetAtIndex_2_Element;
	TArray<FConstraintParent> Create_Dual_Spline_for_Spine_ParentConstraint_Parents__IO;
	TArray<FTransform> Create_Dual_Spline_for_Spine_GetTransformItemArray_1_Transforms;
	FRigElementKey Create_Dual_Spline_for_Spine_ArrayGetAtIndex_1_Element;
	TArray<FTransform> Create_Dual_Spline_for_Spine_GetTransformItemArray_Transforms;
	TArray<FRigUnit_FitChainToCurve_WorkData> Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_WorkData;
	FRigElementKey Create_Dual_Spline_for_Spine_ArrayIterator_2_Element;
	TArray<FVector> LocalVariable__Create_Dual_Spline_for_Spine_offset_positions;
	TArray<TArray<FCachedRigElement>> Create_Dual_Spline_for_Spine_ParentConstraint_1_ParentCaches;
	TArray<FTransform> LocalVariable__Create_Dual_Spline_for_Spine_template_transforms;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_GetTransform_1_CachedIndex;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_AimBoneMath_PrimaryCachedSpace;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_AimBoneMath_SecondaryCachedSpace;
	TArray<bool> Create_Dual_Spline_for_Spine_AimBoneMath_bIsInitialized;
	TArray<TArray<FCachedRigElement>> Create_Dual_Spline_for_Spine_GetTransformItemArray_1_CachedIndex;
	TArray<TArray<FCachedRigElement>> Create_Dual_Spline_for_Spine_GetTransformItemArray_CachedIndex;
	TArray<FVector> Create_Dual_Spline_for_Spine_RigVMFunction_MathTransformArrayToSRT_Translations;
	TArray<FQuat> Create_Dual_Spline_for_Spine_RigVMFunction_MathTransformArrayToSRT_Rotations;
	TArray<FVector> Create_Dual_Spline_for_Spine_RigVMFunction_MathTransformArrayToSRT_Scales;
	TArray<FRigUnit_FitChainToCurve_WorkData> Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_WorkData;
	FRigElementKey Create_Dual_Spline_for_Spine_ArrayIterator_1_Element;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_GetTransform_CachedIndex;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_SetTransform_CachedIndex;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_ParentConstraint_ChildCache;
	TArray<FVector> LocalVariable__Create_Dual_Spline_for_Spine_aim_transforms;
	TArray<TArray<FCachedRigElement>> Create_Dual_Spline_for_Spine_ParentConstraint_ParentCaches;
	TArray<FConstraintParent> Create_Dual_Spline_for_Spine_ParentConstraint_1_Parents__IO;
	TArray<FCachedRigElement> Create_Dual_Spline_for_Spine_ParentConstraint_1_ChildCache;
	TArray<FTransform> Create_Dual_Spline_for_Spine_GetTransformItemArray_2_Transforms;
	TArray<TArray<FCachedRigElement>> Create_Dual_Spline_for_Spine_GetTransformItemArray_2_CachedIndex;
	FName Create_Dual_Spline_for_Spine_ArrayIterator_3_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_Branch_RigVMUnitNode_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_BranchNode_2_RigVMUnitNode_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_ArrayIterator_1_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_ArrayIterator_2_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_BranchNode_3_RigVMUnitNode_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_Branch_1_RigVMUnitNode_BlockToRun = NAME_None;
	FName Create_Dual_Spline_for_Spine_BranchNode_4_RigVMUnitNode_BlockToRun = NAME_None;
	float Create_Dual_Spline_for_Spine_ArrayIterator_1_Ratio = 0.f;
	float Create_Dual_Spline_for_Spine_ArrayIterator_2_Ratio = 0.f;
	int32 Create_Dual_Spline_for_Spine_ArrayIterator_1_Index = 0;
	int32 Create_Dual_Spline_for_Spine_ArrayIterator_2_Count = 0;
	float Create_Dual_Spline_for_Spine_ArrayIterator_3_Ratio = 0.f;
	int32 Create_Dual_Spline_for_Spine_ArrayIterator_3_Index = 0;
	int32 Create_Dual_Spline_for_Spine_ArrayIterator_1_Count = 0;
	int32 Create_Dual_Spline_for_Spine_MathIntSub_Result = 0;
	int32 Create_Dual_Spline_for_Spine_ArrayIterator_2_Index = 0;
	float Create_Dual_Spline_for_Spine_ClosestParameterFromControlRigSpline_U = 0.f;
	int32 Create_Dual_Spline_for_Spine_DISPATCH_RigVMDispatch_ArrayGetNum_Num = 0;
	int32 Create_Dual_Spline_for_Spine_ArrayIterator_3_Count = 0;
	int32 Create_Dual_Spline_for_Spine_DISPATCH_RigVMDispatch_ArrayGetNum_1_Num = 0;
	int32 Create_Dual_Spline_for_Spine_ArrayGetNum_Num = 0;
	bool Create_Dual_Spline_for_Spine_MathIntEquals_Result = true;
	bool Create_Dual_Spline_for_Spine_MathIntLess_Result = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for Create_Dual_Spline_for_Spine_c7343d6d_809ab097.
USTRUCT()
struct FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_LazyProperties() = default;

	UPROPERTY()
	FRigElementKey True_67_1;
	UPROPERTY()
	FRigElementKey False_67_2;
	UPROPERTY()
	FName True_540_1 = NAME_None;
	UPROPERTY()
	FName False_540_2 = NAME_None;
	UPROPERTY()
	FRigElementKey True_554_1;
	UPROPERTY()
	FRigElementKey False_554_2;
	UPROPERTY()
	FRigElementKey True_1060_1;
	UPROPERTY()
	FRigElementKey False_1060_2;
	UPROPERTY()
	bool True_1261_1 = true;
	UPROPERTY()
	bool True_1272_1 = true;
	UPROPERTY()
	FName True_88_1 = NAME_None;
	UPROPERTY()
	FName False_88_2 = NAME_None;
	UPROPERTY()
	int32 False_258_2 = 0;
	UPROPERTY()
	float True_354_1 = 0.f;
	UPROPERTY()
	FVector True_474_1 = FVector::ZeroVector;
	UPROPERTY()
	FLinearColor True_860_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_860_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_865_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_865_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_870_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_870_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FVector True_960_1 = FVector::ZeroVector;
	UPROPERTY()
	FVector False_960_2 = FVector::ZeroVector;
	UPROPERTY()
	FRigElementKey True_969_1;
	UPROPERTY()
	FRigElementKey False_969_2;
	UPROPERTY()
	FRigElementKey True_1022_1;
	UPROPERTY()
	FRigElementKey False_1022_2;
	UPROPERTY()
	FRigElementKey True_1032_1;
	UPROPERTY()
	FRigElementKey False_1032_2;
};

// Dispatch properties for Create_Dual_Spline_for_Spine_c7343d6d_809ab097.
USTRUCT()
struct FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_DispatchProperties() = default;

	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_000_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_000_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_000_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_000_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_000_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_000_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_001_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_001_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_001_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_001_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_008_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_008_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_008_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_002_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_002_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_002_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_002_Result = NAME_None;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayIterator_009_Array;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_ArrayIterator_009_Element = FTransform::Identity;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_009_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_009_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_009_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_009_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayIterator_010_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayIterator_010_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_010_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_010_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_010_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_010_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FName> Invoke_RigVMDispatch_ArrayIterator_011_Array;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_011_Element = NAME_None;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_011_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_011_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_011_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_011_BlockToRun = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_003_Condition = true;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_If_003_True = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_If_003_False = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_If_003_Result = 0;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArraySetNum_013_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetNum_013_Num = 0;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArraySetAtIndex_016_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetAtIndex_016_Index = 0;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_ArraySetAtIndex_016_Element = FVector::ZeroVector;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_019_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_019_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_019_Result = true;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index = 0;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element = FVector::ZeroVector;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayIterator_012_Array;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_ArrayIterator_012_Element = FVector::ZeroVector;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_012_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_012_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_012_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_012_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_024_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_024_Num = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_004_Condition = true;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_004_True = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_004_False = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_If_004_Result = 0.f;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayMake_026_Values;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayMake_026_Array;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_027_Array;
	UPROPERTY()
	TArray<bool> Invoke_RigVMDispatch_ArrayClone_027_Clone;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_023_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_023_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_023_Element;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_005_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_005_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_005_Result = FVector::ZeroVector;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_028_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_028_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_028_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_028_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_028_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_028_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_028_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReset_029_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayAdd_031_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayAdd_031_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayAdd_031_Index = 0;
	UPROPERTY()
	FString Invoke_RigDispatch_FromString_033_String;
	UPROPERTY()
	FName Invoke_RigDispatch_FromString_033_Result = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_034_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_034_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_034_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_034_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_034_Found = true;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayGetNum_025_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_025_Num = 0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_042_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_042_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_042_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_020_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_020_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_020_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_006_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_006_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_006_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_006_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_035_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_035_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_035_Default = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_035_Value = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_035_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_007_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_007_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_007_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_007_Result = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_036_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_036_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_036_Default = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_036_Value = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_036_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_043_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_043_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_043_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_043_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_044_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_044_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_044_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_044_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_045_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_045_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_SetModuleMetadata_045_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_045_Success = true;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayReset_030_Array;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArraySetNum_014_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetNum_014_Num = 0;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArraySetAtIndex_017_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetAtIndex_017_Index = 0;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_ArraySetAtIndex_017_Element = FTransform::Identity;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_037_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_037_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_037_Default;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_037_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_037_Found = true;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayAdd_032_Array;
	UPROPERTY()
	FTransform Invoke_RigVMDispatch_ArrayAdd_032_Element = FTransform::Identity;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayAdd_032_Index = 0;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_046_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_046_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FTransform> Invoke_RigDispatch_SetModuleMetadata_046_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_046_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_038_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_038_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_038_Default = 0.f;
	UPROPERTY()
	float Invoke_RigDispatch_GetModuleMetadata_038_Value = 0.f;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_038_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayInsert_047_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayInsert_047_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayInsert_047_Element;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_039_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_039_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_039_Default = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_039_Value = NAME_None;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_039_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArraySetNum_015_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetNum_015_Num = 0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArraySetAtIndex_018_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArraySetAtIndex_018_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArraySetAtIndex_018_Element;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_040_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_040_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_040_Default = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_040_Value = true;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_040_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_041_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_041_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FTransform> Invoke_RigDispatch_GetModuleMetadata_041_Default;
	UPROPERTY()
	TArray<FTransform> Invoke_RigDispatch_GetModuleMetadata_041_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_041_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_021_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_021_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_021_Result = true;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayClone_4590_Array;
	UPROPERTY()
	TArray<FVector> Invoke_RigVMDispatch_ArrayClone_4590_Clone;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayClone_4591_Array;
	UPROPERTY()
	TArray<FTransform> Invoke_RigVMDispatch_ArrayClone_4591_Clone;
};

// Nativized callable: /ControlRigModules/Modules58/Spine.Spine_C:Create Dual Spline for Spine
USTRUCT(meta=(NativizedCallableHash="1040632988", DisplayName="Create_Dual_Spline_for_Spine (Nativized)"))
struct FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097 : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> Controls;
	UPROPERTY(meta=(Input))
	TArray<FRigElementKey> Bones;
	UPROPERTY(meta=(Input))
	bool debug = true;
	UPROPERTY(meta=(Input))
	bool Stretch = true;
	UPROPERTY(meta=(Output))
	FControlRigSpline Local_Spline;
	UPROPERTY(meta=(Input))
	FVector Primary_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	FVector Up_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	FVector Secondary_Spline_Direction = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	ESplineType Spline_Mode = (ESplineType)0;
	UPROPERTY(meta=(Input))
	int32 Samples_Per_Segment = 0;
	UPROPERTY(meta=(Output))
	FControlRigSpline Template_Spline;
	UPROPERTY(meta=(Output))
	TArray<FTransform> Orig_Positions;
	UPROPERTY(meta=(Output))
	TArray<FTransform> Positions;

	UPROPERTY(meta=(Hidden))
	FRigUnit_Create_Dual_Spline_for_Spine_c7343d6d_809ab097_Work Work;

	UE_API static const FName& Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FVector__0(const TArray<FVector>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FVector__0(TArray<FVector>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FVector__1(const TArray<FVector>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FVector__1(TArray<FVector>& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_X(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_X(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_TArray_FVector__1_X(const TArray<FVector>& Value_0);
	UE_API static double& Resolve_PropertyPath_TArray_FVector__1_X(TArray<FVector>& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Y(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Y(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_TArray_FVector__1_Y(const TArray<FVector>& Value_0);
	UE_API static double& Resolve_PropertyPath_TArray_FVector__1_Y(TArray<FVector>& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Z(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Z(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_TArray_FVector__1_Z(const TArray<FVector>& Value_0);
	UE_API static double& Resolve_PropertyPath_TArray_FVector__1_Z(TArray<FVector>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FVector__2(const TArray<FVector>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FVector__2(TArray<FVector>& Value_0);
	UE_API static const double& Resolve_PropertyPath_TArray_FVector__2_X(const TArray<FVector>& Value_0);
	UE_API static double& Resolve_PropertyPath_TArray_FVector__2_X(TArray<FVector>& Value_0);
	UE_API static const double& Resolve_PropertyPath_TArray_FVector__2_Y(const TArray<FVector>& Value_0);
	UE_API static double& Resolve_PropertyPath_TArray_FVector__2_Y(TArray<FVector>& Value_0);
	UE_API static const double& Resolve_PropertyPath_TArray_FVector__2_Z(const TArray<FVector>& Value_0);
	UE_API static double& Resolve_PropertyPath_TArray_FVector__2_Z(TArray<FVector>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FVector__3(const TArray<FVector>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FVector__3(TArray<FVector>& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0);
	UE_API static const EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0);
	UE_API static EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FTransform__0_Translation(const TArray<FTransform>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FTransform__0_Translation(TArray<FTransform>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FTransform__1_Translation(const TArray<FTransform>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FTransform__1_Translation(TArray<FTransform>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FTransform__2_Translation(const TArray<FTransform>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FTransform__2_Translation(TArray<FTransform>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_TArray_FTransform__3_Translation(const TArray<FTransform>& Value_0);
	UE_API static FVector& Resolve_PropertyPath_TArray_FTransform__3_Translation(TArray<FTransform>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__3(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__3(TArray<FRigElementKey>& Value_0);
	UE_API static const FName& Resolve_PropertyPath_TArray_FName__0(const TArray<FName>& Value_0);
	UE_API static FName& Resolve_PropertyPath_TArray_FName__0(TArray<FName>& Value_0);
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
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 2157621399u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

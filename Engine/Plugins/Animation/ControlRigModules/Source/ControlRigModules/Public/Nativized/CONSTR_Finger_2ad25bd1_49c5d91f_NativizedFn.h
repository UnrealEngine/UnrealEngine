// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#pragma once

#include <RigVMCore/RigVMCore.h>
#include <RigVMModule.h>
#include <Units/Hierarchy/RigUnit_ProjectTransformToNewParent.h>
#include <Units/Hierarchy/RigUnit_SetTransform.h>
#include <RigVMFunctions/Execution/RigVMFunction_Sequence.h>
#include <Units/Execution/RigUnit_Hierarchy.h>
#include <RigVMFunctions/RigVMFunction_ControlFlow.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathDouble.h>
#include <RigVMFunctions/Math/RigVMFunction_MathBool.h>
#include <RigVMFunctions/Math/RigVMFunction_MathVector.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <RigVMFunctions/RigVMFunction_String.h>
#include <RigVMFunctions/Math/RigVMFunction_MathFloat.h>
#include <Units/Hierarchy/RigUnit_BoneName.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"
#include "Is_Right_Side_v2_85e3406e_ce5c9b65_NativizedFn.h"
#include "Nativized/Create_Bone_Chain_f5195166_52799948_NativizedFn.h"
#include "Nativized/Control_Stack_at_Item_9ba18fc2_dee584a8_NativizedFn.h"
#include "Is_Right_Side_1d128873_23de8821_NativizedFn.h"
#include "Set_Closest_Bone_eb8c7e48_bec72bba_NativizedFn.h"
#include "Nativized/Scale_Module_Controls_08834c22_8d4cb142_NativizedFn.h"
#include "Nativized/Color_Module_Controls_d3c16e96_6ff05409_NativizedFn.h"

#include "CONSTR_Finger_2ad25bd1_49c5d91f_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for CONSTR_Finger_2ad25bd1_49c5d91f. Initialized lazily on first execute.
namespace CONSTR_Finger_2ad25bd1_49c5d91f_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings;
	static FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	static FTransform Control_Stack_at_Position_SpawnControl_1_OffsetTransform = FTransform::Identity;
	static FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	static FVector LocalVariableDefault__Is_Right_Side_vector_pos = FVector::ZeroVector;
	static FVector Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector::ZeroVector;
	static FRigElementKey FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Default;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	static TArray<FRigElementKey> FWD_Finger_Get_Module_Metadata_3_1_Default;
	static FRigElementKey ConstructionGraph___CONSTR_Finger_Proxy_Ctrl_Connector;
	static FRigElementKey ConstructionGraph___CONSTR_Finger_End_Connector;
	static FRigElementKey ConstructionGraph___CONSTR_Finger_Start_Connector;
	static FRigElementKey RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_B;
	static FRigElementKey ConstructionGraph___CONSTR_Finger_Parent_Control_Connector;
	static FRigElementKey RigVMModel_Connector_Event_Graph___ResolveConnector_1_Connector;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_control;
	static FRigElementKey CONSTR_Finger_Item_Item;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static FName FWD_Finger_FindItemsWithMetadataTag_1_Tag = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName FWD_Finger_Get_Module_Metadata_3_1_Name = NAME_None;
	static FName FWD_Finger_Get_Module_Metadata_3_Name = NAME_None;
	static FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName CONSTR_Finger_Concat_B = NAME_None;
	static FName FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FName CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name = NAME_None;
	static FName CONSTR_Finger_Control_Stack_at_Item_1_Null_Suffix = NAME_None;
	static FName Set_Closest_Bone_Set_Metadata_Name = NAME_None;
	static FName CONSTR_Finger_Create_Bone_Chain_Optional_Suffix = NAME_None;
	static FName Color_Module_Controls_Get_Module_Metadata_4_1_Name = NAME_None;
	static FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	static FName FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FRigVMDebugDrawSettings Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_DebugDrawSettings;
	static double LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_1_Value = 0.0;
	static double LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_Value = 0.0;
	static double Is_Right_Side_Greater_B = 0.0;
	static double LocalVariableDefault__CONSTR_Finger_Axis_Pos_or_Neg = 0.0;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static float Orient_Bones_Interpolate_T = 0.f;
	static float LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = 0.f;
	static float Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 0.f;
	static int32 Orient_Bones_Subtract_B = 0;
	static int32 Create_Bone_Chain_RigVMFunction_StringPadInteger_Digits = 0;
	static float ColorizeControls_MathFloatGreater_B = 0.f;
	static float Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 0.f;
	static float LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 0;
	static float LocalVariableDefault__FindClosestBone_closestDistanceSoFar = 0.f;
	static float Parent_Set_Transform_Weight = 0.f;
	static int32 FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index = 0;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = 0;
	static bool Parent_Set_Transform_bInitial = true;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigMetaDataNameSpace Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static bool Axis_to_Bool_If_2_False = true;
	static ERigMetaDataNameSpace FWD_Finger_FindItemsWithMetadataTag_1_NameSpace = (ERigMetaDataNameSpace)0;
	static bool Parent_ProjectTransformToNewParent_bChildInitial = true;
	static bool LocalVariableDefault__Is_Right_Side_is_on_right = true;
	static bool Control_Stack_at_Position_Set_Transform_1_bInitial = true;
	static ERigElementType RigVMModel_Connector_Event_Graph___CollectionChildrenArray_1_1_TypeToSearch = (ERigElementType)0;
	static ERigVMTransformSpace Parent_Set_Transform_Space = (ERigVMTransformSpace)0;
	static EControlRigVectorKind CONSTR_Finger_Create_Bone_Chain_Kind = (EControlRigVectorKind)0;
	static ERigMetaDataNameSpace RigVMModel_Connector_Event_Graph___DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigVMTransformSpace Control_Stack_at_Position_SpawnControl_OffsetSpace = (ERigVMTransformSpace)0;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace CONSTR_Finger_2ad25bd1_49c5d91f_Literals

// Work memory for CONSTR_Finger_2ad25bd1_49c5d91f.
USTRUCT()
struct FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_Work() = default;

	// Inner callable work memory for Is_Right_Side_v2_85e3406e_ce5c9b65 (callsite at instruction 660).
	FRigUnit_Is_Right_Side_v2_85e3406e_ce5c9b65_Work Is_Right_Side_v2_85e3406e_ce5c9b65_Work_660;
	// Inner callable work memory for Create_Bone_Chain_f5195166_52799948 (callsite at instruction 676).
	FRigUnit_Create_Bone_Chain_f5195166_52799948_Work Create_Bone_Chain_f5195166_52799948_Work_676;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 706).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_706;
	// Inner callable work memory for Is_Right_Side_1d128873_23de8821 (callsite at instruction 709).
	FRigUnit_Is_Right_Side_1d128873_23de8821_Work Is_Right_Side_1d128873_23de8821_Work_709;
	// Inner callable work memory for Set_Closest_Bone_eb8c7e48_bec72bba (callsite at instruction 715).
	FRigUnit_Set_Closest_Bone_eb8c7e48_bec72bba_Work Set_Closest_Bone_eb8c7e48_bec72bba_Work_715;
	// Inner callable work memory for Set_Closest_Bone_eb8c7e48_bec72bba (callsite at instruction 718).
	FRigUnit_Set_Closest_Bone_eb8c7e48_bec72bba_Work Set_Closest_Bone_eb8c7e48_bec72bba_Work_718;
	// Inner callable work memory for Scale_Module_Controls_08834c22_8d4cb142 (callsite at instruction 723).
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142_Work Scale_Module_Controls_08834c22_8d4cb142_Work_723;
	// Inner callable work memory for Color_Module_Controls_d3c16e96_6ff05409 (callsite at instruction 740).
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409_Work Color_Module_Controls_d3c16e96_6ff05409_Work_740;

	FVector CONSTR_Finger_Create_Bone_Chain_Secondary_Axis__IO = FVector::ZeroVector;
	FVector CONSTR_Finger_Create_Bone_Chain_Primary_Axis__IO = FVector::ZeroVector;
	FVector CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane = FVector::ZeroVector;
	FRigElementKey CONSTR_Finger_Control_Stack_at_Item_1_Control;
	FRigElementKey CONSTR_Finger_Item_Item__IO;
	TArray<FCachedRigElement> CONSTR_Finger_HierarchyGetParent_CachedParent;
	FRigElementKey CONSTR_Finger_HierarchyGetParent_Parent;
	TArray<FCachedRigElement> CONSTR_Finger_HierarchyGetParent_CachedChild;
	TArray<FRigElementKey> CONSTR_Finger_Finalize_Controls_FindItemsWithMetadataTag_3_Items;
	TArray<FRigElementKey> CONSTR_Finger_Get_Module_Metadata_1_1_1_Value;
	TArray<FRigElementKey> CONSTR_Finger_Get_Module_Metadata_3_1_Value;
	FRigElementKey CONSTR_Finger_Control_Stack_at_Item_1_Null;
	FRigElementKey CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Result;
	TArray<FRigElementKey> CONSTR_Finger_FindItemsWithMetadataTag_Items;
	FRigElementKey CONSTR_Finger_At_Element;
	FLinearColor CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor = FLinearColor(ForceInitToZero);
	FRigElementKey CONSTR_Finger_ResolveConnector_2_Result;
	FRigElementKey CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Element;
	FLinearColor CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor = FLinearColor(ForceInitToZero);
	FLinearColor CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor = FLinearColor(ForceInitToZero);
	TArray<FRigElementKey> CONSTR_Finger_Get_Module_Metadata_3_Value;
	TArray<FRigElementKey> CONSTR_Finger_Create_Bone_Chain_Bones;
	TArray<FCachedRigElement> CONSTR_Finger_HierarchyGetParent_1_CachedParent;
	TArray<FCachedRigElement> CONSTR_Finger_HierarchyGetParent_1_CachedChild;
	FRigElementKey CONSTR_Finger_HierarchyGetParent_1_Parent;
	TArray<TArray<FCachedRigElement>> CONSTR_Finger_GetTransformItemArray_1_CachedIndex;
	TArray<FTransform> CONSTR_Finger_GetTransformItemArray_1_Transforms;
	TArray<FRigElementKey> CONSTR_Finger_FindItemsWithMetadataTag_3_Items;
	FRigElementKey CONSTR_Finger_At_2_Element;
	TArray<FRigElementKey> CONSTR_Finger_Get_Module_Metadata_2_Value;
	TArray<FCachedRigElement> CONSTR_Finger_SetMetadataTag_CachedIndex;
	FRigElementKey CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Element;
	TArray<FRigElementKeyCollection> CONSTR_Finger_HierarchyGetChainItemArray_CachedChain;
	TArray<FCachedRigElement> CONSTR_Finger_HierarchyGetChainItemArray_CachedEnd;
	TArray<FCachedRigElement> CONSTR_Finger_HierarchyGetChainItemArray_CachedStart;
	TArray<FRigElementKey> CONSTR_Finger_HierarchyGetChainItemArray_Chain;
	TArray<FRigElementKey> CONSTR_Finger_Get_Module_Metadata_1_1_Value;
	FRigElementKey CONSTR_Finger_ResolveConnector_Result;
	FRigElementKey CONSTR_Finger_Control_Stack_at_Item_1_Bottom_Null;
	FRigElementKey CONSTR_Finger_Control_Stack_at_Item_1_Secondary;
	FRigElementKey CONSTR_Finger_ResolveConnector_1_Result;
	FName CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FName CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
	FName CONSTR_Finger_Concat_Result = NAME_None;
	FName CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun = NAME_None;
	FName CONSTR_Finger_Create_Bone_Chain_Name = NAME_None;
	FName CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FName CONSTR_Finger_Control_Stack_at_Item_1_Name = NAME_None;
	FName CONSTR_Finger_Concat_A = NAME_None;
	double LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg = 0.0;
	double CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Local_Scale = 0.0;
	double CONSTR_Finger_Multiply_Result = 0.0;
	double CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Global_Scale = 0.0;
	int32 CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Count = 0;
	int32 CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Index = 0;
	float CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Ratio = 0.f;
	float CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value = 0.f;
	float CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio = 0.f;
	int32 CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Count = 0;
	int32 CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Index = 0;
	bool CONSTR_Finger_Set_Module_Metadata_1_Success = true;
	bool CONSTR_Finger_Get_Module_Metadata_3_Found = true;
	bool LocalVariable__CONSTR_Finger_Add_Null_Above = true;
	bool CONSTR_Finger_DISPATCH_RigVMDispatch_CoreEquals_3_Result = true;
	bool CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Condition = true;
	bool CONSTR_Finger_ResolveConnector_1_bIsConnected = true;
	bool CONSTR_Finger_ResolveConnector_2_bIsConnected = true;
	bool CONSTR_Finger_Set_Module_Metadata_Success = true;
	bool CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Success = true;
	bool CONSTR_Finger_Is_Right_Side_Right_Side = true;
	bool CONSTR_Finger_Get_Module_Metadata_3_1_Found = true;
	bool CONSTR_Finger_Get_Module_Metadata_1_1_1_Found = true;
	bool CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = true;
	bool CONSTR_Finger_Is_Right_Side_v2_Right_Side = true;
	bool CONSTR_Finger_Finalize_Controls_Color_Module_Controls_Override = true;
	bool CONSTR_Finger_ResolveConnector_bIsConnected = true;
	bool CONSTR_Finger_Get_Module_Metadata_2_Found = true;
	bool CONSTR_Finger_Get_Module_Metadata_1_1_Found = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for CONSTR_Finger_2ad25bd1_49c5d91f.
USTRUCT()
struct FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_LazyProperties() = default;

	UPROPERTY()
	FRigElementKey True_103_1;
	UPROPERTY()
	FRigElementKey False_103_2;
	UPROPERTY()
	FName True_259_1 = NAME_None;
	UPROPERTY()
	FName False_259_2 = NAME_None;
	UPROPERTY()
	FRigElementKey True_273_1;
	UPROPERTY()
	FRigElementKey False_273_2;
	UPROPERTY()
	FRigElementKey True_703_1;
	UPROPERTY()
	FRigElementKey False_703_2;
	UPROPERTY()
	FName True_124_1 = NAME_None;
	UPROPERTY()
	FName False_124_2 = NAME_None;
	UPROPERTY()
	FVector True_193_1 = FVector::ZeroVector;
	UPROPERTY()
	FLinearColor True_610_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_610_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_615_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_615_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_620_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_620_2 = FLinearColor(ForceInitToZero);
};

// Dispatch properties for CONSTR_Finger_2ad25bd1_49c5d91f.
USTRUCT()
struct FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties() = default;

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
	FRigElementKey Invoke_RigDispatch_GetMetadata_002_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_002_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_002_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_002_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_002_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_002_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_002_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_004_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_004_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_004_Default;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_GetModuleMetadata_004_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_004_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_009_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_009_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_009_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_009_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_009_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_009_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_010_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_010_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_010_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_010_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_015_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_015_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_015_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_011_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_011_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_011_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_011_Result = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_016_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_016_Num = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_017_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_017_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_017_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_012_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_012_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_012_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_012_Result = FVector::ZeroVector;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReset_020_Array;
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
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayAdd_021_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayAdd_021_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayAdd_021_Index = 0;
	UPROPERTY()
	FString Invoke_RigDispatch_FromString_022_String;
	UPROPERTY()
	FName Invoke_RigDispatch_FromString_022_Result = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_023_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_023_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_023_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_018_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_018_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_018_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_013_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_013_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_013_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_013_Result = true;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_005_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_005_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_005_Default = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigDispatch_GetModuleMetadata_005_Value = FLinearColor(ForceInitToZero);
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_005_Found = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_014_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_014_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_014_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_014_Result = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_006_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_006_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_006_Default = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigDispatch_GetModuleMetadata_006_Value = FVector::ZeroVector;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_006_Found = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_024_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_024_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigDispatch_SetModuleMetadata_024_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_024_Success = true;
	UPROPERTY()
	FName Invoke_RigDispatch_SetModuleMetadata_025_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_025_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_025_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_025_Success = true;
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
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_019_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_019_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_019_Result = true;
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
};

// Nativized callable: /ControlRigModules/Modules58/Finger.Finger_C:CONSTR Finger
USTRUCT(meta=(NativizedCallableHash="3839210964", DisplayName="CONSTR_Finger (Nativized)"))
struct FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	UPROPERTY(meta=(Input))
	FRigElementKey Start_Connector;
	UPROPERTY(meta=(Input))
	FRigElementKey End_Connector;
	UPROPERTY(meta=(Input))
	FRigElementKey Parent_Control_Connector;
	UPROPERTY(meta=(Input))
	FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized Module_Settings;
	UPROPERTY(meta=(Input))
	bool Override_Shape_Settings = true;
	UPROPERTY(meta=(Input))
	FRigUnit_HierarchyAddControlTransform_Settings Shape_Settings;
	UPROPERTY(meta=(Input))
	FRigElementKey Proxy_Ctrl_Connector;

	UPROPERTY(meta=(Hidden))
	FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_Work Work;

	UE_API static const FName& Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_X(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_X(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Y(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Y(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FVector_Z(const FVector& Value_0);
	UE_API static double& Resolve_PropertyPath_FVector_Z(FVector& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0);
	UE_API static const EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0);
	UE_API static EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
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

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 1237702943u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

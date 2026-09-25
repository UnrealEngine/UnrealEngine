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
#include <Units/Highlevel/Hierarchy/RigUnit_AimBone.h>
#include <Units/Hierarchy/RigUnit_ControlChannel.h>
#include <Units/Hierarchy/RigUnit_SetControlVisibility.h>
#include <RigVMFunctions/RigVMFunction_Name.h>
#include <Units/Hierarchy/RigUnit_GetTransform.h>
#include <Units/Execution/RigUnit_DynamicHierarchy.h>
#include <RigVMFunctions/Math/RigVMFunction_MathTransform.h>
#include <Units/Hierarchy/RigUnit_Metadata.h>
#include <RigVMFunctions/Debug/RigVMFunction_DebugTransform.h>
#include <RigVMFunctions/Math/RigVMFunction_MathInt.h>
#include <RigVMFunctions/RigVMFunction_String.h>
#include <RigVMFunctions/Math/RigVMFunction_MathDouble.h>
#include <RigVMFunctions/Math/RigVMFunction_MathBool.h>
#include <RigVMFunctions/Math/RigVMFunction_MathVector.h>
#include <Units/Hierarchy/RigUnit_SetControlOffset.h>
#include <RigVMFunctions/Math/RigVMFunction_MathFloat.h>
#include <Units/Hierarchy/RigUnit_SetControlColor.h>
#include <Units/Hierarchy/RigUnit_GetRelativeTransform.h>
#include <Units/Execution/RigUnit_Collection.h>
#include <Units/Modules/RigUnit_ConnectionCandidates.h>
#include <Units/Execution/RigUnit_BeginExecution.h>
#include <Units/Execution/RigUnit_PrepareForExecution.h>
#include <Units/Execution/RigUnit_RigModules.h>
#include <Units/Modules/RigUnit_ConnectorExecution.h>
#include <Units/Execution/RigUnit_InverseExecution.h>
#include "ControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized.h"
#include "Is_Right_Side_v2_34183d86_a8b88007_NativizedFn.h"
#include "Nativized/Create_Bone_Chain_f5195166_52799948_NativizedFn.h"
#include "Nativized/Control_Stack_at_Item_9ba18fc2_dee584a8_NativizedFn.h"
#include "Finalize_Controls_6065cae2_7dcf8eea_NativizedFn.h"

#include "CONSTR_Shoulder_bdf67b30_559bea41_NativizedFn.generated.h"

#define UE_API CONTROLRIGMODULES_API

// Literal values for CONSTR_Shoulder_bdf67b30_559bea41. Initialized lazily on first execute.
namespace CONSTR_Shoulder_bdf67b30_559bea41_Literals
{
	static FRigUnit_HierarchyAddControlTransform_Settings CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings;
	static FRigUnit_AimConstraint_AdvancedSettings FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AdvancedSettings;
	static FRigUnit_AimBone_DebugSettings Orient_Bones_AimBoneMath_DebugSettings;
	static FTransform Control_Stack_at_Position_SpawnControl_1_OffsetTransform = FTransform::Identity;
	static FRigUnit_AimConstraint_WorldUp FWD_Shoulder_AimConstraintLocalSpaceOffset_1_WorldUp;
	static FQuat Orient_Bones_Set_Transform_Value = FQuat::Identity;
	static FVector CONSTR_Shoulder_If_True = FVector::ZeroVector;
	static FVector LocalVariableDefault__Orient_Bones_Secondary_Target = FVector::ZeroVector;
	static FVector CONSTR_Shoulder_If_False = FVector::ZeroVector;
	static FVector FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AimAxis = FVector::ZeroVector;
	static FVector FWD_Shoulder_AimConstraintLocalSpaceOffset_1_UpAxis = FVector::ZeroVector;
	static FRigElementKey RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_Connector;
	static FRigElementKey FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_Default;
	static TArray<FConstraintParent> FWD_Shoulder_AimConstraintLocalSpaceOffset_1_Parents;
	static FString FWD_Shoulder_SetControlVisibility_Pattern;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_control;
	static FRigElementKey LocalVariableDefault__Control_Stack_at_Position_the_null;
	static FLinearColor Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(ForceInitToZero);
	static FRigElementKey Create_Arm_Sockets_HierarchyAddSocket_1_Parent;
	static FRigElementKey LocalVariableDefault__CONSTR_Shoulder_Clavicle_Ctrl;
	static FString Create_Arm_Sockets_Create_Socket_at_Metadata_2_Description;
	static FRigElementKey LocalVariableDefault__Find_first_in_Hierarchy_found_item;
	static TArray<FRigElementKey> CONSTR_Shoulder_GetTransformItemArray_Items;
	static TArray<FName> Create_Arm_Sockets_Find_first_in_Hierarchy_0_Search_for;
	static FRigElementKey ConstructionGraph___ResolveConnector_5_Connector;
	static TArray<int32> Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_ParentIndices;
	static FRigElementKey LocalVariableDefault__CONSTR_Shoulder_Clavicle_Rig_Bone;
	static TArray<FRigElementKey> LocalVariableDefault__Create_Bone_Chain_New_Bones;
	static TArray<FName> Create_Arm_Sockets_Find_first_in_Hierarchy_0_Ignore;
	static FRigElementKey ConstructionGraph___ResolveConnector_1_Connector;
	static FName FWD_Shoulder_RigUnit_GetBoolAnimationChannel_Channel = NAME_None;
	static FName CONSTR_Shoulder_Control_Stack_at_Item_1_Control_Suffix = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = NAME_None;
	static FName Create_Arm_Sockets_Create_Socket_at_Metadata_2_Name = NAME_None;
	static FName FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_Name = NAME_None;
	static FName Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = NAME_None;
	static FName Color_Module_Controls_Get_Module_Metadata_4_1_Name = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_2_B = NAME_None;
	static FName Create_Arm_Sockets_Concat_1_B = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_1_Name = NAME_None;
	static FName Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = NAME_None;
	static FName Add_Null_Above_Replace_New = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_Name = NAME_None;
	static FName Create_Bone_Chain_Concat_Concat_B = NAME_None;
	static FName Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_2_Name = NAME_None;
	static FName Control_Stack_at_Position_SetMetadataTag_Tag = NAME_None;
	static FName Create_Arm_Sockets_Create_Socket_at_Metadata_2_1_Metadata_Name = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_3_2_1_Name = NAME_None;
	static FName Create_Arm_Sockets_Create_Socket_at_Metadata_2_1_Name = NAME_None;
	static FName CONSTR_Shoulder_Control_Stack_at_Item_1_Null_Suffix = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = NAME_None;
	static FName Create_Arm_Sockets_Create_Socket_at_Metadata_2_Metadata_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = NAME_None;
	static FName Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = NAME_None;
	static FName CONSTR_Shoulder_Set_Metadata_1_Name = NAME_None;
	static FName Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Name = NAME_None;
	static FName Control_Stack_at_Position_Concat_1_1_B = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_3_2_2_Name = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_1_1_Name = NAME_None;
	static FName RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_Module_Metadata_Name = NAME_None;
	static FName CONSTR_Shoulder_Set_Metadata_Name = NAME_None;
	static FName CONSTR_Shoulder_Create_Bone_Chain_Optional_Suffix = NAME_None;
	static FName ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = NAME_None;
	static FRigVMDebugDrawSettings Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_DebugDrawSettings;
	static double Is_Right_Side_v2_Greater_B = 0.0;
	static float Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 0.f;
	static float Orient_Bones_Interpolate_T = 0.f;
	static float Parent_Set_Transform_Weight = 0.f;
	static float LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index = 0;
	static float ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 0;
	static float ColorizeControls_MathFloatGreater_B = 0.f;
	static int32 Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = 0;
	static float LocalVariableDefault__ColorizeControls_position = 0.f;
	static float Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 0.f;
	static int32 Orient_Bones_Subtract_B = 0;
	static int32 Create_Bone_Chain_RigVMFunction_StringPadInteger_Digits = 0;
	static FFilterOptionPerAxis FWD_Shoulder_AimConstraintLocalSpaceOffset_1_Filter;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigMetaDataNameSpace Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static FRigUnit_HierarchyAddAnimationChannelEmptyLimitSettings CONSTR_Shoulder_SpawnAnimationChannel_LimitsEnabled;
	static bool LocalVariableDefault__Is_Right_Side_v2_is_on_right = true;
	static bool Parent_ProjectTransformToNewParent_bChildInitial = true;
	static bool Axis_to_Bool_If_2_False = true;
	static ERigElementType Create_Arm_Sockets_CollectionChildrenArray_TypeToSearch = (ERigElementType)0;
	static ERigControlLayeredCombineMode CONSTR_Shoulder_SpawnAnimationChannel_LayeredCombineMode = (ERigControlLayeredCombineMode)0;
	static bool Control_Stack_at_Position_Set_Transform_1_bInitial = true;
	static ERigVMTransformSpace Control_Stack_at_Position_SpawnControl_OffsetSpace = (ERigVMTransformSpace)0;
	static EControlRigVectorKind CONSTR_Shoulder_Create_Bone_Chain_Kind = (EControlRigVectorKind)0;
	static ERigMetaDataNameSpace FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_NameSpace = (ERigMetaDataNameSpace)0;
	static ERigUnitDebugTransformMode Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Mode = (ERigUnitDebugTransformMode)0;
	static ERigVMTransformSpace Parent_Set_Transform_Space = (ERigVMTransformSpace)0;
	static bool Parent_Set_Transform_bInitial = true;
	static bool bLiteralsInitialized = false;
	void InitializeLiterals();
} // namespace CONSTR_Shoulder_bdf67b30_559bea41_Literals

// Work memory for CONSTR_Shoulder_bdf67b30_559bea41.
USTRUCT()
struct FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_Work : public FRigVMNativizedMemoryStruct
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_Work() = default;

	// Inner callable work memory for Is_Right_Side_v2_34183d86_a8b88007 (callsite at instruction 443).
	FRigUnit_Is_Right_Side_v2_34183d86_a8b88007_Work Is_Right_Side_v2_34183d86_a8b88007_Work_443;
	// Inner callable work memory for Create_Bone_Chain_f5195166_52799948 (callsite at instruction 453).
	FRigUnit_Create_Bone_Chain_f5195166_52799948_Work Create_Bone_Chain_f5195166_52799948_Work_453;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 462).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_462;
	// Inner callable work memory for Control_Stack_at_Item_9ba18fc2_dee584a8 (callsite at instruction 483).
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8_Work Control_Stack_at_Item_9ba18fc2_dee584a8_Work_483;
	// Inner callable work memory for Finalize_Controls_6065cae2_7dcf8eea (callsite at instruction 488).
	FRigUnit_Finalize_Controls_6065cae2_7dcf8eea_Work Finalize_Controls_6065cae2_7dcf8eea_Work_488;

	FRigUnit_HierarchyAddControlTransform_Settings CONSTR_Shoulder_Control_Stack_at_Item_1_1_Settings__IO;
	FRigUnit_HierarchyAddControl_ShapeSettings CONSTR_Shoulder_HierarchyGetShapeSettings_Settings;
	FRigUnit_HierarchyAddControl_ShapeSettings CONSTR_Shoulder_HierarchySetShapeSettings_Settings__IO;
	FTransform CONSTR_Shoulder_Interpolate_1_Result = FTransform::Identity;
	FTransform CONSTR_Shoulder_Make_Relative_1_Local = FTransform::Identity;
	FTransform CONSTR_Shoulder_GetRelativeTransformForItem_1_RelativeTransform = FTransform::Identity;
	FTransform CONSTR_Shoulder_GetTransform_1_Transform = FTransform::Identity;
	FVector CONSTR_Shoulder_If_Result = FVector::ZeroVector;
	FVector CONSTR_Shoulder_Multiply_1_Result = FVector::ZeroVector;
	FVector CONSTR_Shoulder_Multiply_1_1_Result = FVector::ZeroVector;
	TArray<FCachedRigElement> CONSTR_Shoulder_GetRelativeTransformForItem_1_CachedParent;
	TArray<FCachedRigElement> CONSTR_Shoulder_GetRelativeTransformForItem_1_CachedChild;
	TArray<FCachedRigElement> CONSTR_Shoulder_HierarchyGetParent_CachedParent;
	TArray<FCachedRigElement> CONSTR_Shoulder_HierarchyGetParent_CachedChild;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_1_Bottom_Null;
	FRigElementKey CONSTR_Shoulder_At_1_Element;
	FRigElementKey CONSTR_Shoulder_HierarchyGetParent_Parent;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_1_Secondary;
	TArray<FCachedRigElement> CONSTR_Shoulder_Set_Metadata_1_Cache;
	FRigElementKey CONSTR_Shoulder_At_Element;
	TArray<TArray<FCachedRigElement>> CONSTR_Shoulder_GetTransformItemArray_CachedIndex;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_Bottom_Null;
	TArray<FRigElementKey> CONSTR_Shoulder_GetTransformItemArray_Items__IO;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_Null;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_Control;
	TArray<FCachedRigElement> CONSTR_Shoulder_Set_Metadata_Cache;
	TArray<FRigElementKey> CONSTR_Shoulder_Create_Bone_Chain_Bones;
	TArray<FTransform> CONSTR_Shoulder_GetTransformItemArray_Transforms;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_1_Null;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary;
	TArray<FCachedRigElement> CONSTR_Shoulder_GetTransform_1_CachedIndex;
	FRigElementKey CONSTR_Shoulder_Control_Stack_at_Item_1_1_Control;
	FRigElementKey CONSTR_Shoulder_SpawnAnimationChannel_Item;
	FName CONSTR_Shoulder_RigVMFunction_ControlFlowBranch_3_BlockToRun = NAME_None;
	FName CONSTR_Shoulder_Concat_A = NAME_None;
	FName CONSTR_Shoulder_Create_Bone_Chain_Name = NAME_None;
	FName CONSTR_Shoulder_Concat_Result = NAME_None;
	bool CONSTR_Shoulder_Set_Metadata_Success = true;
	bool CONSTR_Shoulder_Is_Right_Side_v2_Right_Side = true;
	bool CONSTR_Shoulder_Set_Metadata_1_Success = true;

	// Call frame for nativized execution; not a UPROPERTY.
	FRigVMExecuteCallFrame Frame;

	// Lazy init flag; not a UPROPERTY.
	bool bInitialized = false;

	// Initializes work memory defaults. Safe to call multiple times (lazy).
	UE_API void Initialize();

	UE_API virtual void GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const override;
};

// Lazy properties for CONSTR_Shoulder_bdf67b30_559bea41.
USTRUCT()
struct FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_LazyProperties
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_LazyProperties() = default;

	UPROPERTY()
	FRigElementKey True_90_1;
	UPROPERTY()
	FRigElementKey False_90_2;
	UPROPERTY()
	FName True_203_1 = NAME_None;
	UPROPERTY()
	FName False_203_2 = NAME_None;
	UPROPERTY()
	FRigElementKey True_217_1;
	UPROPERTY()
	FRigElementKey False_217_2;
	UPROPERTY()
	FName True_111_1 = NAME_None;
	UPROPERTY()
	FName False_111_2 = NAME_None;
	UPROPERTY()
	FVector True_137_1 = FVector::ZeroVector;
	UPROPERTY()
	FLinearColor True_401_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_401_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_406_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_406_2 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor True_411_1 = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor False_411_2 = FLinearColor(ForceInitToZero);
};

// Dispatch properties for CONSTR_Shoulder_bdf67b30_559bea41.
USTRUCT()
struct FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_DispatchProperties
{
	GENERATED_BODY()

	FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_DispatchProperties() = default;

	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_000_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_GetMetadata_000_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetMetadata_000_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_GetMetadata_000_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_000_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetMetadata_000_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetMetadata_000_Found = true;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_001_Item;
	UPROPERTY()
	FName Invoke_RigDispatch_SetMetadata_001_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetMetadata_001_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	TArray<FCachedRigElement> Invoke_RigDispatch_SetMetadata_001_Cache;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetMetadata_001_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetMetadata_001_Success = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_002_Condition = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_002_True;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_002_False;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_If_002_Result;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_007_A = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_CoreNotEquals_007_B = NAME_None;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreNotEquals_007_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_003_Condition = true;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_003_True = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_003_False = NAME_None;
	UPROPERTY()
	FName Invoke_RigVMDispatch_If_003_Result = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayIterator_008_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayIterator_008_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_008_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_008_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_008_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_008_BlockToRun = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetAtIndex_011_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetAtIndex_011_Index = 0;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayGetAtIndex_011_Element;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayGetNum_012_Array;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayGetNum_012_Num = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_013_A = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_CoreEquals_013_B = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_013_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_004_Condition = true;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_004_True = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_004_False = FVector::ZeroVector;
	UPROPERTY()
	FVector Invoke_RigVMDispatch_If_004_Result = FVector::ZeroVector;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayReset_016_Array;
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
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayAdd_017_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayAdd_017_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayAdd_017_Index = 0;
	UPROPERTY()
	FString Invoke_RigDispatch_FromString_018_String;
	UPROPERTY()
	FName Invoke_RigDispatch_FromString_018_Result = NAME_None;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_019_Array;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_019_Other;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayDifference_019_Result;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_014_A = 0.f;
	UPROPERTY()
	float Invoke_RigVMDispatch_CoreEquals_014_B = 0.f;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_014_Result = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_Condition = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_True = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_False = true;
	UPROPERTY()
	bool Invoke_RigVMDispatch_If_005_Result = true;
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
	bool Invoke_RigVMDispatch_If_006_Condition = true;
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_006_True = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_006_False = FLinearColor(ForceInitToZero);
	UPROPERTY()
	FLinearColor Invoke_RigVMDispatch_If_006_Result = FLinearColor(ForceInitToZero);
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
	TArray<FName> Invoke_RigVMDispatch_ArrayIterator_010_Array;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_010_Element = NAME_None;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_010_Index = 0;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayIterator_010_Count = 0;
	UPROPERTY()
	float Invoke_RigVMDispatch_ArrayIterator_010_Ratio = 0.f;
	UPROPERTY()
	FName Invoke_RigVMDispatch_ArrayIterator_010_BlockToRun = NAME_None;
	UPROPERTY()
	FName Invoke_RigDispatch_GetModuleMetadata_022_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_GetModuleMetadata_022_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_022_Default;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_GetModuleMetadata_022_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_GetModuleMetadata_022_Found = true;
	UPROPERTY()
	TArray<FRigElementKey> Invoke_RigVMDispatch_ArrayFind_024_Array;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_ArrayFind_024_Element;
	UPROPERTY()
	int32 Invoke_RigVMDispatch_ArrayFind_024_Index = 0;
	UPROPERTY()
	bool Invoke_RigVMDispatch_ArrayFind_024_Success = true;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_015_A;
	UPROPERTY()
	FRigElementKey Invoke_RigVMDispatch_CoreEquals_015_B;
	UPROPERTY()
	bool Invoke_RigVMDispatch_CoreEquals_015_Result = true;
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
	FName Invoke_RigDispatch_SetModuleMetadata_025_Name = NAME_None;
	UPROPERTY()
	ERigMetaDataNameSpace Invoke_RigDispatch_SetModuleMetadata_025_NameSpace = (ERigMetaDataNameSpace)0;
	UPROPERTY()
	FRigElementKey Invoke_RigDispatch_SetModuleMetadata_025_Value;
	UPROPERTY()
	bool Invoke_RigDispatch_SetModuleMetadata_025_Success = true;
};

// Nativized callable: /ControlRigModules/Modules58/Shoulder.Shoulder_C:CONSTR Shoulder
// No NativizedCallableHash on purpose. The hash is what lets the compiler substitute this struct
// into a bytecode VM, and that path cannot yet hand it a promoted external variable - it would
// pass private work memory instead of the caller's storage. Generated C++ calls StaticExecute
// directly and never consults the hash, so it is unaffected; bytecode VMs keep compiling this
// function inline, where external variables already resolve. Restore the hash once the
// substitution path can bind them.
USTRUCT(meta=(DisplayName="CONSTR_Shoulder (Nativized)"))
struct FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41 : public FRigUnitMutable
{
	GENERATED_BODY()

	RIGVM_METHOD()
	UE_API virtual void Execute() override;

	UPROPERTY(meta=(Output))
	FRigElementKey Clavicle_Control;
	UPROPERTY(meta=(Input))
	FRigElementKey Shoulder_Bone;
	UPROPERTY(meta=(Input))
	FRigElementKey Clavicle_Bone;
	UPROPERTY(meta=(Input))
	FRigElementKey Parent_Control;
	UPROPERTY(meta=(Output))
	FRigElementKey Shoulder_Control;
	UPROPERTY(meta=(Output))
	FRigElementKey Clavicle_RigBone;
	UPROPERTY(meta=(Output))
	FRigElementKey Shoulder_RigBone;
	UPROPERTY(meta=(Input))
	FVector Primary_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	FVector Secondary_Axis = FVector::ZeroVector;
	UPROPERTY(meta=(Input))
	double Control_Size = 0.0;
	UPROPERTY(meta=(Input))
	double Global_Scale = 0.0;
	UPROPERTY(meta=(Input))
	FLinearColor LeftColor = FLinearColor(ForceInitToZero);
	UPROPERTY(meta=(Input))
	FLinearColor RightColor = FLinearColor(ForceInitToZero);
	UPROPERTY(meta=(Input))
	FLinearColor CenterColor = FLinearColor(ForceInitToZero);
	UPROPERTY(meta=(Input))
	bool Enable_Shoulder_Ctrl = true;

	// External variables. Passed in because this callable has no Context to read them
	// through. ExternalVariable makes each one a mutable input - passed as T& rather than
	// const T& - so a write lands on the caller's storage instead of a copy.
	UPROPERTY(meta=(Input, ExternalVariable="Clavicle Control Settings"))
	FRigUnit_HierarchyAddControlTransform_Settings Nativized_Variable_Clavicle_Control_Settings;

	UPROPERTY(meta=(Hidden))
	FRigUnit_CONSTR_Shoulder_bdf67b30_559bea41_Work Work;

	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0);
	UE_API static const EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0);
	UE_API static EControlRigVectorKind& Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0);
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
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0);
	UE_API static const double& Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0);
	UE_API static double& Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0);
	UE_API static const bool& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_bVisible(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static bool& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_bVisible(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static const FName& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Name(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static FName& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Name(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Color(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Color(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static const FQuat& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Rotation(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static FQuat& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Rotation(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Translation(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Translation(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Scale3D(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Scale3D(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0);
	UE_API static const FRigElementKey& Resolve_PropertyPath_FRigUnit_HierarchyAddControlTransform_Settings_Proxy_DrivenControls_0(const FRigUnit_HierarchyAddControlTransform_Settings& Value_0);
	UE_API static FRigElementKey& Resolve_PropertyPath_FRigUnit_HierarchyAddControlTransform_Settings_Proxy_DrivenControls_0(FRigUnit_HierarchyAddControlTransform_Settings& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FVector& Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FVector& Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const double& Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static double& Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static const FLinearColor& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);
	UE_API static FLinearColor& Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0);

	// Validity key: regenerate when any of these change.
	static constexpr uint32 FunctionHash = 1436281409u;
	static constexpr uint16 CodeGenVersion = 1;
	static constexpr int32 RigVMObjectVersion = 27;
};

#undef UE_API

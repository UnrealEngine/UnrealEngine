// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "CONSTR_Finger_2ad25bd1_49c5d91f_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONSTR_Finger_2ad25bd1_49c5d91f_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for CONSTR_Finger_2ad25bd1_49c5d91f. Safe to call multiple times.
void CONSTR_Finger_2ad25bd1_49c5d91f_Literals::InitializeLiterals()
{
	if (bLiteralsInitialized) return;
	bLiteralsInitialized = true;

	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.bUsePreferredRotationOrder = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Limits.bDrawLimits = true;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Shape.bVisible = true;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Shape.Name = TEXT("Default");
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Proxy.bIsProxy = false;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Proxy.DrivenControls.Reset();
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.FilteredChannels.Reset();
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.DisplayName = TEXT("");
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.bSelectable = true;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	Orient_Bones_AimBoneMath_DebugSettings.bEnabled = false;
	Orient_Bones_AimBoneMath_DebugSettings.Scale = 10.000000f;
	Orient_Bones_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector(1.000000,0.000000,0.000000);
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Default.Type = ERigElementType::Bone;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Default.Name = TEXT("");
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	ConstructionGraph___CONSTR_Finger_Proxy_Ctrl_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___CONSTR_Finger_Proxy_Ctrl_Connector.Name = TEXT("Proxy Ctrl Location");
	ConstructionGraph___CONSTR_Finger_End_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___CONSTR_Finger_End_Connector.Name = TEXT("End Bone");
	ConstructionGraph___CONSTR_Finger_Start_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___CONSTR_Finger_Start_Connector.Name = TEXT("Start Bone");
	RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_B.Type = ERigElementType::None;
	RigVMModel_Connector_Event_Graph___DISPATCH_RigVMDispatch_CoreEquals_B.Name = TEXT("");
	ConstructionGraph___CONSTR_Finger_Parent_Control_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___CONSTR_Finger_Parent_Control_Connector.Name = TEXT("Parent Control");
	RigVMModel_Connector_Event_Graph___ResolveConnector_1_Connector.Type = ERigElementType::Connector;
	RigVMModel_Connector_Event_Graph___ResolveConnector_1_Connector.Name = TEXT("Finger Primary");
	LocalVariableDefault__Control_Stack_at_Position_the_control.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_control.Name = TEXT("");
	CONSTR_Finger_Item_Item.Type = ERigElementType::Control;
	CONSTR_Finger_Item_Item.Name = TEXT("");
	LocalVariableDefault__Control_Stack_at_Position_the_null.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_null.Name = TEXT("");
	FWD_Finger_FindItemsWithMetadataTag_1_Tag = TEXT("Controls");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = TEXT("Bottom Null");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Secondary");
	Add_Null_Above_Replace_New = NAME_None;
	FWD_Finger_Get_Module_Metadata_3_1_Name = TEXT("Bones");
	FWD_Finger_Get_Module_Metadata_3_Name = TEXT("Rig Bones");
	Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Orig Parent");
	Control_Stack_at_Position_Concat_1_1_B = TEXT("_ctrl_null");
	Control_Stack_at_Position_Concat_2_B = TEXT("_sec");
	Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = TEXT("Color left");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("Color Right");
	CONSTR_Finger_Concat_B = TEXT("_ctrl");
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Name = TEXT("Item");
	RigVMModel_Connector_Event_Graph___DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Hand Bone");
	CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = TEXT("Control Size");
	CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name = TEXT("FK Parent");
	CONSTR_Finger_Control_Stack_at_Item_1_Null_Suffix = TEXT("_null");
	Set_Closest_Bone_Set_Metadata_Name = TEXT("Closest Bone");
	CONSTR_Finger_Create_Bone_Chain_Optional_Suffix = TEXT("rig");
	Color_Module_Controls_Get_Module_Metadata_4_1_Name = TEXT("Mirror Axis");
	Create_Bone_Chain_Concat_Concat_B = TEXT("_");
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Name = TEXT("Null");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Color Center");
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_DebugDrawSettings.DepthPriority = SDPG_Foreground;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_DebugDrawSettings.Lifetime = -1.000000f;
	LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_1_Value = -1.000000;
	LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_Value = 1.000000;
	ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.001000f;
	Orient_Bones_Interpolate_T = 0.500000f;
	LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = -1.000000f;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 10.000000f;
	Orient_Bones_Subtract_B = 1;
	Create_Bone_Chain_RigVMFunction_StringPadInteger_Digits = 2;
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 15.000000f;
	LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 1000000000.000000f;
	Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 3;
	Parent_Set_Transform_Weight = 1.000000f;
	Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = -1;
	Parent_Set_Transform_bInitial = false;
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Mode = ERigUnitDebugTransformMode::Axes;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = ERigUnitDebugTransformMode::Point;
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = ERigMetaDataNameSpace::Root;
	Axis_to_Bool_If_2_False = false;
	FWD_Finger_FindItemsWithMetadataTag_1_NameSpace = ERigMetaDataNameSpace::Self;
	LocalVariableDefault__Is_Right_Side_is_on_right = false;
	RigVMModel_Connector_Event_Graph___CollectionChildrenArray_1_1_TypeToSearch = ERigElementType::Bone;
	Parent_Set_Transform_Space = ERigVMTransformSpace::GlobalSpace;
	CONSTR_Finger_Create_Bone_Chain_Kind = EControlRigVectorKind::Direction;
	RigVMModel_Connector_Event_Graph___DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = ERigMetaDataNameSpace::Parent;
	Control_Stack_at_Position_SpawnControl_OffsetSpace = ERigVMTransformSpace::LocalSpace;
}

// Initializes work memory defaults for CONSTR_Finger_2ad25bd1_49c5d91f. Safe to call multiple times.
void FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	CONSTR_Finger_Create_Bone_Chain_Secondary_Axis__IO = FVector(0.000000,1.000000,0.000000);
	CONSTR_Finger_Create_Bone_Chain_Primary_Axis__IO = FVector(1.000000,0.000000,0.000000);
	CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane = FVector(1.000000,1.000000,0.000000);
	CONSTR_Finger_Control_Stack_at_Item_1_Control.Type = ERigElementType::None;
	CONSTR_Finger_Control_Stack_at_Item_1_Control.Name = TEXT("");
	CONSTR_Finger_Item_Item__IO.Type = ERigElementType::Control;
	CONSTR_Finger_Item_Item__IO.Name = TEXT("");
	CONSTR_Finger_HierarchyGetParent_CachedParent.SetNum(1);
	CONSTR_Finger_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
	CONSTR_Finger_HierarchyGetParent_Parent.Name = TEXT("");
	CONSTR_Finger_HierarchyGetParent_CachedChild.SetNum(1);
	CONSTR_Finger_Control_Stack_at_Item_1_Null.Type = ERigElementType::None;
	CONSTR_Finger_Control_Stack_at_Item_1_Null.Name = TEXT("");
	CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Result.Type = ERigElementType::None;
	CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Result.Name = TEXT("");
	CONSTR_Finger_At_Element.Type = ERigElementType::None;
	CONSTR_Finger_At_Element.Name = TEXT("");
	CONSTR_Finger_ResolveConnector_2_Result.Type = ERigElementType::Connector;
	CONSTR_Finger_ResolveConnector_2_Result.Name = TEXT("");
	CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
	CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
	CONSTR_Finger_HierarchyGetParent_1_CachedParent.SetNum(1);
	CONSTR_Finger_HierarchyGetParent_1_CachedChild.SetNum(1);
	CONSTR_Finger_HierarchyGetParent_1_Parent.Type = ERigElementType::Bone;
	CONSTR_Finger_HierarchyGetParent_1_Parent.Name = TEXT("");
	CONSTR_Finger_At_2_Element.Type = ERigElementType::None;
	CONSTR_Finger_At_2_Element.Name = TEXT("");
	CONSTR_Finger_SetMetadataTag_CachedIndex.SetNum(1);
	CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Element.Type = ERigElementType::None;
	CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Element.Name = TEXT("");
	CONSTR_Finger_HierarchyGetChainItemArray_CachedChain.SetNum(1);
	CONSTR_Finger_HierarchyGetChainItemArray_CachedEnd.SetNum(1);
	CONSTR_Finger_HierarchyGetChainItemArray_CachedStart.SetNum(1);
	CONSTR_Finger_ResolveConnector_Result.Type = ERigElementType::Connector;
	CONSTR_Finger_ResolveConnector_Result.Name = TEXT("");
	CONSTR_Finger_Control_Stack_at_Item_1_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Finger_Control_Stack_at_Item_1_Bottom_Null.Name = TEXT("");
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary.Type = ERigElementType::None;
	CONSTR_Finger_Control_Stack_at_Item_1_Secondary.Name = TEXT("");
	CONSTR_Finger_ResolveConnector_1_Result.Type = ERigElementType::Connector;
	CONSTR_Finger_ResolveConnector_1_Result.Name = TEXT("");
	CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
	CONSTR_Finger_Concat_Result = NAME_None;
	CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun = NAME_None;
	CONSTR_Finger_Create_Bone_Chain_Name = TEXT("NewBone");
	CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	CONSTR_Finger_Control_Stack_at_Item_1_Name = NAME_None;
	CONSTR_Finger_Concat_A = NAME_None;
	LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg = 1.000000;
	CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Global_Scale = 1.000000;
	CONSTR_Finger_Set_Module_Metadata_1_Success = false;
	CONSTR_Finger_Get_Module_Metadata_3_Found = false;
	CONSTR_Finger_DISPATCH_RigVMDispatch_CoreEquals_3_Result = false;
	CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Condition = false;
	CONSTR_Finger_ResolveConnector_1_bIsConnected = false;
	CONSTR_Finger_ResolveConnector_2_bIsConnected = false;
	CONSTR_Finger_Set_Module_Metadata_Success = false;
	CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Success = false;
	CONSTR_Finger_Is_Right_Side_Right_Side = false;
	CONSTR_Finger_Get_Module_Metadata_3_1_Found = false;
	CONSTR_Finger_Get_Module_Metadata_1_1_1_Found = false;
	CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = false;
	CONSTR_Finger_Is_Right_Side_v2_Right_Side = false;
	CONSTR_Finger_Finalize_Controls_Color_Module_Controls_Override = false;
	CONSTR_Finger_ResolveConnector_bIsConnected = false;
	CONSTR_Finger_Get_Module_Metadata_2_Found = false;
	CONSTR_Finger_Get_Module_Metadata_1_1_Found = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(179);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(15);
}

void FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Create_Bone_Chain_Secondary_Axis__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Create_Bone_Chain_Primary_Axis__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Control_Stack_at_Item_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Item_Item__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_1_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_3_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Control_Stack_at_Item_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_FindItemsWithMetadataTag_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_ResolveConnector_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Create_Bone_Chain_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetParent_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetParent_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_GetTransformItemArray_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_GetTransformItemArray_1_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_At_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_SetMetadataTag_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetChainItemArray_CachedChain);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetChainItemArray_CachedEnd);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetChainItemArray_CachedStart);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_HierarchyGetChainItemArray_Chain);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_ResolveConnector_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Control_Stack_at_Item_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Control_Stack_at_Item_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_ResolveConnector_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Create_Bone_Chain_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Control_Stack_at_Item_1_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Concat_A);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Multiply_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Set_Module_Metadata_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Finger_Add_Null_Above);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_CoreEquals_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_ResolveConnector_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_ResolveConnector_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Set_Module_Metadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Is_Right_Side_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_3_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_1_1_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Is_Right_Side_v2_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Finalize_Controls_Color_Module_Controls_Override);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_ResolveConnector_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Finger_Get_Module_Metadata_1_1_Found);
	Is_Right_Side_v2_85e3406e_ce5c9b65_Work_660.GetUserDefinedDependencies(OutDependencies);
	Create_Bone_Chain_f5195166_52799948_Work_676.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_706.GetUserDefinedDependencies(OutDependencies);
	Is_Right_Side_1d128873_23de8821_Work_709.GetUserDefinedDependencies(OutDependencies);
	Set_Closest_Bone_eb8c7e48_bec72bba_Work_715.GetUserDefinedDependencies(OutDependencies);
	Set_Closest_Bone_eb8c7e48_bec72bba_Work_718.GetUserDefinedDependencies(OutDependencies);
	Scale_Module_Controls_08834c22_8d4cb142_Work_723.GetUserDefinedDependencies(OutDependencies);
	Color_Module_Controls_d3c16e96_6ff05409_Work_740.GetUserDefinedDependencies(OutDependencies);
}

const FName& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FQuat& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4;
	return Value_1;
}

const double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FLinearColor& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

// /ControlRigModules/Modules58/Finger.Finger_C:CONSTR Finger
FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_Execute()
{ 
	namespace Literals = CONSTR_Finger_2ad25bd1_49c5d91f_Literals;

	Literals::InitializeLiterals();
	Work.Initialize();

	check(ExecuteContext.GetExtendedExecuteContext());
	FRigVMExtendedExecuteContext& ExtendedExecuteContext = *ExecuteContext.GetExtendedExecuteContext();
	// Copy the caller's slice state so GetOperandSlice works correctly inside this function.
	if (ExtendedExecuteContext.Frame)
	{
		Work.Frame.Slices = ExtendedExecuteContext.Frame->Slices;

		// Only the caller knows how wide the instruction index space BeginLoopSlice keys these by.
		// Grown rather than reset: offsets must keep advancing or a repeat call reuses slice indices.
		if (Work.Frame.SliceOffsetsPerInstruction.Num() < ExtendedExecuteContext.Frame->SliceOffsetsPerInstruction.Num())
		{
			Work.Frame.SliceOffsetsPerInstruction.SetNumZeroed(ExtendedExecuteContext.Frame->SliceOffsetsPerInstruction.Num());
		}
	}
	TGuardValue<FRigVMExecuteCallFrame*> FrameGuard(ExtendedExecuteContext.Frame, &Work.Frame);
	TGuardValue<int32> InstructionIndexGuard(ExecuteContext.InstructionIndex, ExecuteContext.InstructionIndex);

	// Declared up front: a block may call another that is only assigned further down.
	TFunction<ERigVMExecuteResult()> RunBlock_0118_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0120_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0121_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0123_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0125_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0126_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0128_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0129_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0176_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0177_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0178_RunInstructions;
	RunBlock_0118_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Count, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Index);
		FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Element, Literals::FWD_Finger_Get_Module_Metadata_3_1_Name, Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_SetMetadataTag_CachedIndex));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0120_True = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Literals::LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_Value, Work.LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0121_False = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Literals::LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_1_Value, Work.LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0123_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		// {"BlockIndex":128,"LazyValueName":"True_703_1","NativeType":"FRigElementKey","Operand":{"Direction":"Input","NativeType":"FRigElementKey","Property":535,"Type":"Work"}}
		static const FProperty* Lazy_True_703_1_Property = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_LazyProperties, True_703_1));
		TRigVMNativizedLazyValue<FRigElementKey> Lazy_True_703_1(Work.CONSTR_Finger_ResolveConnector_2_Result, Lazy_True_703_1_Property, 128, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0128_True();
		});
		// {"BlockIndex":129,"LazyValueName":"False_703_2","NativeType":"FRigElementKey","Operand":{"Direction":"Input","NativeType":"FRigElementKey","Property":543,"Type":"Work"}}
		static const FProperty* Lazy_False_703_2_Property = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_LazyProperties, False_703_2));
		TRigVMNativizedLazyValue<FRigElementKey> Lazy_False_703_2(Work.CONSTR_Finger_Item_Item__IO, Lazy_False_703_2_Property, 129, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0129_False();
		});
		ExtendedExecuteContext.BeginLoopSlice(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Count, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Index);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0177_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		while(Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_CoreEquals_3_Result, Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun);
			if(Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("True")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0125_True(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
			if(Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("False")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0126_False(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		if (const ERigVMExecuteResult BlockResult = RunBlock_0177_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_CoreEquals_3_Result, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_010
			static const FName DispatchName_703(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FRigElementKey,False:FRigElementKey,Result:FRigElementKey"));
			const FRigVMFunction* DispatchFn_703 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_703);
			if (!ensureMsgf(DispatchFn_703 && DispatchFn_703->Factory && DispatchFn_703->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FRigElementKey,False:FRigElementKey,Result:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_010_Condition_703_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_If_010_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_010_Result_703_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_If_010_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_703;
			MemoryHandles_703.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Condition), Invoke_RigVMDispatch_If_010_Condition_703_Prop, nullptr));
			MemoryHandles_703.Add(Lazy_True_703_1.GetMemoryHandle());
			MemoryHandles_703.Add(Lazy_False_703_2.GetMemoryHandle());
			MemoryHandles_703.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Result), Invoke_RigVMDispatch_If_010_Result_703_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_703;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_703(ExtendedExecuteContext.Factory, DispatchFn_703->Factory);
			(*DispatchFn_703->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_703, Predicates_703);
		}
		if (const ERigVMExecuteResult BlockResult = RunBlock_0178_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_Finger_At_Element), Work.CONSTR_Finger_Control_Stack_at_Item_1_Name);
		FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Element, Work.CONSTR_Finger_DISPATCH_RigVMDispatch_If_1_Result, Work.CONSTR_Finger_Control_Stack_at_Item_1_Name, Shape_Settings, Work.LocalVariable__CONSTR_Finger_Add_Null_Above, Literals::Axis_to_Bool_If_2_False, Literals::Axis_to_Bool_If_2_False, Literals::CONSTR_Finger_Control_Stack_at_Item_1_Secondary_Settings, Work.CONSTR_Finger_Control_Stack_at_Item_1_Control, Work.CONSTR_Finger_Control_Stack_at_Item_1_Null, Work.CONSTR_Finger_Control_Stack_at_Item_1_Secondary, Work.CONSTR_Finger_Control_Stack_at_Item_1_Bottom_Null, Literals::CONSTR_Finger_Concat_B, Literals::CONSTR_Finger_Control_Stack_at_Item_1_Null_Suffix, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Literals::Axis_to_Bool_If_2_False, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_706);
		{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_025
			static const FName DispatchName_707(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
			const FRigVMFunction* DispatchFn_707 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_707);
			if (!ensureMsgf(DispatchFn_707 && DispatchFn_707->Factory && DispatchFn_707->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_025_Name_707_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_025_Name));
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_025_NameSpace_707_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_025_NameSpace));
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_025_Value_707_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_025_Value));
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_025_Success_707_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_025_Success));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_707;
			MemoryHandles_707.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name), Invoke_RigDispatch_SetModuleMetadata_025_Name_707_Prop, nullptr));
			MemoryHandles_707.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_SetModuleMetadata_025_NameSpace_707_Prop, nullptr));
			MemoryHandles_707.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Control_Stack_at_Item_1_Control), Invoke_RigDispatch_SetModuleMetadata_025_Value_707_Prop, nullptr));
			MemoryHandles_707.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Success), Invoke_RigDispatch_SetModuleMetadata_025_Success_707_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_707;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_707(ExtendedExecuteContext.Factory, DispatchFn_707->Factory);
			(*DispatchFn_707->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_707, Predicates_707);
		}
		URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(Module_Settings), Work.CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane);
		FRigUnit_Is_Right_Side_1d128873_23de8821::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Control_Stack_at_Item_1_Control, Work.CONSTR_Finger_Is_Right_Side_Right_Side, Work.CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane, Work.Is_Right_Side_1d128873_23de8821_Work_709);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0125_True = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.LocalVariable__CONSTR_Finger_Add_Null_Above);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0126_False = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Literals::Axis_to_Bool_If_2_False, Work.LocalVariable__CONSTR_Finger_Add_Null_Above);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0128_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Parent_Control_Connector, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.CONSTR_Finger_ResolveConnector_2_Result, Work.CONSTR_Finger_ResolveConnector_2_bIsConnected);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0129_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0178_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.CONSTR_Finger_At_Element, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.CONSTR_Finger_HierarchyGetParent_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetParent_CachedParent));
		URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_Finger_HierarchyGetParent_Parent), Work.CONSTR_Finger_Concat_A);
		FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Concat_A, Literals::CONSTR_Finger_Concat_B, Work.CONSTR_Finger_Concat_Result);
		URigVMNativized::Copy(Literals::CONSTR_Finger_Item_Item, Work.CONSTR_Finger_Item_Item__IO);
		URigVMNativized::Copy(Work.CONSTR_Finger_Concat_Result, Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_Finger_Item_Item__IO));
		FRigUnit_Item::StaticExecute(ExecuteContext, const_cast<FRigElementKey&>(Work.CONSTR_Finger_Item_Item__IO));
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0176_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[176].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Start_Connector, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.CONSTR_Finger_ResolveConnector_Result, Work.CONSTR_Finger_ResolveConnector_bIsConnected);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0177_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[177].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_CoreEquals_017
			static const FName DispatchName_743(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
			const FRigVMFunction* DispatchFn_743 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_743);
			if (!ensureMsgf(DispatchFn_743 && DispatchFn_743->Factory && DispatchFn_743->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_017_A_743_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_017_A));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_017_B_743_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_017_B));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_017_Result_743_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_017_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_743;
			MemoryHandles_743.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_CoreEquals_017_A_743_Prop, nullptr));
			MemoryHandles_743.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_CoreEquals_017_B_743_Prop, nullptr));
			MemoryHandles_743.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_CoreEquals_3_Result), Invoke_RigVMDispatch_CoreEquals_017_Result_743_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_743;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_743(ExtendedExecuteContext.Factory, DispatchFn_743->Factory);
			(*DispatchFn_743->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_743, Predicates_743);
		}
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0178_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[178].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_Finger_Get_Module_Metadata_3_1_Name, Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace, Work.CONSTR_Finger_FindItemsWithMetadataTag_Items);
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_003
			static const FName DispatchName_745(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_745 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_745);
			if (!ensureMsgf(DispatchFn_745 && DispatchFn_745->Factory && DispatchFn_745->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_745_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_745_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_745_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_745;
			MemoryHandles_745.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_FindItemsWithMetadataTag_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_745_Prop, nullptr));
			MemoryHandles_745.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_745_Prop, nullptr));
			MemoryHandles_745.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_At_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_745_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_745;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_745(ExtendedExecuteContext.Factory, DispatchFn_745->Factory);
			(*DispatchFn_745->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_745, Predicates_745);
		}
		return ERigVMExecuteResult::Succeeded;
	};
	URigVMNativized::Copy(Literals::LocalVariableDefault__Is_Right_Side_is_on_right, Work.LocalVariable__CONSTR_Finger_Add_Null_Above);
	URigVMNativized::Copy(Literals::LocalVariableDefault__CONSTR_Finger_Axis_Pos_or_Neg, Work.LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	if (RunBlock_0176_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, End_Connector, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.CONSTR_Finger_ResolveConnector_1_Result, Work.CONSTR_Finger_ResolveConnector_1_bIsConnected);
	FRigUnit_HierarchyGetChainItemArray::StaticExecute(ExecuteContext, Work.CONSTR_Finger_ResolveConnector_Result, Work.CONSTR_Finger_ResolveConnector_1_Result, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Literals::Axis_to_Bool_If_2_False, Work.CONSTR_Finger_HierarchyGetChainItemArray_Chain, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetChainItemArray_CachedStart), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetChainItemArray_CachedEnd), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetChainItemArray_CachedChain));
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_024
		static const FName DispatchName_650(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool"));
		const FRigVMFunction* DispatchFn_650 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_650);
		if (!ensureMsgf(DispatchFn_650 && DispatchFn_650->Factory && DispatchFn_650->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_Name_650_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_NameSpace_650_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_Value_650_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_Success_650_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_650;
		MemoryHandles_650.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Name), Invoke_RigDispatch_SetModuleMetadata_024_Name_650_Prop, nullptr));
		MemoryHandles_650.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_SetModuleMetadata_024_NameSpace_650_Prop, nullptr));
		MemoryHandles_650.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_HierarchyGetChainItemArray_Chain), Invoke_RigDispatch_SetModuleMetadata_024_Value_650_Prop, nullptr));
		MemoryHandles_650.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Set_Module_Metadata_Success), Invoke_RigDispatch_SetModuleMetadata_024_Success_650_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_650;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_650(ExtendedExecuteContext.Factory, DispatchFn_650->Factory);
		(*DispatchFn_650->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_650, Predicates_650);
	}
	Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
	while(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
		static const FName DispatchName_652(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_652 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_652);
		if (!ensureMsgf(DispatchFn_652 && DispatchFn_652->Factory && DispatchFn_652->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_652_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_652_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_652_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_652_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_652_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_652_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_652;
		MemoryHandles_652.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_HierarchyGetChainItemArray_Chain), Invoke_RigVMDispatch_ArrayIterator_000_Array_652_Prop, nullptr));
		MemoryHandles_652.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_652_Prop, nullptr));
		MemoryHandles_652.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_652_Prop, nullptr));
		MemoryHandles_652.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_652_Prop, nullptr));
		MemoryHandles_652.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_652_Prop, nullptr));
		MemoryHandles_652.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_652_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_652;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_652(ExtendedExecuteContext.Factory, DispatchFn_652->Factory);
		(*DispatchFn_652->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_652, Predicates_652);
	}
	if(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0118_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	if (RunBlock_0176_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(Module_Settings), Work.CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane);
	FRigUnit_Is_Right_Side_v2_85e3406e_ce5c9b65::StaticExecute(ExecuteContext, Work.CONSTR_Finger_ResolveConnector_Result, Work.CONSTR_Finger_Is_Right_Side_v2_Right_Side, Work.CONSTR_Finger_Is_Right_Side_v2_Mirror_Plane, Work.Is_Right_Side_v2_85e3406e_ce5c9b65_Work_660);
	Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun = NAME_None;
	while(Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Is_Right_Side_v2_Right_Side, Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun);
	if(Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0120_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_Finger_RigVMFunction_ControlFlowBranch_5_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0121_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_668(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_668 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_668);
		if (!ensureMsgf(DispatchFn_668 && DispatchFn_668->Factory && DispatchFn_668->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_668_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_668_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_668_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_668_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_668_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_668;
		MemoryHandles_668.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_668_Prop, nullptr));
		MemoryHandles_668.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_668_Prop, nullptr));
		MemoryHandles_668.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_668_Prop, nullptr));
		MemoryHandles_668.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_2_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_668_Prop, nullptr));
		MemoryHandles_668.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_2_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_668_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_668;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_668(ExtendedExecuteContext.Factory, DispatchFn_668->Factory);
		(*DispatchFn_668->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_668, Predicates_668);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_003
		static const FName DispatchName_669(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_669 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_669);
		if (!ensureMsgf(DispatchFn_669 && DispatchFn_669->Factory && DispatchFn_669->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_669_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_669_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_669_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_669;
		MemoryHandles_669.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_2_Value), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_669_Prop, nullptr));
		MemoryHandles_669.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_669_Prop, nullptr));
		MemoryHandles_669.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_At_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_669_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_669;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_669(ExtendedExecuteContext.Factory, DispatchFn_669->Factory);
		(*DispatchFn_669->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_669, Predicates_669);
	}
	URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_Finger_At_2_Element), Work.CONSTR_Finger_Create_Bone_Chain_Name);
	FRigUnit_GetTransformItemArray::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Get_Module_Metadata_2_Value, Literals::Parent_Set_Transform_Space, Literals::Axis_to_Bool_If_2_False, Work.CONSTR_Finger_GetTransformItemArray_1_Transforms, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_GetTransformItemArray_1_CachedIndex));
	FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.CONSTR_Finger_At_2_Element, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.CONSTR_Finger_HierarchyGetParent_1_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetParent_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Finger_HierarchyGetParent_1_CachedParent));
	FRigVMFunction_MathDoubleMul::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Finger_Axis_Pos_or_Neg, Literals::LocalVariable__FunctionLibrary___CONSTR_Finger_VariableNode_32_2_1_Value, Work.CONSTR_Finger_Multiply_Result);
	URigVMNativized::Copy(Work.CONSTR_Finger_Multiply_Result, Resolve_PropertyPath_FVector_X(Work.CONSTR_Finger_Create_Bone_Chain_Primary_Axis__IO));
	URigVMNativized::Copy(Work.CONSTR_Finger_Multiply_Result, Resolve_PropertyPath_FVector_Y(Work.CONSTR_Finger_Create_Bone_Chain_Secondary_Axis__IO));
	FRigUnit_Create_Bone_Chain_f5195166_52799948::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Create_Bone_Chain_Name, Literals::CONSTR_Finger_Create_Bone_Chain_Optional_Suffix, Work.CONSTR_Finger_GetTransformItemArray_1_Transforms, Work.CONSTR_Finger_HierarchyGetParent_1_Parent, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Literals::Orient_Bones_Interpolate_T, Literals::Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale, Work.CONSTR_Finger_Create_Bone_Chain_Primary_Axis__IO, Work.CONSTR_Finger_Create_Bone_Chain_Secondary_Axis__IO, Work.CONSTR_Finger_Create_Bone_Chain_Bones, Literals::CONSTR_Finger_Create_Bone_Chain_Kind, Literals::Control_Stack_at_Position_Set_Transform_1_bInitial, Work.Create_Bone_Chain_f5195166_52799948_Work_676);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_024
		static const FName DispatchName_677(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool"));
		const FRigVMFunction* DispatchFn_677 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_677);
		if (!ensureMsgf(DispatchFn_677 && DispatchFn_677->Factory && DispatchFn_677->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_Name_677_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_NameSpace_677_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_Value_677_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_024_Success_677_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_024_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_677;
		MemoryHandles_677.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_Name), Invoke_RigDispatch_SetModuleMetadata_024_Name_677_Prop, nullptr));
		MemoryHandles_677.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_SetModuleMetadata_024_NameSpace_677_Prop, nullptr));
		MemoryHandles_677.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Create_Bone_Chain_Bones), Invoke_RigDispatch_SetModuleMetadata_024_Value_677_Prop, nullptr));
		MemoryHandles_677.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Set_Module_Metadata_1_Success), Invoke_RigDispatch_SetModuleMetadata_024_Success_677_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_677;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_677(ExtendedExecuteContext.Factory, DispatchFn_677->Factory);
		(*DispatchFn_677->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_677, Predicates_677);
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_679(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_679 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_679);
		if (!ensureMsgf(DispatchFn_679 && DispatchFn_679->Factory && DispatchFn_679->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_679_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_679_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_679_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_679_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_679_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_679;
		MemoryHandles_679.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_679_Prop, nullptr));
		MemoryHandles_679.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_679_Prop, nullptr));
		MemoryHandles_679.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_679_Prop, nullptr));
		MemoryHandles_679.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_3_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_679_Prop, nullptr));
		MemoryHandles_679.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_3_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_679_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_679;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_679(ExtendedExecuteContext.Factory, DispatchFn_679->Factory);
		(*DispatchFn_679->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_679, Predicates_679);
	}
	Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	while(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
		static const FName DispatchName_681(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_681 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_681);
		if (!ensureMsgf(DispatchFn_681 && DispatchFn_681->Factory && DispatchFn_681->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_681_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_681_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_681_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_681_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_681_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_681_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_681;
		MemoryHandles_681.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_3_Value), Invoke_RigVMDispatch_ArrayIterator_000_Array_681_Prop, nullptr));
		MemoryHandles_681.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_681_Prop, nullptr));
		MemoryHandles_681.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_681_Prop, nullptr));
		MemoryHandles_681.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_681_Prop, nullptr));
		MemoryHandles_681.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_681_Prop, nullptr));
		MemoryHandles_681.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_681_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_681;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_681(ExtendedExecuteContext.Factory, DispatchFn_681->Factory);
		(*DispatchFn_681->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_681, Predicates_681);
	}
	if(Work.CONSTR_Finger_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0123_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_713(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_713 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_713);
		if (!ensureMsgf(DispatchFn_713 && DispatchFn_713->Factory && DispatchFn_713->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_713_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_713_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_713_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_713_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_713_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_713;
		MemoryHandles_713.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_713_Prop, nullptr));
		MemoryHandles_713.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_713_Prop, nullptr));
		MemoryHandles_713.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_713_Prop, nullptr));
		MemoryHandles_713.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_3_1_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_713_Prop, nullptr));
		MemoryHandles_713.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_3_1_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_713_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_713;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_713(ExtendedExecuteContext.Factory, DispatchFn_713->Factory);
		(*DispatchFn_713->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_713, Predicates_713);
	}
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_714(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_714 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_714);
		if (!ensureMsgf(DispatchFn_714 && DispatchFn_714->Factory && DispatchFn_714->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_714_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_714_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_714_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_714_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_714_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_714;
		MemoryHandles_714.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_714_Prop, nullptr));
		MemoryHandles_714.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_714_Prop, nullptr));
		MemoryHandles_714.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_714_Prop, nullptr));
		MemoryHandles_714.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_1_1_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_714_Prop, nullptr));
		MemoryHandles_714.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_1_1_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_714_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_714;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_714(ExtendedExecuteContext.Factory, DispatchFn_714->Factory);
		(*DispatchFn_714->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_714, Predicates_714);
	}
	FRigUnit_Set_Closest_Bone_eb8c7e48_bec72bba::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Get_Module_Metadata_3_1_Value, Work.CONSTR_Finger_Get_Module_Metadata_1_1_Value, Work.Set_Closest_Bone_eb8c7e48_bec72bba_Work_715);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_Finger_FindItemsWithMetadataTag_1_Tag, Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace, Work.CONSTR_Finger_FindItemsWithMetadataTag_3_Items);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_717(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_717 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_717);
		if (!ensureMsgf(DispatchFn_717 && DispatchFn_717->Factory && DispatchFn_717->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_717_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_717_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_717_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_717_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_717_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_717;
		MemoryHandles_717.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_717_Prop, nullptr));
		MemoryHandles_717.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_717_Prop, nullptr));
		MemoryHandles_717.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_717_Prop, nullptr));
		MemoryHandles_717.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_1_1_1_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_717_Prop, nullptr));
		MemoryHandles_717.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Get_Module_Metadata_1_1_1_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_717_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_717;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_717(ExtendedExecuteContext.Factory, DispatchFn_717->Factory);
		(*DispatchFn_717->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_717, Predicates_717);
	}
	FRigUnit_Set_Closest_Bone_eb8c7e48_bec72bba::StaticExecute(ExecuteContext, Work.CONSTR_Finger_FindItemsWithMetadataTag_3_Items, Work.CONSTR_Finger_Get_Module_Metadata_1_1_1_Value, Work.Set_Closest_Bone_eb8c7e48_bec72bba_Work_718);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_Finger_FindItemsWithMetadataTag_1_Tag, Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace, Work.CONSTR_Finger_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(Module_Settings), Work.CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_007
		static const FName DispatchName_721(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool"));
		const FRigVMFunction* DispatchFn_721 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_721);
		if (!ensureMsgf(DispatchFn_721 && DispatchFn_721->Factory && DispatchFn_721->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Name_721_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_NameSpace_721_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Default_721_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Value_721_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Found_721_Prop = FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Finger_2ad25bd1_49c5d91f_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_721;
		MemoryHandles_721.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name), Invoke_RigDispatch_GetModuleMetadata_007_Name_721_Prop, nullptr));
		MemoryHandles_721.Add(FRigVMMemoryHandle((uint8*)&(Literals::Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace), Invoke_RigDispatch_GetModuleMetadata_007_NameSpace_721_Prop, nullptr));
		MemoryHandles_721.Add(FRigVMMemoryHandle((uint8*)&(Literals::Parent_Set_Transform_Weight), Invoke_RigDispatch_GetModuleMetadata_007_Default_721_Prop, nullptr));
		MemoryHandles_721.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value), Invoke_RigDispatch_GetModuleMetadata_007_Value_721_Prop, nullptr));
		MemoryHandles_721.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found), Invoke_RigDispatch_GetModuleMetadata_007_Found_721_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_721;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_721(ExtendedExecuteContext.Factory, DispatchFn_721->Factory);
		(*DispatchFn_721->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_721, Predicates_721);
	}
	URigVMNativized::Copy(Work.CONSTR_Finger_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value, Work.CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Finalize_Controls_FindItemsWithMetadataTag_3_Items, Work.CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Local_Scale, Work.CONSTR_Finger_Finalize_Controls_Scale_Module_Controls_Global_Scale, Work.Scale_Module_Controls_08834c22_8d4cb142_Work_723);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(Module_Settings), Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_Override);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(Module_Settings), Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(Module_Settings), Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(Module_Settings), Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor));
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409::StaticExecute(ExecuteContext, Work.CONSTR_Finger_Finalize_Controls_FindItemsWithMetadataTag_3_Items, Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_Override, Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_LeftColor, Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_RightColor, Work.CONSTR_Finger_Finalize_Controls_Color_Module_Controls_CenterColor, Work.Color_Module_Controls_d3c16e96_6ff05409_Work_740);
	// Jump Forward: Nothing to do here
}

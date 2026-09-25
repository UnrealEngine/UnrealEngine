// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "Forward_Reverse_Foot_784e3b42_1c64464e_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Forward_Reverse_Foot_784e3b42_1c64464e_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for Forward_Reverse_Foot_784e3b42_1c64464e. Safe to call multiple times.
void Forward_Reverse_Foot_784e3b42_1c64464e_Literals::InitializeLiterals()
{
	if (bLiteralsInitialized) return;
	bLiteralsInitialized = true;

	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.bUsePreferredRotationOrder = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Limits.bDrawLimits = true;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Shape.bVisible = true;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Shape.Name = TEXT("Default");
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Proxy.bIsProxy = false;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Proxy.DrivenControls.Reset();
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.FilteredChannels.Reset();
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.DisplayName = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.bSelectable = true;
	CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	CONSTR_Foot_SpawnControl_Settings.PrimaryAxis = ERigControlAxis::X;
	CONSTR_Foot_SpawnControl_Settings.bIsScale = false;
	CONSTR_Foot_SpawnControl_Settings.Limits.Limit.bMinimum = true;
	CONSTR_Foot_SpawnControl_Settings.Limits.Limit.bMaximum = true;
	CONSTR_Foot_SpawnControl_Settings.Limits.MinValue = 0.000000f;
	CONSTR_Foot_SpawnControl_Settings.Limits.MaxValue = 100.000000f;
	CONSTR_Foot_SpawnControl_Settings.Limits.bDrawLimits = true;
	CONSTR_Foot_SpawnControl_Settings.Shape.bVisible = false;
	CONSTR_Foot_SpawnControl_Settings.Shape.Name = TEXT("Default");
	CONSTR_Foot_SpawnControl_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_Foot_SpawnControl_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_Foot_SpawnControl_Settings.Proxy.bIsProxy = false;
	CONSTR_Foot_SpawnControl_Settings.Proxy.DrivenControls.Reset();
	CONSTR_Foot_SpawnControl_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_Foot_SpawnControl_Settings.DisplayName = TEXT("");
	CONSTR_Foot_SpawnControl_Settings.bSelectable = true;
	CONSTR_Foot_SpawnControl_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	CONSTR_Foot_AimBoneMath_DebugSettings.bEnabled = false;
	CONSTR_Foot_AimBoneMath_DebugSettings.Scale = 10.000000f;
	CONSTR_Foot_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_Foot_AimBoneMath_Secondary.Weight = 1.000000f;
	CONSTR_Foot_AimBoneMath_Secondary.Axis = FVector(0.000000,0.000000,-1.000000);
	CONSTR_Foot_AimBoneMath_Secondary.Target = FVector(1.000000,0.000000,0.000000);
	CONSTR_Foot_AimBoneMath_Secondary.Kind = EControlRigVectorKind::Location;
	CONSTR_Foot_AimBoneMath_Secondary.Space.Type = ERigElementType::Bone;
	CONSTR_Foot_AimBoneMath_Secondary.Space.Name = TEXT("");
	CONSTR_Foot_Set_Transform_1_Value = FQuat(-0.500000,0.500000,-0.500000,0.500000);
	Setup_Reverse_Foot_If_1_True = FVector(-1.000000,1.000000,1.000000);
	Setup_Reverse_Foot_If_1_False = FVector(1.000000,1.000000,1.000000);
	Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector(1.000000,0.000000,0.000000);
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Connector.Type = ERigElementType::Connector;
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Connector.Name = TEXT("Settings Control");
	ConstructionGraph___CONSTR_Foot_Parent_Control_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___CONSTR_Foot_Parent_Control_Connector.Name = TEXT("Parent Control");
	LocalVariableDefault__CONSTR_Foot_heel_bone.Type = ERigElementType::None;
	LocalVariableDefault__CONSTR_Foot_heel_bone.Name = TEXT("");
	RigVMModel_Post_Forwards_Solve_Graph___Forward_Foot_Toes_Space.Type = ERigElementType::Null;
	RigVMModel_Post_Forwards_Solve_Graph___Forward_Foot_Toes_Space.Name = TEXT("toes_l_space");
	LocalVariableDefault__Control_Stack_at_Position_the_control.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_control.Name = TEXT("");
	LocalVariableDefault__Control_Stack_at_Position_the_null.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_null.Name = TEXT("");
	Forward_Reverse_Foot_2_BK_Buffers.SetNum(3);
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Default = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
	CONSTR_Foot_ResolveConnector_3_2_Connector.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_3_2_Connector.Name = TEXT("Foot Primary");
	RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_Search_for.SetNum(1);
	RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_Search_for[0] = TEXT("foot");
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Parents.SetNum(1);
	Control_Stack_at_Position_SpawnControl_Parent.Type = ERigElementType::Bone;
	Control_Stack_at_Position_SpawnControl_Parent.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_4_1_Connector.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_4_1_Connector.Name = TEXT("Ball Bone");
	CONSTR_Foot_ResolveConnector_4_2_Connector.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_4_2_Connector.Name = TEXT("Foot Bone");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = TEXT("Bottom Null");
	Add_Null_Above_Replace_New = NAME_None;
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Secondary");
	Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Name = TEXT("Item");
	Control_Stack_at_Position_SetMetadataTag_Tag = TEXT("Controls");
	Control_Stack_at_Position_Concat_2_B = TEXT("_sec");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Color Center");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Null");
	Control_Stack_at_Position_Concat_1_1_B = TEXT("_ctrl_null");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = TEXT("Color left");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("Color Right");
	Color_Module_Controls_Get_Module_Metadata_4_1_Name = TEXT("Mirror Axis");
	CONSTR_Foot_Concat_1_1_Concat_1_B = TEXT("ball_ik");
	CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_B = TEXT("ball");
	CONSTR_Foot_Control_Stack_at_Item_2_1_Control_Suffix = TEXT("_fk_ctrl");
	LocalVariableDefault__CONSTR_Foot_prefix = NAME_None;
	CONSTR_Foot_Concat_1_1_2_Concat_1_B = TEXT("heel_null");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Name = TEXT("Foot Roll Control");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = TEXT("Foot Roll Buffer");
	CONSTR_Foot_Concat_Concat_B = TEXT("_");
	CONSTR_Foot_Concat_Concat_1_B = TEXT("heel");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Name = TEXT("Heel IK Control");
	CONSTR_Foot_Concat_1_Concat_1_B = TEXT("tip");
	CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = TEXT("Control Size");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Name = TEXT("tip buffer");
	Get_Metadata_Name = TEXT("fk_ik_switch");
	RigVMModel_Connector_Event_Graph___If_False = TEXT("foot_l");
	CONSTR_Foot_Control_Stack_at_Item_Control_Suffix = TEXT("_ctrl");
	ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_1_1_Name = TEXT("Foot Control");
	ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Effector Null");
	RigVMModel_Connector_Event_Graph___CollectionNameSearchArray_1_1_PartialName = TEXT("corrective");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Name = TEXT("Foot BK Control");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Name = TEXT("Foot BK Buffer");
	CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_B = TEXT("foot_ik");
	CONSTR_Foot_Concat_1_1_1_1_Concat_1_B = TEXT("roll");
	DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Current FK IK Switch");
	CONSTR_Foot_Control_Stack_at_Item_Null_Suffix = TEXT("_null");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Name = TEXT("Ball IK Control");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Name = TEXT("Tip Control");
	CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_B = TEXT("Blend");
	CONSTR_Foot_Concat_1_1_1_Concat_1_B = TEXT("bk");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Name = TEXT("Ball FK Control");
	RigVMModel_Connector_Event_Graph___If_True = TEXT("foot_r");
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = TEXT("Settings Control");
	ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("FK Parent");
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Name = TEXT("heel buffer");
	CONSTR_Foot_Concat_1_1_2_1_Concat_1_B = TEXT("tip_null");
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.TranslationFilter.bX = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.TranslationFilter.bY = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.TranslationFilter.bZ = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.RotationFilter.bX = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.RotationFilter.bY = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.RotationFilter.bZ = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.ScaleFilter.bX = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.ScaleFilter.bY = true;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_Filter.ScaleFilter.bZ = true;
	Forward_Reverse_Foot_Subtract_A = 1.000000;
	Forward_Reverse_Foot_2_Roll_Blend = 0.500000;
	Forward_Reverse_Foot_2_Roll_Clamp = 40.000000f;
	Forward_Reverse_Foot_MathFloatClamp_1_Maximum = 180.000000f;
	LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = -1.000000f;
	ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.001000f;
	Forward_Reverse_Foot_RigUnit_SetTransform_Weight = 1.000000f;
	Forward_Reverse_Foot_MathIntSub_B = 1;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
	RigVMModel_Backwards_Solve_Graph___ParentConstraint_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	Forward_Foot_SendEvent_2_1_2_Event = ERigEvent::RequestAutoKey;
	Axis_to_Bool_If_2_False = false;
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = ERigMetaDataNameSpace::Root;
	CONSTR_Foot_ResolveConnector_4_SkipSocket = false;
	Is_Right_Side_v2_GetTransform_1_Space = ERigVMTransformSpace::GlobalSpace;
	RigVMModel_Connector_Event_Graph___CollectionNameSearchArray_1_1_TypeToSearch = ERigElementType::Bone;
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace = ERigMetaDataNameSpace::Self;
	Forward_Reverse_Foot_RigUnit_SetTransform_Space = ERigVMTransformSpace::LocalSpace;
	RigVMModel_Backwards_Solve_Graph___SwitchParent_Mode = ERigSwitchParentMode::ParentItem;
	LocalVariableDefault__Is_Right_Side_v2_is_on_right = false;
	Get_Metadata_NameSpace = ERigMetaDataNameSpace::Parent;
}

// Initializes work memory defaults for Forward_Reverse_Foot_784e3b42_1c64464e. Safe to call multiple times.
void FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	Forward_Reverse_Foot_ArrayGetAtIndex_1_1_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayGetAtIndex_1_1_Element.Name = TEXT("");
	Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_GetTransform_1_1_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_SetTransform_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_ArrayGetAtIndex_3_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayGetAtIndex_3_Element.Name = TEXT("");
	Forward_Reverse_Foot_ArrayIterator_1_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayIterator_1_Element.Name = TEXT("");
	Forward_Reverse_Foot_ArrayIterator_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayIterator_Element.Name = TEXT("");
	Forward_Reverse_Foot_RigUnit_GetTransform_3_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_GetTransform_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_SetTransform_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_ArrayGetAtIndex_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayGetAtIndex_Element.Name = TEXT("");
	Forward_Reverse_Foot_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
	Forward_Reverse_Foot_HierarchyGetParent_Parent.Name = TEXT("");
	Forward_Reverse_Foot_HierarchyGetParent_CachedChild.SetNum(1);
	Forward_Reverse_Foot_HierarchyGetParent_CachedParent.SetNum(1);
	Forward_Reverse_Foot_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayGetAtIndex_1_Element.Name = TEXT("");
	Forward_Reverse_Foot_ProjectTransformToNewParent_CachedChild.SetNum(1);
	Forward_Reverse_Foot_ProjectTransformToNewParent_CachedOldParent.SetNum(1);
	Forward_Reverse_Foot_ProjectTransformToNewParent_CachedNewParent.SetNum(1);
	Forward_Reverse_Foot_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayGetAtIndex_2_Element.Name = TEXT("");
	Forward_Reverse_Foot_RigUnit_SetRotation_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_GetTransform_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_RigUnit_SetRotation_1_1_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element.Type = ERigElementType::None;
	Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element.Name = TEXT("");
	Forward_Reverse_Foot_RigUnit_GetTransform_2_CachedIndex.SetNum(1);
	Forward_Reverse_Foot_ArrayIterator_1_BlockToRun = NAME_None;
	Forward_Reverse_Foot_ArrayIterator_BlockToRun = NAME_None;
	Forward_Reverse_Foot_MathFloatMul_1_B = 1.000000f;
	LocalVariable__Forward_Reverse_Foot_IK_Mode = false;
	LocalVariable__Forward_Reverse_Foot_Right_Side = false;
	Forward_Reverse_Foot_Is_Right_Side_v2_Right_Side = false;
	Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Condition = false;
	Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Condition = false;
	Forward_Reverse_Foot_If_Condition = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(174);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(1);
}

void FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ProjectTransformToNewParent_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMakeAbsolute_1_Global);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_1_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_1_2_B__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMakeRelative_1_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_4_A__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_1_1_B__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_1_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_1_B__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMakeAbsolute_Global);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMakeRelative_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_3_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathTransformMul_2_A__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionToRotator_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_SetRotation_1_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionToRotator_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_SetRotation_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionFromRotator_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionFromRotator_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionFromRotator_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionFromRotator_1_1_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionToRotator_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathQuaternionToRotator_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayGetAtIndex_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_1_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_SetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayClone_Clone);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayGetAtIndex_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_3_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_SetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ProjectTransformToNewParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ProjectTransformToNewParent_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ProjectTransformToNewParent_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_SetRotation_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_SetControlVisibility_1_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_SetRotation_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_SetControlVisibility_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_RigUnit_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_Subtract_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_Subtract_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatClamp_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_True);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatClamp_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatNegate_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathIntToFloat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatNegate_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatMul_1_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatNegate_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathIntSub_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatSub_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatMul_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatMul_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathFloatClamp_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__Forward_Reverse_Foot_IK_Mode);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__Forward_Reverse_Foot_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_Is_Right_Side_v2_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Reverse_Foot_MathIntEquals_Result);
	Is_Right_Side_v2_ce01c8c6_ce5c9b65_Work_165.GetUserDefinedDependencies(OutDependencies);
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRotator_Yaw(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Yaw(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRotator_Yaw(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Yaw;
	return Value_1;
}

const FQuat& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FName& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRotator_Pitch(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Pitch(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRotator_Pitch(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Pitch;
	return Value_1;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRotator_Roll(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Roll(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRotator_Roll(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Roll;
	return Value_1;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

// /ControlRigModules/Modules58/Foot.Foot_C:Forward Reverse Foot
FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_Execute()
{ 
	namespace Literals = Forward_Reverse_Foot_784e3b42_1c64464e_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0018_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0020_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0021_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0022_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0024_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0025_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0026_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0171_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0172_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0173_RunInstructions;
	RunBlock_0018_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.Forward_Reverse_Foot_ArrayIterator_1_Count, Work.Forward_Reverse_Foot_ArrayIterator_1_Index);
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayIterator_1_Element, Literals::Forward_Reverse_Foot_SetControlVisibility_Pattern, Work.LocalVariable__Forward_Reverse_Foot_IK_Mode, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_SetControlVisibility_CachedControlIndices));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0020_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0171_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Work.Forward_Reverse_Foot_MathFloatClamp_1_Result, Work.Forward_Reverse_Foot_Subtract_B);
		FRigVMFunction_MathDoubleSub::StaticExecute(ExecuteContext, Literals::Forward_Reverse_Foot_Subtract_A, Work.Forward_Reverse_Foot_Subtract_B, Work.Forward_Reverse_Foot_Subtract_Result);
		URigVMNativized::Copy(Work.Forward_Reverse_Foot_Subtract_Result, Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_True);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0021_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0171_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0022_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		// {"BlockIndex":24,"LazyValueName":"True_214_1","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":131,"Type":"Work"}}
		static const FProperty* Lazy_True_214_1_Property = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties, True_214_1));
		TRigVMNativizedLazyValue<float> Lazy_True_214_1(Work.Forward_Reverse_Foot_MathFloatClamp_2_Result, Lazy_True_214_1_Property, 24, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0024_True();
		});
		// {"BlockIndex":25,"LazyValueName":"False_214_2","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":132,"Type":"Work"}}
		static const FProperty* Lazy_False_214_2_Property = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties, False_214_2));
		TRigVMNativizedLazyValue<float> Lazy_False_214_2(Work.Forward_Reverse_Foot_MathFloatNegate_2_Result, Lazy_False_214_2_Property, 25, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0025_False();
		});
		ExtendedExecuteContext.BeginLoopSlice(Work.Forward_Reverse_Foot_ArrayIterator_Count, Work.Forward_Reverse_Foot_ArrayIterator_Index);
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayIterator_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_1_CachedIndex));
		URigVMNativized::Copy(Work.LocalVariable__Forward_Reverse_Foot_Right_Side, Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_003
			static const FName DispatchName_214(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
			const FRigVMFunction* DispatchFn_214 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_214);
			if (!ensureMsgf(DispatchFn_214 && DispatchFn_214->Factory && DispatchFn_214->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_003_Condition_214_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_003_Result_214_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_214;
			MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Condition), Invoke_RigVMDispatch_If_003_Condition_214_Prop, nullptr));
			MemoryHandles_214.Add(Lazy_True_214_1.GetMemoryHandle());
			MemoryHandles_214.Add(Lazy_False_214_2.GetMemoryHandle());
			MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Result), Invoke_RigVMDispatch_If_003_Result_214_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_214;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_214(ExtendedExecuteContext.Factory, DispatchFn_214->Factory);
			(*DispatchFn_214->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_214, Predicates_214);
		}
		URigVMNativized::Copy(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_1_Result, Resolve_PropertyPath_FRotator_Yaw(Work.Forward_Reverse_Foot_MathQuaternionFromRotator_1_1_Value__IO));
		FRigVMFunction_MathQuaternionFromRotatorV2::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathQuaternionFromRotator_1_1_Value__IO, Work.Forward_Reverse_Foot_MathQuaternionFromRotator_1_1_Result);
		URigVMNativized::Copy(Work.Forward_Reverse_Foot_MathQuaternionFromRotator_1_1_Result, Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_MathTransformMul_1_1_B__IO));
		FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_1_Transform, Work.Forward_Reverse_Foot_MathTransformMul_1_1_B__IO, Work.Forward_Reverse_Foot_MathTransformMul_1_1_Result);
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_MathTransformMul_1_1_Result), Work.Forward_Reverse_Foot_RigUnit_SetRotation_1_1_Value);
		FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayIterator_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_RigUnit_SetRotation_1_1_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_SetRotation_1_1_CachedIndex));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0024_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0172_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0025_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0172_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatNegate::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathFloatClamp_2_Result, Work.Forward_Reverse_Foot_MathFloatNegate_2_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0026_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0173_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0171_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[171].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Roll_Control, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_RigUnit_GetTransform_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_RigUnit_GetTransform_Transform), Work.Forward_Reverse_Foot_MathQuaternionToRotator_Value);
		FRigVMFunction_MathQuaternionToRotator::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathQuaternionToRotator_Value, Work.Forward_Reverse_Foot_MathQuaternionToRotator_Result);
		URigVMNativized::Copy(Resolve_PropertyPath_FRotator_Yaw(Work.Forward_Reverse_Foot_MathQuaternionToRotator_Result), Work.Forward_Reverse_Foot_MathFloatClamp_1_Value);
		FRigVMFunction_MathFloatClamp::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathFloatClamp_1_Value, Literals::Forward_Reverse_Foot_MathFloatClamp_1_Minimum, Literals::Forward_Reverse_Foot_MathFloatClamp_1_Maximum, Work.Forward_Reverse_Foot_MathFloatClamp_1_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0172_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[172].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		// {"BlockIndex":26,"LazyValueName":"False_264_2","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":178,"Type":"Work"}}
		static const FProperty* Lazy_False_264_2_Property = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties, False_264_2));
		TRigVMNativizedLazyValue<float> Lazy_False_264_2(Work.Forward_Reverse_Foot_MathFloatMul_1_Result, Lazy_False_264_2_Property, 26, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0026_False();
		});
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Roll_Control, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_RigUnit_GetTransform_2_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_2_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_RigUnit_GetTransform_2_Transform), Work.Forward_Reverse_Foot_MathQuaternionToRotator_1_Value);
		FRigVMFunction_MathQuaternionToRotator::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathQuaternionToRotator_1_Value, Work.Forward_Reverse_Foot_MathQuaternionToRotator_1_Result);
		URigVMNativized::Copy(Resolve_PropertyPath_FRotator_Yaw(Work.Forward_Reverse_Foot_MathQuaternionToRotator_1_Result), Work.Forward_Reverse_Foot_MathFloatNegate_1_Value);
		FRigVMFunction_MathFloatNegate::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathFloatNegate_1_Value, Work.Forward_Reverse_Foot_MathFloatNegate_1_Result);
		FRigVMFunction_MathIntToFloat::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayIterator_Index, Work.Forward_Reverse_Foot_MathIntToFloat_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0173_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathIntToFloat_Result, Work.Forward_Reverse_Foot_MathFloatMul_1_Result, Work.Forward_Reverse_Foot_MathFloatMul_Result);
		FRigVMFunction_MathFloatSub::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathFloatNegate_1_Result, Work.Forward_Reverse_Foot_MathFloatMul_Result, Work.Forward_Reverse_Foot_MathFloatSub_Result);
		FRigVMFunction_MathIntSub::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayIterator_Count, Literals::Forward_Reverse_Foot_MathIntSub_B, Work.Forward_Reverse_Foot_MathIntSub_Result);
		{ // Dispatch: Invoke_RigVMDispatch_CoreEquals_013
			static const FName DispatchName_260(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
			const FRigVMFunction* DispatchFn_260 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_260);
			if (!ensureMsgf(DispatchFn_260 && DispatchFn_260->Factory && DispatchFn_260->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_013_A_260_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_013_A));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_013_B_260_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_013_B));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_013_Result_260_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_013_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_260;
			MemoryHandles_260.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_Index), Invoke_RigVMDispatch_CoreEquals_013_A_260_Prop, nullptr));
			MemoryHandles_260.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_MathIntSub_Result), Invoke_RigVMDispatch_CoreEquals_013_B_260_Prop, nullptr));
			MemoryHandles_260.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_MathIntEquals_Result), Invoke_RigVMDispatch_CoreEquals_013_Result_260_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_260;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_260(ExtendedExecuteContext.Factory, DispatchFn_260->Factory);
			(*DispatchFn_260->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_260, Predicates_260);
		}
		URigVMNativized::Copy(Work.Forward_Reverse_Foot_MathIntEquals_Result, Work.Forward_Reverse_Foot_If_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_003
			static const FName DispatchName_264(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
			const FRigVMFunction* DispatchFn_264 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_264);
			if (!ensureMsgf(DispatchFn_264 && DispatchFn_264->Factory && DispatchFn_264->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_003_True_264_Property = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_True));
			static const FProperty* Invoke_RigVMDispatch_If_003_Condition_264_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_003_Result_264_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_264;
			MemoryHandles_264.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_If_Condition), Invoke_RigVMDispatch_If_003_Condition_264_Prop, nullptr));
			{
				TRigVMNativizedLazyValue<float> LazyArg_264_1(Literals::Forward_Reverse_Foot_MathFloatClamp_1_Maximum, Invoke_RigVMDispatch_If_003_True_264_Property);
				MemoryHandles_264.Add(LazyArg_264_1.GetMemoryHandle());
			}
			MemoryHandles_264.Add(Lazy_False_264_2.GetMemoryHandle());
			MemoryHandles_264.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_If_Result), Invoke_RigVMDispatch_If_003_Result_264_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_264;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_264(ExtendedExecuteContext.Factory, DispatchFn_264->Factory);
			(*DispatchFn_264->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_264, Predicates_264);
		}
		FRigVMFunction_MathFloatClamp::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathFloatSub_Result, Literals::Forward_Reverse_Foot_MathFloatClamp_1_Minimum, Work.Forward_Reverse_Foot_If_Result, Work.Forward_Reverse_Foot_MathFloatClamp_2_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0173_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0173_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[173].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		URigVMNativized::Copy(Roll_Blend, Work.Forward_Reverse_Foot_MathFloatMul_1_B);
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Roll_Clamp, Work.Forward_Reverse_Foot_MathFloatMul_1_B, Work.Forward_Reverse_Foot_MathFloatMul_1_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	// {"BlockIndex":20,"LazyValueName":"True_185_1","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":104,"Type":"Work"}}
	static const FProperty* Lazy_True_185_1_Property = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties, True_185_1));
	TRigVMNativizedLazyValue<float> Lazy_True_185_1(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_True, Lazy_True_185_1_Property, 20, [&]() -> ERigVMExecuteResult
	{
		return RunBlock_0020_True();
	});
	// {"BlockIndex":21,"LazyValueName":"False_185_2","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":101,"Type":"Work"}}
	static const FProperty* Lazy_False_185_2_Property = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_LazyProperties, False_185_2));
	TRigVMNativizedLazyValue<float> Lazy_False_185_2(Work.Forward_Reverse_Foot_MathFloatClamp_1_Result, Lazy_False_185_2_Property, 21, [&]() -> ERigVMExecuteResult
	{
		return RunBlock_0021_False();
	});
	URigVMNativized::Copy(Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.LocalVariable__Forward_Reverse_Foot_IK_Mode);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.LocalVariable__Forward_Reverse_Foot_Right_Side);
	URigVMNativized::Copy(FK_or_IK, Work.LocalVariable__Forward_Reverse_Foot_IK_Mode);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_Is_Right_Side_v2_ce01c8c6_ce5c9b65::StaticExecute(ExecuteContext, Roll_Control, Work.Forward_Reverse_Foot_Is_Right_Side_v2_Right_Side, Mirror_Plane, Work.Is_Right_Side_v2_ce01c8c6_ce5c9b65_Work_165);
	URigVMNativized::Copy(Work.Forward_Reverse_Foot_Is_Right_Side_v2_Right_Side, Work.LocalVariable__Forward_Reverse_Foot_Right_Side);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.Forward_Reverse_Foot_ArrayIterator_1_BlockToRun = NAME_None;
	while(Work.Forward_Reverse_Foot_ArrayIterator_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
		static const FName DispatchName_169(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_169 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_169);
		if (!ensureMsgf(DispatchFn_169 && DispatchFn_169->Factory && DispatchFn_169->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_169_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_169_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_169_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_169_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_169_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_169_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_169;
		MemoryHandles_169.Add(FRigVMMemoryHandle((uint8*)&(BK_Controls), Invoke_RigVMDispatch_ArrayIterator_000_Array_169_Prop, nullptr));
		MemoryHandles_169.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_1_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_169_Prop, nullptr));
		MemoryHandles_169.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_1_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_169_Prop, nullptr));
		MemoryHandles_169.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_1_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_169_Prop, nullptr));
		MemoryHandles_169.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_169_Prop, nullptr));
		MemoryHandles_169.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_169_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_169;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_169(ExtendedExecuteContext.Factory, DispatchFn_169->Factory);
		(*DispatchFn_169->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_169, Predicates_169);
	}
	if(Work.Forward_Reverse_Foot_ArrayIterator_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0018_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Roll_Control, Literals::Forward_Reverse_Foot_SetControlVisibility_Pattern, Work.LocalVariable__Forward_Reverse_Foot_IK_Mode, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_SetControlVisibility_1_CachedControlIndices));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_177(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_177 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_177);
		if (!ensureMsgf(DispatchFn_177 && DispatchFn_177->Factory && DispatchFn_177->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_177_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_177_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_177_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_177;
		MemoryHandles_177.Add(FRigVMMemoryHandle((uint8*)&(BK_Buffers), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_177_Prop, nullptr));
		MemoryHandles_177.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_177_Prop, nullptr));
		MemoryHandles_177.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayGetAtIndex_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_177_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_177;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_177(ExtendedExecuteContext.Factory, DispatchFn_177->Factory);
		(*DispatchFn_177->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_177, Predicates_177);
	}
	URigVMNativized::Copy(Work.LocalVariable__Forward_Reverse_Foot_Right_Side, Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Condition);
	// Jump Forward: Nothing to do here
	{ // Dispatch: Invoke_RigVMDispatch_If_003
		static const FName DispatchName_185(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
		const FRigVMFunction* DispatchFn_185 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_185);
		if (!ensureMsgf(DispatchFn_185 && DispatchFn_185->Factory && DispatchFn_185->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_If_003_Condition_185_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_Condition));
		static const FProperty* Invoke_RigVMDispatch_If_003_Result_185_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_If_003_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_185;
		MemoryHandles_185.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Condition), Invoke_RigVMDispatch_If_003_Condition_185_Prop, nullptr));
		MemoryHandles_185.Add(Lazy_True_185_1.GetMemoryHandle());
		MemoryHandles_185.Add(Lazy_False_185_2.GetMemoryHandle());
		MemoryHandles_185.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Result), Invoke_RigVMDispatch_If_003_Result_185_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_185;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_185(ExtendedExecuteContext.Factory, DispatchFn_185->Factory);
		(*DispatchFn_185->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_185, Predicates_185);
	}
	URigVMNativized::Copy(Work.Forward_Reverse_Foot_DISPATCH_RigVMDispatch_If_Result, Resolve_PropertyPath_FRotator_Yaw(Work.Forward_Reverse_Foot_MathQuaternionFromRotator_Value__IO));
	FRigVMFunction_MathQuaternionFromRotatorV2::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathQuaternionFromRotator_Value__IO, Work.Forward_Reverse_Foot_MathQuaternionFromRotator_Result);
	URigVMNativized::Copy(Work.Forward_Reverse_Foot_MathQuaternionFromRotator_Result, Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_MathTransformMul_2_A__IO));
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_189(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_189 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_189);
		if (!ensureMsgf(DispatchFn_189 && DispatchFn_189->Factory && DispatchFn_189->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_189_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_189_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_189_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_189;
		MemoryHandles_189.Add(FRigVMMemoryHandle((uint8*)&(BK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_189_Prop, nullptr));
		MemoryHandles_189.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_189_Prop, nullptr));
		MemoryHandles_189.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayGetAtIndex_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_189_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_189;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_189(ExtendedExecuteContext.Factory, DispatchFn_189->Factory);
		(*DispatchFn_189->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_189, Predicates_189);
	}
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_1_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_CachedIndex));
	FRigVMFunction_MathTransformMakeRelative::StaticExecute(ExecuteContext, Literals::Forward_Reverse_Foot_MathTransformMakeRelative_Global, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_Transform, Work.Forward_Reverse_Foot_MathTransformMakeRelative_Local);
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_MathTransformMul_1_B__IO));
	FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMakeRelative_Local, Work.Forward_Reverse_Foot_MathTransformMul_1_B__IO, Work.Forward_Reverse_Foot_MathTransformMul_1_Result);
	FRigVMFunction_MathTransformMakeAbsolute::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMul_1_Result, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_Transform, Work.Forward_Reverse_Foot_MathTransformMakeAbsolute_Global);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_195(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_195 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_195);
		if (!ensureMsgf(DispatchFn_195 && DispatchFn_195->Factory && DispatchFn_195->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_195_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_195_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_195_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_195;
		MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(BK_Buffers), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_195_Prop, nullptr));
		MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_195_Prop, nullptr));
		MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayGetAtIndex_3_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_195_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_195;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_195(ExtendedExecuteContext.Factory, DispatchFn_195->Factory);
		(*DispatchFn_195->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_195, Predicates_195);
	}
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_3_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_CachedIndex));
	FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMakeAbsolute_Global, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_Transform, Work.Forward_Reverse_Foot_MathTransformMul_Result);
	FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMul_2_A__IO, Work.Forward_Reverse_Foot_MathTransformMul_Result, Work.Forward_Reverse_Foot_MathTransformMul_2_Result);
	FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_2_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_MathTransformMul_2_Result, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_SetTransform_CachedIndex));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayClone_010
		static const FName DispatchName_201(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<FRigElementKey>,Clone:TArray<FRigElementKey>"));
		const FRigVMFunction* DispatchFn_201 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_201);
		if (!ensureMsgf(DispatchFn_201 && DispatchFn_201->Factory && DispatchFn_201->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<FRigElementKey>,Clone:TArray<FRigElementKey>' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_010_Array_201_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_010_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_010_Clone_201_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_010_Clone));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_201;
		MemoryHandles_201.Add(FRigVMMemoryHandle((uint8*)&(BK_Buffers), Invoke_RigVMDispatch_ArrayClone_010_Array_201_Prop, nullptr));
		MemoryHandles_201.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayClone_Clone), Invoke_RigVMDispatch_ArrayClone_010_Clone_201_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_201;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_201(ExtendedExecuteContext.Factory, DispatchFn_201->Factory);
		(*DispatchFn_201->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_201, Predicates_201);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayRemove_011
		static const FName DispatchName_202(TEXT("DISPATCH_RigVMDispatch_ArrayRemove::Array:TArray<FRigElementKey>,Index:int32"));
		const FRigVMFunction* DispatchFn_202 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_202);
		if (!ensureMsgf(DispatchFn_202 && DispatchFn_202->Factory && DispatchFn_202->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayRemove::Array:TArray<FRigElementKey>,Index:int32' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayRemove_011_Array_202_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayRemove_011_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayRemove_011_Index_202_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayRemove_011_Index));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_202;
		MemoryHandles_202.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayClone_Clone), Invoke_RigVMDispatch_ArrayRemove_011_Array_202_Prop, nullptr));
		MemoryHandles_202.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayRemove_011_Index_202_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_202;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_202(ExtendedExecuteContext.Factory, DispatchFn_202->Factory);
		(*DispatchFn_202->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_202, Predicates_202);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayReverse_012
		static const FName DispatchName_203(TEXT("DISPATCH_RigVMDispatch_ArrayReverse::Array:TArray<FRigElementKey>"));
		const FRigVMFunction* DispatchFn_203 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_203);
		if (!ensureMsgf(DispatchFn_203 && DispatchFn_203->Factory && DispatchFn_203->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayReverse::Array:TArray<FRigElementKey>' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayReverse_012_Array_203_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayReverse_012_Array));
		TArray<FRigVMMemoryHandle, TInlineAllocator<1>> MemoryHandles_203;
		MemoryHandles_203.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayClone_Clone), Invoke_RigVMDispatch_ArrayReverse_012_Array_203_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_203;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_203(ExtendedExecuteContext.Factory, DispatchFn_203->Factory);
		(*DispatchFn_203->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_203, Predicates_203);
	}
	Work.Forward_Reverse_Foot_ArrayIterator_BlockToRun = NAME_None;
	while(Work.Forward_Reverse_Foot_ArrayIterator_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
		static const FName DispatchName_205(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_205 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_205);
		if (!ensureMsgf(DispatchFn_205 && DispatchFn_205->Factory && DispatchFn_205->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_205_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_205_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_205_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_205_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_205_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_205_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_205;
		MemoryHandles_205.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayClone_Clone), Invoke_RigVMDispatch_ArrayIterator_000_Array_205_Prop, nullptr));
		MemoryHandles_205.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_205_Prop, nullptr));
		MemoryHandles_205.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_205_Prop, nullptr));
		MemoryHandles_205.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_205_Prop, nullptr));
		MemoryHandles_205.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_205_Prop, nullptr));
		MemoryHandles_205.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayIterator_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_205_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_205;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_205(ExtendedExecuteContext.Factory, DispatchFn_205->Factory);
		(*DispatchFn_205->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_205, Predicates_205);
	}
	if(Work.Forward_Reverse_Foot_ArrayIterator_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0022_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_224(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_224 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_224);
		if (!ensureMsgf(DispatchFn_224 && DispatchFn_224->Factory && DispatchFn_224->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_224_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_224_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_224_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_224;
		MemoryHandles_224.Add(FRigVMMemoryHandle((uint8*)&(BK_Buffers), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_224_Prop, nullptr));
		MemoryHandles_224.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_MathIntSub_B), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_224_Prop, nullptr));
		MemoryHandles_224.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_224_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_224;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_224(ExtendedExecuteContext.Factory, DispatchFn_224->Factory);
		(*DispatchFn_224->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_224, Predicates_224);
	}
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_GetTransform_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_GetTransform_1_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_GetTransform_1_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_MathTransformMul_4_A__IO));
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_227(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_227 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_227);
		if (!ensureMsgf(DispatchFn_227 && DispatchFn_227->Factory && DispatchFn_227->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_227_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_227_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_227_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_227;
		MemoryHandles_227.Add(FRigVMMemoryHandle((uint8*)&(BK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_227_Prop, nullptr));
		MemoryHandles_227.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_MathIntSub_B), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_227_Prop, nullptr));
		MemoryHandles_227.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayGetAtIndex_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_227_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_227;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_227(ExtendedExecuteContext.Factory, DispatchFn_227->Factory);
		(*DispatchFn_227->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_227, Predicates_227);
	}
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_1_1_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_CachedIndex));
	FRigVMFunction_MathTransformMakeRelative::StaticExecute(ExecuteContext, Literals::Forward_Reverse_Foot_MathTransformMakeRelative_Global, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_Transform, Work.Forward_Reverse_Foot_MathTransformMakeRelative_1_Local);
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_MathTransformMul_1_2_B__IO));
	FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMakeRelative_1_Local, Work.Forward_Reverse_Foot_MathTransformMul_1_2_B__IO, Work.Forward_Reverse_Foot_MathTransformMul_1_2_Result);
	FRigVMFunction_MathTransformMakeAbsolute::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMul_1_2_Result, Work.Forward_Reverse_Foot_RigUnit_GetTransform_3_1_1_Transform, Work.Forward_Reverse_Foot_MathTransformMakeAbsolute_1_Global);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_1_CachedIndex));
	FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMakeAbsolute_1_Global, Work.Forward_Reverse_Foot_RigUnit_GetTransform_1_1_2_1_Transform, Work.Forward_Reverse_Foot_MathTransformMul_3_Result);
	FRigVMFunction_MathTransformMul::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_MathTransformMul_4_A__IO, Work.Forward_Reverse_Foot_MathTransformMul_3_Result, Work.Forward_Reverse_Foot_MathTransformMul_4_Result);
	FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_3_1_Element, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_MathTransformMul_4_Result, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_SetTransform_1_CachedIndex));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_238(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_238 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_238);
		if (!ensureMsgf(DispatchFn_238 && DispatchFn_238->Factory && DispatchFn_238->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_238_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_238_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_238_Prop = FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Reverse_Foot_784e3b42_1c64464e_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_238;
		MemoryHandles_238.Add(FRigVMMemoryHandle((uint8*)&(BK_Buffers), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_238_Prop, nullptr));
		MemoryHandles_238.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_238_Prop, nullptr));
		MemoryHandles_238.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Reverse_Foot_ArrayGetAtIndex_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_238_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_238;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_238(ExtendedExecuteContext.Factory, DispatchFn_238->Factory);
		(*DispatchFn_238->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_238, Predicates_238);
	}
	FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.Forward_Reverse_Foot_ArrayGetAtIndex_Element, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Forward_Reverse_Foot_HierarchyGetParent_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_HierarchyGetParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_HierarchyGetParent_CachedParent));
	FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, Roll_Buffer, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Forward_Reverse_Foot_HierarchyGetParent_Parent, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Forward_Reverse_Foot_HierarchyGetParent_Parent, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_ProjectTransformToNewParent_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_ProjectTransformToNewParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_ProjectTransformToNewParent_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_ProjectTransformToNewParent_CachedNewParent));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Reverse_Foot_ProjectTransformToNewParent_Transform), Work.Forward_Reverse_Foot_RigUnit_SetRotation_Value);
	FRigUnit_SetRotation::StaticExecute(ExecuteContext, Roll_Buffer, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Forward_Reverse_Foot_RigUnit_SetRotation_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Reverse_Foot_RigUnit_SetRotation_CachedIndex));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	// Jump Forward: Nothing to do here
}

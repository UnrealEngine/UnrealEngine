// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "Forward_Foot_3344c983_ee679363_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Forward_Foot_3344c983_ee679363_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for Forward_Foot_3344c983_ee679363. Safe to call multiple times.
void Forward_Foot_3344c983_ee679363_Literals::InitializeLiterals()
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

// Initializes work memory defaults for Forward_Foot_3344c983_ee679363. Safe to call multiple times.
void FRigUnit_Forward_Foot_3344c983_ee679363_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedNewParent.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedOldParent.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_CachedOldParent.SetNum(1);
	Forward_Foot_SetTransform_13_CachedIndex.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedChild.SetNum(1);
	Forward_Foot_GetTransform_1_3_CachedIndex.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_CachedNewParent.SetNum(1);
	Forward_Foot_OffsetTransformForItem_CachedIndex.SetNum(1);
	Forward_Foot_GetTransform_CachedIndex.SetNum(1);
	Forward_Foot_GetTransform_1_CachedIndex.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_CachedChild.SetNum(1);
	Forward_Foot_SetTransform_13_1_1_CachedIndex.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedNewParent.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedOldParent.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedChild.SetNum(1);
	Forward_Foot_SetTransform_13_1_CachedIndex.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedNewParent.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedOldParent.SetNum(1);
	Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedChild.SetNum(1);
	Forward_Foot_SetTransform_13_1_1_1_CachedIndex.SetNum(1);
	Forward_Foot_Branch_4_1_1_2_BlockToRun = NAME_None;
	Forward_Foot_Branch_4_1_1_1_BlockToRun = NAME_None;
	Forward_Foot_Branch_BlockToRun = NAME_None;
	Forward_Foot_MathBoolNot_3_Result = false;
	Forward_Foot_MathBoolNotEquals_2_1_Result = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(137);
}

void FRigUnit_Forward_Foot_3344c983_ee679363_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Make_Absolute_Global);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Make_Absolute_Local__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_OffsetTransformForItem_OffsetTransform__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Make_Relative_1_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_GetTransform_1_3_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Make_Relative_Local);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetTransform_13_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Add_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Add_B);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Add_A);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetTransform_13_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_GetTransform_1_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_OffsetTransformForItem_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetControlVisibility_4_1_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetControlVisibility_4_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetTransform_13_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetTransform_13_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_SetTransform_13_1_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Branch_4_1_1_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Branch_4_1_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_Branch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__Forward_Foot_IK_Mode);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_MathBoolNot_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Forward_Foot_MathBoolNotEquals_2_1_Result);
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRotator_Yaw(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Yaw(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRotator_Yaw(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Yaw;
	return Value_1;
}

const FQuat& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FName& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRotator_Pitch(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Pitch(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRotator_Pitch(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Pitch;
	return Value_1;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRotator_Roll(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Roll(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRotator_Roll(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Roll;
	return Value_1;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Forward_Foot_3344c983_ee679363::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

// /ControlRigModules/Modules58/Foot.Foot_C:Forward Foot
FRigUnit_Forward_Foot_3344c983_ee679363_Execute()
{ 
	namespace Literals = Forward_Foot_3344c983_ee679363_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0129_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0130_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0132_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0133_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0135_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0136_False;
	RunBlock_0129_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, Bone, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, IK_Control, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, IK_Control, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_CachedNewParent));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Forward_Foot_ProjectTransformToNewParent_3_1_Transform), Work.Forward_Foot_SetTransform_13_Value);
		FRigUnit_SetRotation::StaticExecute(ExecuteContext, Bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_SetTransform_13_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_SetTransform_13_CachedIndex));
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_GetTransform_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_GetTransform_CachedIndex));
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, IK_Control, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_GetTransform_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_GetTransform_1_CachedIndex));
		FRigVMFunction_MathTransformMakeRelative::StaticExecute(ExecuteContext, Work.Forward_Foot_GetTransform_Transform, Work.Forward_Foot_GetTransform_1_Transform, Work.Forward_Foot_Make_Relative_Local);
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Forward_Foot_Make_Relative_Local), Work.Forward_Foot_Add_A);
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, IK_Control, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_GetTransform_1_3_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_GetTransform_1_3_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Forward_Foot_GetTransform_1_3_Transform), Work.Forward_Foot_Add_B);
		FRigVMFunction_MathVectorAdd::StaticExecute(ExecuteContext, Work.Forward_Foot_Add_A, Work.Forward_Foot_Add_B, Work.Forward_Foot_Add_Result);
		URigVMNativized::Copy(Work.Forward_Foot_Add_Result, Resolve_PropertyPath_FTransform_Translation(Work.Forward_Foot_Make_Absolute_Local__IO));
		FRigVMFunction_MathTransformMakeAbsolute::StaticExecute(ExecuteContext, Work.Forward_Foot_Make_Absolute_Local__IO, Work.Forward_Foot_GetTransform_1_Transform, Work.Forward_Foot_Make_Absolute_Global);
		FRigVMFunction_MathTransformMakeRelative::StaticExecute(ExecuteContext, Work.Forward_Foot_Make_Absolute_Global, Work.Forward_Foot_GetTransform_Transform, Work.Forward_Foot_Make_Relative_1_Local);
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Forward_Foot_Make_Relative_1_Local), Resolve_PropertyPath_FTransform_Translation(Work.Forward_Foot_OffsetTransformForItem_OffsetTransform__IO));
		FRigUnit_OffsetTransformForItem::StaticExecute(ExecuteContext, Bone, Work.Forward_Foot_OffsetTransformForItem_OffsetTransform__IO, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_OffsetTransformForItem_CachedIndex));
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, FK_Control, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Bone, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Bone, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_CachedNewParent));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, FK_Control, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_1_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_SetTransform_13_1_1_1_CachedIndex));
		Work.Forward_Foot_Branch_4_1_1_1_BlockToRun = NAME_None;
		while(Work.Forward_Foot_Branch_4_1_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.LocalVariable__Forward_Foot_IK_Mode, Work.Forward_Foot_Branch_4_1_1_1_BlockToRun);
			if(Work.Forward_Foot_Branch_4_1_1_1_BlockToRun == FLazyName(TEXT("True")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0132_True(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
			if(Work.Forward_Foot_Branch_4_1_1_1_BlockToRun == FLazyName(TEXT("False")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0133_False(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0130_False = [&]() -> ERigVMExecuteResult { 
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, Bone, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, FK_Control, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, FK_Control, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_CachedNewParent));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_SetTransform_13_1_CachedIndex));
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, IK_Control, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Bone, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Bone, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_CachedNewParent));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, IK_Control, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Forward_Foot_ProjectTransformToNewParent_3_1_1_1_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_SetTransform_13_1_1_CachedIndex));
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0132_True = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0133_False = [&]() -> ERigVMExecuteResult { 
		FRigUnit_SendEvent::StaticExecute(ExecuteContext, Literals::Forward_Foot_SendEvent_2_1_2_Event, IK_Control, Literals::LocalVariableDefault__ColorizeControls_position, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent);
		FRigUnit_SendEvent::StaticExecute(ExecuteContext, Literals::Forward_Foot_SendEvent_2_1_2_Event, FK_Control, Literals::LocalVariableDefault__ColorizeControls_position, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent);
		URigVMNativized::Copy(Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Work.LocalVariable__Forward_Foot_IK_Mode);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0135_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_SendEvent::StaticExecute(ExecuteContext, Literals::Forward_Foot_SendEvent_2_1_2_Event, IK_Control, Literals::LocalVariableDefault__ColorizeControls_position, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent);
		FRigUnit_SendEvent::StaticExecute(ExecuteContext, Literals::Forward_Foot_SendEvent_2_1_2_Event, FK_Control, Literals::LocalVariableDefault__ColorizeControls_position, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0136_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	URigVMNativized::Copy(Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Work.LocalVariable__Forward_Foot_IK_Mode);
	URigVMNativized::Copy(IKFK, Work.LocalVariable__Forward_Foot_IK_Mode);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, IK_Control, Literals::Forward_Reverse_Foot_SetControlVisibility_Pattern, Work.LocalVariable__Forward_Foot_IK_Mode, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_SetControlVisibility_4_1_CachedControlIndices));
	FRigVMFunction_MathBoolNot::StaticExecute(ExecuteContext, Work.LocalVariable__Forward_Foot_IK_Mode, Work.Forward_Foot_MathBoolNot_3_Result);
	FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, FK_Control, Literals::Forward_Reverse_Foot_SetControlVisibility_Pattern, Work.Forward_Foot_MathBoolNot_3_Result, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Forward_Foot_SetControlVisibility_4_CachedControlIndices));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.Forward_Foot_Branch_BlockToRun = NAME_None;
	while(Work.Forward_Foot_Branch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.LocalVariable__Forward_Foot_IK_Mode, Work.Forward_Foot_Branch_BlockToRun);
	if(Work.Forward_Foot_Branch_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0129_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.Forward_Foot_Branch_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0130_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_CoreNotEquals_018
		static const FName DispatchName_922(TEXT("DISPATCH_RigVMDispatch_CoreNotEquals::A:bool,B:bool,Result:bool"));
		const FRigVMFunction* DispatchFn_922 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_922);
		if (!ensureMsgf(DispatchFn_922 && DispatchFn_922->Factory && DispatchFn_922->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreNotEquals::A:bool,B:bool,Result:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_CoreNotEquals_018_A_922_Prop = FRigUnit_Forward_Foot_3344c983_ee679363_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Foot_3344c983_ee679363_DispatchProperties, Invoke_RigVMDispatch_CoreNotEquals_018_A));
		static const FProperty* Invoke_RigVMDispatch_CoreNotEquals_018_B_922_Prop = FRigUnit_Forward_Foot_3344c983_ee679363_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Foot_3344c983_ee679363_DispatchProperties, Invoke_RigVMDispatch_CoreNotEquals_018_B));
		static const FProperty* Invoke_RigVMDispatch_CoreNotEquals_018_Result_922_Prop = FRigUnit_Forward_Foot_3344c983_ee679363_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Forward_Foot_3344c983_ee679363_DispatchProperties, Invoke_RigVMDispatch_CoreNotEquals_018_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_922;
		MemoryHandles_922.Add(FRigVMMemoryHandle((uint8*)&(Previous_IK_Mode), Invoke_RigVMDispatch_CoreNotEquals_018_A_922_Prop, nullptr));
		MemoryHandles_922.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__Forward_Foot_IK_Mode), Invoke_RigVMDispatch_CoreNotEquals_018_B_922_Prop, nullptr));
		MemoryHandles_922.Add(FRigVMMemoryHandle((uint8*)&(Work.Forward_Foot_MathBoolNotEquals_2_1_Result), Invoke_RigVMDispatch_CoreNotEquals_018_Result_922_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_922;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_922(ExtendedExecuteContext.Factory, DispatchFn_922->Factory);
		(*DispatchFn_922->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_922, Predicates_922);
	}
	Work.Forward_Foot_Branch_4_1_1_2_BlockToRun = NAME_None;
	while(Work.Forward_Foot_Branch_4_1_1_2_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.Forward_Foot_MathBoolNotEquals_2_1_Result, Work.Forward_Foot_Branch_4_1_1_2_BlockToRun);
	if(Work.Forward_Foot_Branch_4_1_1_2_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0135_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.Forward_Foot_Branch_4_1_1_2_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0136_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
}

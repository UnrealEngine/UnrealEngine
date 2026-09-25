// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "CONSTR_Foot_b1422c97_fc2d07e7_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONSTR_Foot_b1422c97_fc2d07e7_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for CONSTR_Foot_b1422c97_fc2d07e7. Safe to call multiple times.
void CONSTR_Foot_b1422c97_fc2d07e7_Literals::InitializeLiterals()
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

// Initializes work memory defaults for CONSTR_Foot_b1422c97_fc2d07e7. Safe to call multiple times.
void FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	CONSTR_Foot_AimBoneMath_Primary__IO.Weight = 1.000000f;
	CONSTR_Foot_AimBoneMath_Primary__IO.Axis = FVector(1.000000,0.000000,0.000000);
	CONSTR_Foot_AimBoneMath_Primary__IO.Target = FVector(1.000000,0.000000,0.000000);
	CONSTR_Foot_AimBoneMath_Primary__IO.Kind = EControlRigVectorKind::Location;
	CONSTR_Foot_AimBoneMath_Primary__IO.Space.Type = ERigElementType::Bone;
	CONSTR_Foot_AimBoneMath_Primary__IO.Space.Name = TEXT("");
	CONSTR_Foot_HierarchyGetParent_CachedChild.SetNum(1);
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Bottom_Null.Name = TEXT("");
	CONSTR_Foot_GetTransform_1_CachedIndex.SetNum(1);
	CONSTR_Foot_Control_Stack_at_Item_Control.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_Control.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_4_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_4_1_Result.Name = TEXT("");
	CONSTR_Foot_Set_Transform_CachedIndex.SetNum(1);
	CONSTR_Foot_GetTransform_6_CachedIndex.SetNum(1);
	LocalVariable__CONSTR_Foot_foot_roll_null.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_foot_roll_null.Name = TEXT("");
	CONSTR_Foot_HierarchyAddBone_1_Item.Type = ERigElementType::Bone;
	CONSTR_Foot_HierarchyAddBone_1_Item.Name = TEXT("");
	CONSTR_Foot_GetTransform_2_CachedIndex.SetNum(1);
	CONSTR_Foot_AimBoneMath_SecondaryCachedSpace.SetNum(1);
	LocalVariable__CONSTR_Foot_foot_ik_null.Type = ERigElementType::Bone;
	LocalVariable__CONSTR_Foot_foot_ik_null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control.Name = TEXT("");
	CONSTR_Foot_Set_Transform_1_CachedIndex.SetNum(1);
	CONSTR_Foot_GetTransform_7_CachedIndex.SetNum(1);
	CONSTR_Foot_HierarchyAddBone_Item.Type = ERigElementType::Bone;
	CONSTR_Foot_HierarchyAddBone_Item.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_3_2_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_3_2_Result.Name = TEXT("");
	CONSTR_Foot_AimBoneMath_PrimaryCachedSpace.SetNum(1);
	CONSTR_Foot_AimBoneMath_bIsInitialized.SetNum(1);
	CONSTR_Foot_AimBoneMath_bIsInitialized[0] = false;
	LocalVariable__CONSTR_Foot_heel_bone.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_heel_bone.Name = TEXT("");
	LocalVariable__CONSTR_Foot_heel_null.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_heel_null.Name = TEXT("");
	LocalVariable__CONSTR_Foot_foot_control_parent.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_foot_control_parent.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Null.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_4_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_4_Result.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_3_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_3_Result.Name = TEXT("");
	CONSTR_Foot_GetTransform_CachedIndex.SetNum(1);
	CONSTR_Foot_ResolveConnector_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_Result.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_3_3_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_3_3_Result.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_2_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_2_1_Result.Name = TEXT("");
	CONSTR_Foot_HierarchyGetParent_CachedParent.SetNum(1);
	LocalVariable__CONSTR_Foot_ball_ik_control.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_ball_ik_control.Name = TEXT("");
	LocalVariable__CONSTR_Foot_heel_ik_control.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_heel_ik_control.Name = TEXT("");
	LocalVariable__CONSTR_Foot_ball_fk_control.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_ball_fk_control.Name = TEXT("");
	LocalVariable__CONSTR_Foot_foot_bone.Type = ERigElementType::Connector;
	LocalVariable__CONSTR_Foot_foot_bone.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_4_2_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_4_2_Result.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_3_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_3_1_Result.Name = TEXT("");
	CONSTR_Foot_GetTransform_3_1_CachedIndex.SetNum(1);
	CONSTR_Foot_HierarchyAddNull_Item.Type = ERigElementType::Bone;
	CONSTR_Foot_HierarchyAddNull_Item.Name = TEXT("");
	CONSTR_Foot_GetTransform_3_CachedIndex.SetNum(1);
	CONSTR_Foot_Control_Stack_at_Item_2_1_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_2_1_Bottom_Null.Name = TEXT("");
	CONSTR_Foot_GetTransform_5_CachedIndex.SetNum(1);
	CONSTR_Foot_Control_Stack_at_Item_2_1_Secondary.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_2_1_Secondary.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_2_1_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_2_1_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_2_1_Control.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_2_1_Control.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_1_1_1_1_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_1_1_1_1_1_Result.Name = TEXT("");
	CONSTR_Foot_SpawnControl_Item.Type = ERigElementType::Bone;
	CONSTR_Foot_SpawnControl_Item.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_Secondary.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_Secondary.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Bottom_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Secondary.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_2_Secondary.Name = TEXT("");
	LocalVariable__CONSTR_Foot_foot_roll_control.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_foot_roll_control.Name = TEXT("");
	LocalVariable__CONSTR_Foot_tip_null.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_tip_null.Name = TEXT("");
	LocalVariable__CONSTR_Foot_tip_control.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_tip_control.Name = TEXT("");
	LocalVariable__CONSTR_Foot_foot_bk_null.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_foot_bk_null.Name = TEXT("");
	CONSTR_Foot_Set_Transform_1_1_1_1_CachedIndex.SetNum(1);
	LocalVariable__CONSTR_Foot_ball_bone.Type = ERigElementType::Connector;
	LocalVariable__CONSTR_Foot_ball_bone.Name = TEXT("");
	LocalVariable__CONSTR_Foot_tip_bone.Type = ERigElementType::None;
	LocalVariable__CONSTR_Foot_tip_bone.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Secondary.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Secondary.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control.Name = TEXT("");
	CONSTR_Foot_Set_Transform_3_CachedIndex.SetNum(1);
	CONSTR_Foot_Set_Transform_3_1_CachedIndex.SetNum(1);
	CONSTR_Foot_ResolveConnector_1_1_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_1_1_1_Result.Name = TEXT("");
	CONSTR_Foot_ItemExists_CachedIndex.SetNum(1);
	CONSTR_Foot_Set_Transform_1_1_1_2_CachedIndex.SetNum(1);
	CONSTR_Foot_HierarchyAddNull_2_Item.Type = ERigElementType::Bone;
	CONSTR_Foot_HierarchyAddNull_2_Item.Name = TEXT("");
	CONSTR_Foot_GetTransform_4_CachedIndex.SetNum(1);
	CONSTR_Foot_HierarchyAddNull_1_Item.Type = ERigElementType::Bone;
	CONSTR_Foot_HierarchyAddNull_1_Item.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_1_1_1_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_1_1_1_1_Result.Name = TEXT("");
	CONSTR_Foot_Set_Transform_1_1_1_CachedIndex.SetNum(1);
	CONSTR_Foot_Control_Stack_at_Item_1_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_Bottom_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_Secondary.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_Secondary.Name = TEXT("");
	CONSTR_Foot_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
	CONSTR_Foot_HierarchyGetParent_Parent.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_Control.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_Control.Name = TEXT("");
	CONSTR_Foot_ResolveConnector_1_Result.Type = ERigElementType::Connector;
	CONSTR_Foot_ResolveConnector_1_Result.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_Bottom_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_Bottom_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_Bottom_Null.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_Secondary.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_Secondary.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_1_1_Control.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_1_1_Control.Name = TEXT("");
	CONSTR_Foot_Control_Stack_at_Item_Null.Type = ERigElementType::None;
	CONSTR_Foot_Control_Stack_at_Item_Null.Name = TEXT("");
	LocalVariable__CONSTR_Foot_prefix = NAME_None;
	CONSTR_Foot_Concat_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	CONSTR_Foot_Concat_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_1_2_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	CONSTR_Foot_Concat_1_1_2_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_Concat_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_1_1_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_Concat_1_Result = NAME_None;
	CONSTR_Foot_Concat_1_1_2_Concat_Result = NAME_None;
	CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Global_Scale = 1.000000;
	CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Success = false;
	CONSTR_Foot_ItemExists_Exists = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Success = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Success = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Success = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success = false;
	CONSTR_Foot_ResolveConnector_1_1_1_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_1_1_1_1_bIsConnected = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Success = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Success = false;
	CONSTR_Foot_ResolveConnector_1_bIsConnected = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Success = false;
	CONSTR_Foot_ResolveConnector_bIsConnected = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_2_Success = false;
	CONSTR_Foot_ResolveConnector_2_1_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_3_2_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_1_1_1_1_1_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_3_3_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_4_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_4_2_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_3_1_bIsConnected = false;
	CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Success = false;
	CONSTR_Foot_ResolveConnector_3_bIsConnected = false;
	CONSTR_Foot_ResolveConnector_4_1_bIsConnected = false;
	CONSTR_Foot_Finalize_Controls_Color_Module_Controls_Override = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(95);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(12);
}

void FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_3_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_3_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_4_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_7_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_AimBoneMath_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_6_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_5_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_AimBoneMath_Primary__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_3_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_4_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_6_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_foot_roll_null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyAddBone_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_AimBoneMath_SecondaryCachedSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_foot_ik_null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_7_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyAddBone_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_AimBoneMath_PrimaryCachedSpace);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_AimBoneMath_bIsInitialized);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_heel_bone);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_heel_null);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_foot_control_parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_2_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_2_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_ball_ik_control);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_heel_ik_control);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_ball_fk_control);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_foot_bone);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_4_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_RerouteNode_18_Array);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_3_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyAddNull_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_2_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_5_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_2_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_2_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_2_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_1_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_SpawnControl_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_2_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_2_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_foot_roll_control);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_tip_null);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_tip_control);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_foot_bk_null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_1_1_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_ball_bone);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_tip_bone);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_3_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ItemExists_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_1_1_1_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyAddNull_2_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_GetTransform_4_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_RerouteNode_11_Array);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_RerouteNode_23_Array);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyAddNull_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_1_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Set_Transform_1_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_1_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Control_Stack_at_Item_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_Foot_prefix);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_1_2_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_1_1_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_Concat_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Concat_1_1_2_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ItemExists_Exists);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_1_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_1_1_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_2_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_1_1_1_1_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_3_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_4_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_4_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_3_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_ResolveConnector_4_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_Foot_Finalize_Controls_Color_Module_Controls_Override);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_656.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_662.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_678.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_686.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_691.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_703.GetUserDefinedDependencies(OutDependencies);
	Set_Offset_Transform_from_Current_14cb2555_98b66504_Work_724.GetUserDefinedDependencies(OutDependencies);
	Setup_Reverse_Foot_b3c5fedb_b85aad4f_Work_731.GetUserDefinedDependencies(OutDependencies);
	Scale_Module_Controls_08834c22_8d4cb142_Work_746.GetUserDefinedDependencies(OutDependencies);
	Color_Module_Controls_d3c16e96_6ff05409_Work_763.GetUserDefinedDependencies(OutDependencies);
	Set_Offset_Transform_from_Current_14cb2555_98b66504_Work_767.GetUserDefinedDependencies(OutDependencies);
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRotator_Yaw(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Yaw(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRotator_Yaw(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Yaw;
	return Value_1;
}

const FQuat& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FName& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRotator_Pitch(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Pitch(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRotator_Pitch(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Pitch;
	return Value_1;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRotator_Roll(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Roll(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRotator_Roll(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Roll;
	return Value_1;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

// /ControlRigModules/Modules58/Foot.Foot_C:CONSTR Foot
FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_Execute()
{ 
	namespace Literals = CONSTR_Foot_b1422c97_fc2d07e7_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0087_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0088_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0090_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0091_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0093_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0094_False;
	RunBlock_0087_True = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Nativized_Variable_Foot_Control, Work.LocalVariable__CONSTR_Foot_foot_control_parent);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0088_False = [&]() -> ERigVMExecuteResult { 
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Parent_Control_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_2_1_Result, Work.CONSTR_Foot_ResolveConnector_2_1_bIsConnected);
		URigVMNativized::Copy(Work.CONSTR_Foot_ResolveConnector_2_1_Result, Work.LocalVariable__CONSTR_Foot_foot_control_parent);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0090_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Nativized_Variable_Effector_Null, Work.LocalVariable__CONSTR_Foot_foot_ik_null);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0091_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0093_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_Set_Offset_Transform_from_Current_14cb2555_98b66504::StaticExecute(ExecuteContext, Nativized_Variable_Foot_Control, Work.Set_Offset_Transform_from_Current_14cb2555_98b66504_Work_767);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0094_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	URigVMNativized::Copy(Literals::LocalVariableDefault__CONSTR_Foot_heel_bone, Work.LocalVariable__CONSTR_Foot_heel_bone);
	URigVMNativized::Copy(Literals::LocalVariableDefault__CONSTR_Foot_heel_bone, Work.LocalVariable__CONSTR_Foot_ball_ik_control);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_foot_roll_control);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_heel_ik_control);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_tip_null);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_tip_control);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_heel_null);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_ball_fk_control);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_foot_bk_null);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_foot_roll_null);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_foot_ik_null);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_foot_control_parent);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_foot_bone);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_ball_bone);
	URigVMNativized::Copy(Literals::LocalVariableDefault__Control_Stack_at_Position_the_null, Work.LocalVariable__CONSTR_Foot_tip_bone);
	URigVMNativized::Copy(Literals::LocalVariableDefault__CONSTR_Foot_prefix, Work.LocalVariable__CONSTR_Foot_prefix);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_4_2_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_4_2_Result, Work.CONSTR_Foot_ResolveConnector_4_2_bIsConnected);
	URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_Foot_ResolveConnector_4_2_Result), Work.LocalVariable__CONSTR_Foot_prefix);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_4_2_Connector, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.CONSTR_Foot_ResolveConnector_4_Result, Work.CONSTR_Foot_ResolveConnector_4_bIsConnected);
	URigVMNativized::Copy(Work.CONSTR_Foot_ResolveConnector_4_Result, Work.LocalVariable__CONSTR_Foot_foot_bone);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_4_1_Connector, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.CONSTR_Foot_ResolveConnector_4_1_Result, Work.CONSTR_Foot_ResolveConnector_4_1_bIsConnected);
	URigVMNativized::Copy(Work.CONSTR_Foot_ResolveConnector_4_1_Result, Work.LocalVariable__CONSTR_Foot_ball_bone);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_Concat_Result, Literals::CONSTR_Foot_Concat_Concat_1_B, Work.CONSTR_Foot_Concat_Concat_1_Result);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_4_2_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_3_Result, Work.CONSTR_Foot_ResolveConnector_3_bIsConnected);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_3_Result, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_GetTransform_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_CachedIndex));
	FRigUnit_HierarchyAddBone::StaticExecute(ExecuteContext, Work.CONSTR_Foot_GetTransform_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Control_Stack_at_Position_SpawnControl_Parent, Work.CONSTR_Foot_Concat_Concat_1_Result, Work.CONSTR_Foot_HierarchyAddBone_1_Item);
	URigVMNativized::Copy(Work.CONSTR_Foot_HierarchyAddBone_1_Item, Work.LocalVariable__CONSTR_Foot_heel_bone);
	FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddBone_1_Item, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_Set_Transform_1_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_1_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation_X(Work.CONSTR_Foot_GetTransform_Transform), Resolve_PropertyPath_FVector_X(Work.CONSTR_Foot_Set_Transform_Value__IO));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation_Y(Work.CONSTR_Foot_GetTransform_Transform), Resolve_PropertyPath_FVector_Y(Work.CONSTR_Foot_Set_Transform_Value__IO));
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_4_1_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_3_1_Result, Work.CONSTR_Foot_ResolveConnector_3_1_bIsConnected);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_3_1_Result, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_GetTransform_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_1_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation_Z(Work.CONSTR_Foot_GetTransform_1_Transform), Resolve_PropertyPath_FVector_Z(Work.CONSTR_Foot_Set_Transform_Value__IO));
	FRigUnit_SetTranslation::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddBone_1_Item, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_Set_Transform_Value__IO, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_CachedIndex));
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_Concat_1_Result);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_4_1_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_3_3_Result, Work.CONSTR_Foot_ResolveConnector_3_3_bIsConnected);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_3_3_Result, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.CONSTR_Foot_GetTransform_2_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_2_CachedIndex));
	FRigUnit_HierarchyAddBone::StaticExecute(ExecuteContext, Work.CONSTR_Foot_GetTransform_2_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Control_Stack_at_Position_SpawnControl_Parent, Work.CONSTR_Foot_Concat_1_Concat_1_Result, Work.CONSTR_Foot_HierarchyAddBone_Item);
	URigVMNativized::Copy(Work.CONSTR_Foot_HierarchyAddBone_Item, Work.LocalVariable__CONSTR_Foot_tip_bone);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_3_3_Result, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_GetTransform_5_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_5_CachedIndex));
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_heel_bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_GetTransform_6_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_6_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.CONSTR_Foot_GetTransform_6_Transform), Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(Work.CONSTR_Foot_AimBoneMath_Primary__IO));
	FRigUnit_AimBoneMath::StaticExecute(ExecuteContext, Work.CONSTR_Foot_GetTransform_5_Transform, Work.CONSTR_Foot_AimBoneMath_Primary__IO, Literals::CONSTR_Foot_AimBoneMath_Secondary, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Work.CONSTR_Foot_AimBoneMath_Result, Literals::CONSTR_Foot_AimBoneMath_DebugSettings, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_AimBoneMath_PrimaryCachedSpace), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_AimBoneMath_SecondaryCachedSpace), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_AimBoneMath_bIsInitialized));
	FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddBone_Item, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_AimBoneMath_Result, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_3_CachedIndex));
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_tip_bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.CONSTR_Foot_GetTransform_7_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_7_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.CONSTR_Foot_GetTransform_7_Transform), Work.CONSTR_Foot_Set_Transform_3_1_Value);
	FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_heel_bone, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_Set_Transform_3_1_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_3_1_CachedIndex));
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddBone_Item, Work.CONSTR_Foot_HierarchyAddBone_1_Item);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::CONSTR_Foot_ResolveConnector_3_2_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_3_2_Result, Work.CONSTR_Foot_ResolveConnector_3_2_bIsConnected);
	FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_3_2_Result, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_HierarchyGetParent_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_HierarchyGetParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_HierarchyGetParent_CachedParent));
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddBone_1_Item, Work.CONSTR_Foot_HierarchyGetParent_Parent);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	while(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Nativized_Variable_Foot_Control_Metadata_Found, Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	if(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0087_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0088_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Ball_Bone_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_Result, Work.CONSTR_Foot_ResolveConnector_bIsConnected);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_Concat_1_Result);
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_Result, Work.LocalVariable__CONSTR_Foot_foot_control_parent, Work.CONSTR_Foot_Concat_1_1_Concat_1_Result, Ball_IK_Settings, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_Foot_Control_Stack_at_Item_Control, Work.CONSTR_Foot_Control_Stack_at_Item_Null, Work.CONSTR_Foot_Control_Stack_at_Item_Secondary, Work.CONSTR_Foot_Control_Stack_at_Item_Bottom_Null, Literals::CONSTR_Foot_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_Foot_Control_Stack_at_Item_Null_Suffix, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_656);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_657(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_657 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_657);
		if (!ensureMsgf(DispatchFn_657 && DispatchFn_657->Factory && DispatchFn_657->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_657_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_657_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_657_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_657_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_657;
		MemoryHandles_657.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_657_Prop, nullptr));
		MemoryHandles_657.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_657_Prop, nullptr));
		MemoryHandles_657.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_Control), Invoke_RigDispatch_SetModuleMetadata_026_Value_657_Prop, nullptr));
		MemoryHandles_657.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_657_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_657;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_657(ExtendedExecuteContext.Factory, DispatchFn_657->Factory);
		(*DispatchFn_657->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_657, Predicates_657);
	}
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_Control, Work.LocalVariable__CONSTR_Foot_ball_ik_control);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Ball_Bone_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_1_Result, Work.CONSTR_Foot_ResolveConnector_1_bIsConnected);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_1_Concat_1_Result);
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_1_Result, Work.LocalVariable__CONSTR_Foot_foot_control_parent, Work.CONSTR_Foot_Concat_1_1_1_Concat_1_Result, Foot_BK_Settings, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_Foot_Control_Stack_at_Item_1_Control, Work.CONSTR_Foot_Control_Stack_at_Item_1_Null, Work.CONSTR_Foot_Control_Stack_at_Item_1_Secondary, Work.CONSTR_Foot_Control_Stack_at_Item_1_Bottom_Null, Literals::CONSTR_Foot_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_Foot_Control_Stack_at_Item_Null_Suffix, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_662);
	FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Control_Stack_at_Item_1_Null, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_Set_Transform_1_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_1_1_1_CachedIndex));
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_664(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_664 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_664);
		if (!ensureMsgf(DispatchFn_664 && DispatchFn_664->Factory && DispatchFn_664->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_664_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_664_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_664_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_664_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_664;
		MemoryHandles_664.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_664_Prop, nullptr));
		MemoryHandles_664.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_664_Prop, nullptr));
		MemoryHandles_664.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_1_Control), Invoke_RigDispatch_SetModuleMetadata_026_Value_664_Prop, nullptr));
		MemoryHandles_664.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_664_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_664;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_664(ExtendedExecuteContext.Factory, DispatchFn_664->Factory);
		(*DispatchFn_664->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_664, Predicates_664);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_665(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_665 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_665);
		if (!ensureMsgf(DispatchFn_665 && DispatchFn_665->Factory && DispatchFn_665->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_665_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_665_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_665_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_665_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_665;
		MemoryHandles_665.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_665_Prop, nullptr));
		MemoryHandles_665.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_665_Prop, nullptr));
		MemoryHandles_665.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_1_Null), Invoke_RigDispatch_SetModuleMetadata_026_Value_665_Prop, nullptr));
		MemoryHandles_665.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_1_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_665_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_665;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_665(ExtendedExecuteContext.Factory, DispatchFn_665->Factory);
		(*DispatchFn_665->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_665, Predicates_665);
	}
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_1_Control, Nativized_Variable_foot_bk_control);
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_1_Null, Work.LocalVariable__CONSTR_Foot_foot_bk_null);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_2_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_2_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_Result);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Foot_Bone_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_1_1_1_1_Result, Work.CONSTR_Foot_ResolveConnector_1_1_1_1_bIsConnected);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_1_1_1_1_Result, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_GetTransform_4_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_4_CachedIndex));
	FRigUnit_HierarchyAddNull::StaticExecute(ExecuteContext, Work.CONSTR_Foot_GetTransform_4_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Control_Stack_at_Position_SpawnControl_Parent, Work.CONSTR_Foot_Concat_1_1_2_1_1_Concat_1_Result, Work.CONSTR_Foot_HierarchyAddNull_2_Item);
	URigVMNativized::Copy(Work.CONSTR_Foot_HierarchyAddNull_2_Item, Work.LocalVariable__CONSTR_Foot_foot_ik_null);
	FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddNull_2_Item, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_Set_Transform_1_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_1_1_1_2_CachedIndex));
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Foot_Bone_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_1_1_1_Result, Work.CONSTR_Foot_ResolveConnector_1_1_1_bIsConnected);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_1_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_1_1_Concat_1_Result);
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_1_1_1_Result, Work.LocalVariable__CONSTR_Foot_foot_control_parent, Work.CONSTR_Foot_Concat_1_1_1_1_Concat_1_Result, Foot_Roll_Settings, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Secondary, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Bottom_Null, Literals::CONSTR_Foot_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_Foot_Control_Stack_at_Item_Null_Suffix, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_678);
	FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_Set_Transform_1_Value, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_Set_Transform_1_1_1_1_CachedIndex));
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_680(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_680 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_680);
		if (!ensureMsgf(DispatchFn_680 && DispatchFn_680->Factory && DispatchFn_680->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_680_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_680_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_680_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_680_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_680;
		MemoryHandles_680.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_680_Prop, nullptr));
		MemoryHandles_680.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_680_Prop, nullptr));
		MemoryHandles_680.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control), Invoke_RigDispatch_SetModuleMetadata_026_Value_680_Prop, nullptr));
		MemoryHandles_680.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_680_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_680;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_680(ExtendedExecuteContext.Factory, DispatchFn_680->Factory);
		(*DispatchFn_680->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_680, Predicates_680);
	}
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Control, Work.LocalVariable__CONSTR_Foot_foot_roll_control);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_682(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_682 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_682);
		if (!ensureMsgf(DispatchFn_682 && DispatchFn_682->Factory && DispatchFn_682->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_682_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_682_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_682_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_682_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_682;
		MemoryHandles_682.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_682_Prop, nullptr));
		MemoryHandles_682.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_682_Prop, nullptr));
		MemoryHandles_682.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null), Invoke_RigDispatch_SetModuleMetadata_026_Value_682_Prop, nullptr));
		MemoryHandles_682.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_682_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_682;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_682(ExtendedExecuteContext.Factory, DispatchFn_682->Factory);
		(*DispatchFn_682->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_682, Predicates_682);
	}
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_1_Null, Work.LocalVariable__CONSTR_Foot_foot_roll_null);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_1_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_1_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_1_1_1_Concat_1_Result);
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_heel_bone, Work.LocalVariable__CONSTR_Foot_foot_control_parent, Work.CONSTR_Foot_Concat_1_1_1_1_1_Concat_1_Result, Heel_IK_Settings, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_2_Null, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_2_Secondary, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_2_Bottom_Null, Literals::CONSTR_Foot_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_Foot_Control_Stack_at_Item_Null_Suffix, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_686);
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control, Work.LocalVariable__CONSTR_Foot_heel_ik_control);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_688(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_688 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_688);
		if (!ensureMsgf(DispatchFn_688 && DispatchFn_688->Factory && DispatchFn_688->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_688_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_688_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_688_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_688_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_688;
		MemoryHandles_688.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_688_Prop, nullptr));
		MemoryHandles_688.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_688_Prop, nullptr));
		MemoryHandles_688.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_2_Control), Invoke_RigDispatch_SetModuleMetadata_026_Value_688_Prop, nullptr));
		MemoryHandles_688.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_688_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_688;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_688(ExtendedExecuteContext.Factory, DispatchFn_688->Factory);
		(*DispatchFn_688->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_688, Predicates_688);
	}
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_1_Result);
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_tip_bone, Work.LocalVariable__CONSTR_Foot_foot_control_parent, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_Concat_1_Result, Tip_Settings, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_Control, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_Null, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_Secondary, Work.CONSTR_Foot_Control_Stack_at_Item_1_1_Bottom_Null, Literals::CONSTR_Foot_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_Foot_Control_Stack_at_Item_Null_Suffix, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_691);
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_Control, Work.LocalVariable__CONSTR_Foot_tip_control);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_693(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_693 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_693);
		if (!ensureMsgf(DispatchFn_693 && DispatchFn_693->Factory && DispatchFn_693->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_693_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_693_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_693_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_693_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_693;
		MemoryHandles_693.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_693_Prop, nullptr));
		MemoryHandles_693.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_693_Prop, nullptr));
		MemoryHandles_693.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_1_1_Control), Invoke_RigDispatch_SetModuleMetadata_026_Value_693_Prop, nullptr));
		MemoryHandles_693.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_1_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_693_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_693;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_693(ExtendedExecuteContext.Factory, DispatchFn_693->Factory);
		(*DispatchFn_693->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_693, Predicates_693);
	}
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_Result);
	FRigUnit_HierarchyAddControlFloat::StaticExecute(ExecuteContext, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::CONSTR_Foot_SpawnControl_Settings, Literals::Forward_Reverse_Foot_MathTransformMakeRelative_Global, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Work.LocalVariable__CONSTR_Foot_foot_roll_control, Work.CONSTR_Foot_Concat_1_1_1_1_1_1_1_Concat_1_Result, Work.CONSTR_Foot_SpawnControl_Item);
	URigVMNativized::Copy(Work.CONSTR_Foot_SpawnControl_Item, Work.LocalVariable__CONSTR_Foot_ball_fk_control);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_698(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_698 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_698);
		if (!ensureMsgf(DispatchFn_698 && DispatchFn_698->Factory && DispatchFn_698->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_698_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_698_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_698_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_698_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_698;
		MemoryHandles_698.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_698_Prop, nullptr));
		MemoryHandles_698.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_698_Prop, nullptr));
		MemoryHandles_698.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_SpawnControl_Item), Invoke_RigDispatch_SetModuleMetadata_026_Value_698_Prop, nullptr));
		MemoryHandles_698.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_698_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_698;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_698(ExtendedExecuteContext.Factory, DispatchFn_698->Factory);
		(*DispatchFn_698->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_698, Predicates_698);
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Ball_Bone_Connector, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.CONSTR_Foot_ResolveConnector_1_1_1_1_1_Result, Work.CONSTR_Foot_ResolveConnector_1_1_1_1_1_bIsConnected);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_2_1_2_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_2_1_2_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_Result);
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ResolveConnector_1_1_1_1_1_Result, Nativized_Variable_FK_Parent, Work.CONSTR_Foot_Concat_1_1_2_1_2_Concat_1_Result, Ball_FK_Settings, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::CONSTR_Foot_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_Foot_Control_Stack_at_Item_2_1_Control, Work.CONSTR_Foot_Control_Stack_at_Item_2_1_Null, Work.CONSTR_Foot_Control_Stack_at_Item_2_1_Secondary, Work.CONSTR_Foot_Control_Stack_at_Item_2_1_Bottom_Null, Literals::CONSTR_Foot_Control_Stack_at_Item_2_1_Control_Suffix, Literals::CONSTR_Foot_Control_Stack_at_Item_Null_Suffix, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_703);
	URigVMNativized::Copy(Work.CONSTR_Foot_Control_Stack_at_Item_2_1_Control, Work.LocalVariable__CONSTR_Foot_ball_fk_control);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_705(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_705 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_705);
		if (!ensureMsgf(DispatchFn_705 && DispatchFn_705->Factory && DispatchFn_705->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_705_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_705_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_705_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_705_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_705;
		MemoryHandles_705.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_705_Prop, nullptr));
		MemoryHandles_705.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_705_Prop, nullptr));
		MemoryHandles_705.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Control_Stack_at_Item_2_1_Control), Invoke_RigDispatch_SetModuleMetadata_026_Value_705_Prop, nullptr));
		MemoryHandles_705.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_2_1_2_2_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_705_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_705;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_705(ExtendedExecuteContext.Factory, DispatchFn_705->Factory);
		(*DispatchFn_705->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_705, Predicates_705);
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_2_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_2_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_2_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_2_Concat_1_Result);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_heel_bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.CONSTR_Foot_GetTransform_3_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_3_CachedIndex));
	FRigUnit_HierarchyAddNull::StaticExecute(ExecuteContext, Work.CONSTR_Foot_GetTransform_3_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Control_Stack_at_Position_SpawnControl_Parent, Work.CONSTR_Foot_Concat_1_1_2_Concat_1_Result, Work.CONSTR_Foot_HierarchyAddNull_Item);
	URigVMNativized::Copy(Work.CONSTR_Foot_HierarchyAddNull_Item, Work.LocalVariable__CONSTR_Foot_heel_null);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_712(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_712 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_712);
		if (!ensureMsgf(DispatchFn_712 && DispatchFn_712->Factory && DispatchFn_712->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_712_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_712_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_712_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_712_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_712;
		MemoryHandles_712.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_712_Prop, nullptr));
		MemoryHandles_712.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_712_Prop, nullptr));
		MemoryHandles_712.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_HierarchyAddNull_Item), Invoke_RigDispatch_SetModuleMetadata_026_Value_712_Prop, nullptr));
		MemoryHandles_712.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_712_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_712;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_712(ExtendedExecuteContext.Factory, DispatchFn_712->Factory);
		(*DispatchFn_712->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_712, Predicates_712);
	}
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_prefix, Literals::CONSTR_Foot_Concat_Concat_B, Work.CONSTR_Foot_Concat_1_1_2_1_Concat_Result);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Concat_1_1_2_1_Concat_Result, Literals::CONSTR_Foot_Concat_1_1_2_1_Concat_1_B, Work.CONSTR_Foot_Concat_1_1_2_1_Concat_1_Result);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_tip_bone, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.CONSTR_Foot_GetTransform_3_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_GetTransform_3_1_CachedIndex));
	FRigUnit_HierarchyAddNull::StaticExecute(ExecuteContext, Work.CONSTR_Foot_GetTransform_3_1_Transform, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Space, Literals::Control_Stack_at_Position_SpawnControl_Parent, Work.CONSTR_Foot_Concat_1_1_2_1_Concat_1_Result, Work.CONSTR_Foot_HierarchyAddNull_1_Item);
	URigVMNativized::Copy(Work.CONSTR_Foot_HierarchyAddNull_1_Item, Work.LocalVariable__CONSTR_Foot_tip_null);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_026
		static const FName DispatchName_718(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_718 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_718);
		if (!ensureMsgf(DispatchFn_718 && DispatchFn_718->Factory && DispatchFn_718->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Name_718_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_718_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Value_718_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_026_Success_718_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_026_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_718;
		MemoryHandles_718.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Name), Invoke_RigDispatch_SetModuleMetadata_026_Name_718_Prop, nullptr));
		MemoryHandles_718.Add(FRigVMMemoryHandle((uint8*)&(Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace), Invoke_RigDispatch_SetModuleMetadata_026_NameSpace_718_Prop, nullptr));
		MemoryHandles_718.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_HierarchyAddNull_1_Item), Invoke_RigDispatch_SetModuleMetadata_026_Value_718_Prop, nullptr));
		MemoryHandles_718.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_DISPATCH_RigDispatch_SetModuleMetadata_1_2_1_Success), Invoke_RigDispatch_SetModuleMetadata_026_Success_718_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_718;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_718(ExtendedExecuteContext.Factory, DispatchFn_718->Factory);
		(*DispatchFn_718->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_718, Predicates_718);
	}
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.CONSTR_Foot_HierarchyAddNull_1_Item, Work.CONSTR_Foot_HierarchyAddNull_Item);
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_foot_roll_null, Nativized_Variable_foot_bk_control);
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_foot_bk_null, Work.LocalVariable__CONSTR_Foot_tip_null);
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_tip_control, Work.LocalVariable__CONSTR_Foot_heel_null);
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_ball_ik_control, Work.LocalVariable__CONSTR_Foot_tip_null);
	FRigUnit_Set_Offset_Transform_from_Current_14cb2555_98b66504::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_ball_ik_control, Work.Set_Offset_Transform_from_Current_14cb2555_98b66504_Work_724);
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_heel_null, Work.LocalVariable__CONSTR_Foot_foot_control_parent);
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_Foot_foot_ik_null, Nativized_Variable_foot_bk_control);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayMake_027
		static const FName DispatchName_728(TEXT("DISPATCH_RigVMDispatch_ArrayMake::Values:TArray<FRigElementKey>,Array:TArray<FRigElementKey>"));
		const FRigVMFunction* DispatchFn_728 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_728);
		if (!ensureMsgf(DispatchFn_728 && DispatchFn_728->Factory && DispatchFn_728->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayMake::Values:TArray<FRigElementKey>,Array:TArray<FRigElementKey>' not found or invalid"))) return;
		static const FArrayProperty* Invoke_RigVMDispatch_ArrayMake_027_Values_728_Property = CastFieldChecked<FArrayProperty>(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigVMDispatch_ArrayMake_027_Values)));
		static const FProperty* Invoke_RigVMDispatch_ArrayMake_027_Array_728_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigVMDispatch_ArrayMake_027_Array));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_728;
		MemoryHandles_728.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_Foot_heel_bone), Invoke_RigVMDispatch_ArrayMake_027_Values_728_Property->Inner, nullptr));
		MemoryHandles_728.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_Foot_tip_bone), Invoke_RigVMDispatch_ArrayMake_027_Values_728_Property->Inner, nullptr));
		MemoryHandles_728.Add(FRigVMMemoryHandle((uint8*)&(const_cast<FRigElementKey&>(Nativized_Variable_foot_bk_control)), Invoke_RigVMDispatch_ArrayMake_027_Values_728_Property->Inner, nullptr));
		MemoryHandles_728.Add(FRigVMMemoryHandle((uint8*)&(const_cast<FRigElementKey&>(Work.LocalVariable__CONSTR_Foot_foot_ik_null)), Invoke_RigVMDispatch_ArrayMake_027_Values_728_Property->Inner, nullptr));
		MemoryHandles_728.Add(FRigVMMemoryHandle((uint8*)&(const_cast<TArray<FRigElementKey>&>(Work.CONSTR_Foot_RerouteNode_23_Array)), Invoke_RigVMDispatch_ArrayMake_027_Array_728_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_728;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_728(ExtendedExecuteContext.Factory, DispatchFn_728->Factory);
		(*DispatchFn_728->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_728, Predicates_728);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayMake_027
		static const FName DispatchName_729(TEXT("DISPATCH_RigVMDispatch_ArrayMake::Values:TArray<FRigElementKey>,Array:TArray<FRigElementKey>"));
		const FRigVMFunction* DispatchFn_729 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_729);
		if (!ensureMsgf(DispatchFn_729 && DispatchFn_729->Factory && DispatchFn_729->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayMake::Values:TArray<FRigElementKey>,Array:TArray<FRigElementKey>' not found or invalid"))) return;
		static const FArrayProperty* Invoke_RigVMDispatch_ArrayMake_027_Values_729_Property = CastFieldChecked<FArrayProperty>(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigVMDispatch_ArrayMake_027_Values)));
		static const FProperty* Invoke_RigVMDispatch_ArrayMake_027_Array_729_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigVMDispatch_ArrayMake_027_Array));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_729;
		MemoryHandles_729.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_Foot_heel_ik_control), Invoke_RigVMDispatch_ArrayMake_027_Values_729_Property->Inner, nullptr));
		MemoryHandles_729.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_Foot_tip_control), Invoke_RigVMDispatch_ArrayMake_027_Values_729_Property->Inner, nullptr));
		MemoryHandles_729.Add(FRigVMMemoryHandle((uint8*)&(const_cast<FRigElementKey&>(Nativized_Variable_foot_bk_control)), Invoke_RigVMDispatch_ArrayMake_027_Values_729_Property->Inner, nullptr));
		MemoryHandles_729.Add(FRigVMMemoryHandle((uint8*)&(const_cast<FRigElementKey&>(Work.LocalVariable__CONSTR_Foot_foot_ik_null)), Invoke_RigVMDispatch_ArrayMake_027_Values_729_Property->Inner, nullptr));
		MemoryHandles_729.Add(FRigVMMemoryHandle((uint8*)&(const_cast<TArray<FRigElementKey>&>(Work.CONSTR_Foot_RerouteNode_18_Array)), Invoke_RigVMDispatch_ArrayMake_027_Array_729_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_729;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_729(ExtendedExecuteContext.Factory, DispatchFn_729->Factory);
		(*DispatchFn_729->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_729, Predicates_729);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayMake_027
		static const FName DispatchName_730(TEXT("DISPATCH_RigVMDispatch_ArrayMake::Values:TArray<FRigElementKey>,Array:TArray<FRigElementKey>"));
		const FRigVMFunction* DispatchFn_730 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_730);
		if (!ensureMsgf(DispatchFn_730 && DispatchFn_730->Factory && DispatchFn_730->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayMake::Values:TArray<FRigElementKey>,Array:TArray<FRigElementKey>' not found or invalid"))) return;
		static const FArrayProperty* Invoke_RigVMDispatch_ArrayMake_027_Values_730_Property = CastFieldChecked<FArrayProperty>(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigVMDispatch_ArrayMake_027_Values)));
		static const FProperty* Invoke_RigVMDispatch_ArrayMake_027_Array_730_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigVMDispatch_ArrayMake_027_Array));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_730;
		MemoryHandles_730.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_Foot_heel_bone), Invoke_RigVMDispatch_ArrayMake_027_Values_730_Property->Inner, nullptr));
		MemoryHandles_730.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_Foot_tip_bone), Invoke_RigVMDispatch_ArrayMake_027_Values_730_Property->Inner, nullptr));
		MemoryHandles_730.Add(FRigVMMemoryHandle((uint8*)&(const_cast<FRigElementKey&>(Work.LocalVariable__CONSTR_Foot_ball_bone)), Invoke_RigVMDispatch_ArrayMake_027_Values_730_Property->Inner, nullptr));
		MemoryHandles_730.Add(FRigVMMemoryHandle((uint8*)&(const_cast<FRigElementKey&>(Work.LocalVariable__CONSTR_Foot_foot_bone)), Invoke_RigVMDispatch_ArrayMake_027_Values_730_Property->Inner, nullptr));
		MemoryHandles_730.Add(FRigVMMemoryHandle((uint8*)&(const_cast<TArray<FRigElementKey>&>(Work.CONSTR_Foot_RerouteNode_11_Array)), Invoke_RigVMDispatch_ArrayMake_027_Array_730_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_730;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_730(ExtendedExecuteContext.Factory, DispatchFn_730->Factory);
		(*DispatchFn_730->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_730, Predicates_730);
	}
	FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::StaticExecute(ExecuteContext, Work.CONSTR_Foot_RerouteNode_23_Array, Work.CONSTR_Foot_RerouteNode_18_Array, Work.CONSTR_Foot_RerouteNode_11_Array, Work.LocalVariable__CONSTR_Foot_foot_roll_control, Work.LocalVariable__CONSTR_Foot_foot_roll_null, Literals::CONSTR_Foot_ResolveConnector_4_SkipSocket, Work.Setup_Reverse_Foot_b3c5fedb_b85aad4f_Work_731);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_ItemExists::StaticExecute(ExecuteContext, Nativized_Variable_Effector_Null, Work.CONSTR_Foot_ItemExists_Exists, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_Foot_ItemExists_CachedIndex));
	Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	while(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.CONSTR_Foot_ItemExists_Exists, Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun);
	if(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0090_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0091_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::Control_Stack_at_Position_SetMetadataTag_Tag, Literals::Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace, Work.CONSTR_Foot_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(Nativized_Variable_Module_Settings), Work.CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_023
		static const FName DispatchName_744(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool"));
		const FRigVMFunction* DispatchFn_744 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_744);
		if (!ensureMsgf(DispatchFn_744 && DispatchFn_744->Factory && DispatchFn_744->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_023_Name_744_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_023_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_023_NameSpace_744_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_023_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_023_Default_744_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_023_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_023_Value_744_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_023_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_023_Found_744_Prop = FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_Foot_b1422c97_fc2d07e7_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_023_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_744;
		MemoryHandles_744.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name), Invoke_RigDispatch_GetModuleMetadata_023_Name_744_Prop, nullptr));
		MemoryHandles_744.Add(FRigVMMemoryHandle((uint8*)&(Literals::Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace), Invoke_RigDispatch_GetModuleMetadata_023_NameSpace_744_Prop, nullptr));
		MemoryHandles_744.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight), Invoke_RigDispatch_GetModuleMetadata_023_Default_744_Prop, nullptr));
		MemoryHandles_744.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value), Invoke_RigDispatch_GetModuleMetadata_023_Value_744_Prop, nullptr));
		MemoryHandles_744.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found), Invoke_RigDispatch_GetModuleMetadata_023_Found_744_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_744;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_744(ExtendedExecuteContext.Factory, DispatchFn_744->Factory);
		(*DispatchFn_744->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_744, Predicates_744);
	}
	URigVMNativized::Copy(Work.CONSTR_Foot_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value, Work.CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Finalize_Controls_FindItemsWithMetadataTag_3_Items, Work.CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Local_Scale, Work.CONSTR_Foot_Finalize_Controls_Scale_Module_Controls_Global_Scale, Work.Scale_Module_Controls_08834c22_8d4cb142_Work_746);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(Nativized_Variable_Module_Settings), Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_Override);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(Nativized_Variable_Module_Settings), Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(Nativized_Variable_Module_Settings), Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(Nativized_Variable_Module_Settings), Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(Nativized_Variable_Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor));
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409::StaticExecute(ExecuteContext, Work.CONSTR_Foot_Finalize_Controls_FindItemsWithMetadataTag_3_Items, Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_Override, Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_LeftColor, Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_RightColor, Work.CONSTR_Foot_Finalize_Controls_Color_Module_Controls_CenterColor, Work.Color_Module_Controls_d3c16e96_6ff05409_Work_763);
	Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	while(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Nativized_Variable_Foot_Control_Metadata_Found, Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	if(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0093_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_Foot_RigVMFunction_ControlFlowBranch_1_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0094_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
}

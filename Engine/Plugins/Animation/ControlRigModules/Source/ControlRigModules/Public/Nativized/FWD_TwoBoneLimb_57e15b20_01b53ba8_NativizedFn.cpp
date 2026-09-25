// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "FWD_TwoBoneLimb_57e15b20_01b53ba8_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FWD_TwoBoneLimb_57e15b20_01b53ba8_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for FWD_TwoBoneLimb_57e15b20_01b53ba8. Safe to call multiple times.
void FWD_TwoBoneLimb_57e15b20_01b53ba8_Literals::InitializeLiterals()
{
	if (bLiteralsInitialized) return;
	bLiteralsInitialized = true;

	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.bUsePreferredRotationOrder = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitTranslationX.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitTranslationX.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitTranslationY.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitTranslationY.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitTranslationZ.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitTranslationZ.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitPitch.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitPitch.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitYaw.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitYaw.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitRoll.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitRoll.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitScaleX.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitScaleX.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitScaleY.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitScaleY.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitScaleZ.bMinimum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.LimitScaleZ.bMaximum = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Limits.bDrawLimits = true;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Shape.bVisible = true;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Shape.Name = TEXT("Sphere_Thick");
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Proxy.bIsProxy = false;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Proxy.DrivenControls.Reset();
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.FilteredChannels.Reset();
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.DisplayName = TEXT("");
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.bSelectable = true;
	ConstructionGraph___CONSTR_TwoBoneLimb_Wrist_Control_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.bUsePreferredRotationOrder = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Limits.bDrawLimits = true;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Shape.bVisible = true;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Shape.Name = TEXT("Default");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Proxy.bIsProxy = false;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Proxy.DrivenControls.Reset();
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.FilteredChannels.Reset();
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.DisplayName = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.bSelectable = true;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD = false;
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283 = FLinearColor(0.000000f,0.023085f,0.411458f,1.000000f);
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7 = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.CenterColor_9_451815E74D067531F58F1481A1F1093A = FLinearColor(1.000000f,1.000000f,0.000000f,1.000000f);
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA = 1.000000;
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.Prefix_20_9FB234E04294BF8728C826BB7A5A144F = TEXT("");
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.ControlSuffix_38_22656303422ECA15BCBD2B9A8541606C = TEXT("_ctrl");
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4 = TEXT("_l");
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175 = TEXT("_r");
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.CharacterFacingDownAxis_27_BF33E8B6479558C5C061D1B8F7EE63F5 = FVector(0.000000,1.000000,0.000000);
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4 = FVector(1.000000,0.000000,0.000000);
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4 = FVector(1.000000,0.000000,0.000000);
	LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D = FVector(0.000000,0.000000,1.000000);
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings.DebugSettings.bEnabled = false;
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings.DebugSettings.Scale = 10.000000f;
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings.DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	IKTwoBone_TwoBoneIKSimplePerItem_DebugSettings.bEnabled = false;
	IKTwoBone_TwoBoneIKSimplePerItem_DebugSettings.Scale = 10.000000f;
	IKTwoBone_TwoBoneIKSimplePerItem_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	Orient_Bones_AimBoneMath_DebugSettings.bEnabled = false;
	Orient_Bones_AimBoneMath_DebugSettings.Scale = 10.000000f;
	Orient_Bones_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	RigVMModel_Deprecated___CONSTR_TwoBoneLimb_Secondary_Axis = FVector(0.000000,1.000000,0.000000);
	FWD_TwoBoneLimb_PV_Follow_Up_Axis = FVector(0.000000,0.000000,1.000000);
	CONSTR_TwoBoneLimb_If_True = FVector(-1.000000,-1.000000,-1.000000);
	Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector(1.000000,0.000000,0.000000);
	CONSTR_TwoBoneLimb_If_False = FVector(1.000000,1.000000,1.000000);
	CONNECT_Arm_Connect_to_Module_Metadata_1_Connector.Type = ERigElementType::Connector;
	CONNECT_Arm_Connect_to_Module_Metadata_1_Connector.Name = TEXT("Settings Control");
	CONNECT_Arm_Connect_to_Module_Metadata_2_Connector.Type = ERigElementType::Connector;
	CONNECT_Arm_Connect_to_Module_Metadata_2_Connector.Name = TEXT("Pole Vector Parent");
	CONNECT_Arm_ResolveConnector_Connector.Type = ERigElementType::Connector;
	CONNECT_Arm_ResolveConnector_Connector.Name = TEXT("Arm Primary");
	CONNECT_Arm_Connect_to_Module_Metadata_2_1_Connector.Type = ERigElementType::Connector;
	CONNECT_Arm_Connect_to_Module_Metadata_2_1_Connector.Name = TEXT("FK Arm Space");
	FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_Parents.SetNum(2);
	CONNECT_Arm_Connect_to_Module_Metadata_Connector.Type = ERigElementType::Connector;
	CONNECT_Arm_Connect_to_Module_Metadata_Connector.Name = TEXT("Parent Control");
	CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms.SetNum(1);
	FWD_Basic_Twist_Rig_ResolveArrayConnector_Connector.Type = ERigElementType::Connector;
	FWD_Basic_Twist_Rig_ResolveArrayConnector_Connector.Name = TEXT("Twist Bones");
	LocalVariableDefault__FindClosestBone_closestBone.Type = ERigElementType::None;
	LocalVariableDefault__FindClosestBone_closestBone.Name = TEXT("");
	FWD_TwoBoneLimb_End_Ctrl.Type = ERigElementType::Control;
	FWD_TwoBoneLimb_End_Ctrl.Name = TEXT("");
	LocalVariableDefault__CONSTR_TwoBoneLimb_Aligned_Ctrl.Type = ERigElementType::None;
	LocalVariableDefault__CONSTR_TwoBoneLimb_Aligned_Ctrl.Name = TEXT("");
	LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori.Type = ERigElementType::Bone;
	LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori.Name = TEXT("");
	IKTwoBone_DebugLineItemSpace_Color = FLinearColor(0.200000f,0.200000f,0.200000f,1.000000f);
	ComputePoleVector_DebugTransformMutableItemSpace_Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Spaces.SetNum(3);
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
	INV_TwoBoneLimb_ResolveConnector_1_Connector.Type = ERigElementType::Connector;
	INV_TwoBoneLimb_ResolveConnector_1_Connector.Name = TEXT("Elbow Bone");
	LocalVariableDefault__Control_Stack_at_Position_the_null.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_null.Name = TEXT("");
	FWD_TwoBoneLimb_ParentConstraint_2_Parents.SetNum(1);
	IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorSpace.Type = ERigElementType::Bone;
	IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorSpace.Name = TEXT("");
	INV_TwoBoneLimb_ResolveConnector_2_Connector.Type = ERigElementType::Connector;
	INV_TwoBoneLimb_ResolveConnector_2_Connector.Name = TEXT("Hand Bone");
	INV_TwoBoneLimb_ResolveConnector_Connector.Type = ERigElementType::Connector;
	INV_TwoBoneLimb_ResolveConnector_Connector.Name = TEXT("Shoulder Bone");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Name = TEXT("Effector Ori");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name = TEXT("Item");
	Get_Side_Metadata_Get_Module_Metadata_4_Name = TEXT("Mirror Axis");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Name = TEXT("Aim Follow Bones");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Name = TEXT("Effector Null");
	FWD_TwoBoneLimb_Get_Module_Metadata_5_Name = TEXT("Rig Bones");
	FWD_TwoBoneLimb_Get_Module_Metadata_3_Name = TEXT("Aligned Null");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Color Center");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Name = TEXT("Keep Aligned");
	FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag = TEXT("Bones");
	CONSTR_TwoBoneLimb_Format_Name_2_suffix = TEXT("_pv_ik");
	ConstructionGraph___CONSTR_TwoBoneLimb_IK_Control_Basename = TEXT("hand");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix = TEXT("_ctrl");
	INV_TwoBoneLimb_Get_Module_Metadata_Name = TEXT("IK Control");
	INV_TwoBoneLimb_SetAnimationChannel_Channel = TEXT("PV Follow");
	INV_TwoBoneLimb_FindItemsWithMetadataTag_Tag = TEXT("Controls");
	INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag = TEXT("PV Controls");
	INV_TwoBoneLimb_Get_Metadata_Name = TEXT("Closest Bone");
	INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Tag = TEXT("Controls FK");
	RigVMModel_Deprecated___RigVMFunction_UserDefinedEvent_EventName = TEXT("Old Arm CONSTR");
	ConstructionGraph___Create_Sockets_SetMetadataTag_4_1_Tag = TEXT("Finger Leaf Bones");
	ConstructionGraph___Create_Sockets_Concat_1_1_B = TEXT("_socket");
	Add_Null_Above_Replace_New = NAME_None;
	CONSTR_TwoBoneLimb_SetMetadataTag_Tag = TEXT("Controls IK");
	Control_Stack_at_Position_Concat_2_B = TEXT("_sec");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Null");
	Control_Stack_at_Position_Concat_1_1_B = TEXT("_ctrl_null");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = TEXT("Bottom Null");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Secondary");
	Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Orig Parent");
	ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Name = TEXT("Arm PV Position");
	ConstructionGraph___Create_Sockets_Get_Module_Metadata_3_1_Name = TEXT("Finger Sockets");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Name = TEXT("Softness");
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_Name = TEXT("Hand Bone");
	ConstructionGraph___Get_Axis_Get_Module_Metadata_2_1_Name = TEXT("Secondary Axis");
	ConstructionGraph___CONSTR_TwoBoneLimb_Basename = TEXT("arm");
	CONSTR_TwoBoneLimb_Add_Null_Below_1_New_Suffix = TEXT("_oriNull");
	CONNECT_Arm_If_1_True = TEXT("Shoulder_R");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = TEXT("Color left");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix = TEXT("_null");
	CONNECT_Arm_If_True = TEXT("hand_r");
	ConstructionGraph___Get_Module_Metadata_4_1_Name = TEXT("elbow_bone_offset_globalSpace");
	CONNECT_Arm_If_1_False = TEXT("Shoulder_L");
	FWD_Basic_Twist_Rig_Get_Metadata_3_Name = TEXT("Twist Amount B");
	FWD_Basic_Twist_Rig_Get_Metadata_2_Name = TEXT("Twist Amount A");
	CONNECT_Arm_Connect_to_Module_Metadata_Module_Metadata_Name = TEXT("Parent Control");
	CONNECT_Arm_Connect_to_Module_Metadata_1_Module_Metadata_Name = TEXT("Settings Control");
	FWD_Basic_Twist_Rig_Get_Metadata_1_Name = TEXT("Twist Item B");
	CONNECT_Arm_If_False = TEXT("hand_l");
	CONNECT_Arm_If_2_False = TEXT("elbow_l");
	ConstructionGraph___Get_Module_Metadata_3_Name = TEXT("elbow_bone_offset");
	CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Optional_Suffix = TEXT("aimFollow");
	Get_Module_Metadata_3_1_Name = TEXT("Enable Softness");
	FWD_Basic_Twist_Rig_Get_Metadata_Name = TEXT("Twist Item A");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("Color Right");
	CONSTR_TwoBoneLimb_Add_Null_Below_New_Suffix = TEXT("_effector");
	Create_Bone_Chain_Concat_Concat_B = TEXT("_");
	CONSTR_TwoBoneLimb_Format_Name_1_1_suffix = TEXT("_wrist");
	ConstructionGraph___Get_Module_Metadata_1_1_Name = TEXT("Chest Space Null");
	CONSTR_TwoBoneLimb_Format_Name_suffix = TEXT("_fk_ik_switch");
	ConstructionGraph___Get_Module_Metadata_Name = TEXT("Body Control");
	Get_Module_Metadata_1_Name = TEXT("Primary Axis");
	Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	LocalVariable__FunctionLibrary___CONSTR_TwoBoneLimb_VariableNode_34_Value = TEXT("template");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Name = TEXT("Stretch");
	CONNECT_Arm_If_2_True = TEXT("elbow_r");
	RigVMModel_Deprecated___RigVMFunction_UserDefinedEvent_1_EventName = TEXT("Old Arm FWD");
	CONSTR_TwoBoneLimb_Concat_3_Concat_3_B = TEXT("_fk");
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = TEXT("FK Parent");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Name = TEXT("local");
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Name = TEXT("fk_ik_switch");
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = TEXT("PV Control");
	CONSTR_TwoBoneLimb_Set_Module_Metadata_Name = TEXT("Is Right Side");
	CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = TEXT("Control Size");
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.TranslationFilter.bX = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.TranslationFilter.bY = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.TranslationFilter.bZ = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.RotationFilter.bX = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.RotationFilter.bY = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.RotationFilter.bZ = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.ScaleFilter.bX = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.ScaleFilter.bY = true;
	FWD_TwoBoneLimb_ParentConstraint_2_Filter.ScaleFilter.bZ = true;
	ConstructionGraph___CollapseNode_Divide_B = 3.000000;
	FWD_TwoBoneLimb_Mirror_Threshold = -1.000000;
	IKTwoBone_DebugLineItemSpace_DebugDrawSettings.DepthPriority = SDPG_Foreground;
	IKTwoBone_DebugLineItemSpace_DebugDrawSettings.Lifetime = -1.000000f;
	FWD_TwoBoneLimb_If_True = -1.000000f;
	LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 1000000000.000000f;
	ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.001000f;
	Match_2_Bones_IK_onto_FK_ComputePoleVector_OffsetFactor = 2.000000f;
	Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index = 2;
	Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index = 1;
	FWD_TwoBoneLimb_Softness_MathFloatMul_5_B = 0.020000f;
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 15.000000f;
	FWD_TwoBoneLimb_IKTwoBone_Line_Thickness = 0.250000f;
	ComputePoleVector_MathVectorScale_3_Factor = 0.500000f;
	ComputePoleVector_DebugTransformMutableItemSpace_Scale = 20.000000f;
	Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 3;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 10.000000f;
	Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = -1;
	FWD_TwoBoneLimb_Softness_MathFloatGreater_B = 0.000001f;
	ConstructionGraph___CollapseNode_Get_Module_Metadata_2_Default = 50.000000f;
	IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight = 1.000000f;
	FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter.bX = true;
	FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter.bY = true;
	FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter.bZ = true;
	FWD_TwoBoneLimb_PV_Follow_Twist_Lock.bX = true;
	FWD_TwoBoneLimb_PV_Follow_Twist_Lock.bY = false;
	FWD_TwoBoneLimb_PV_Follow_Twist_Lock.bZ = false;
	FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
	FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
	FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_LimitsEnabled.Enabled.bMinimum = true;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_LimitsEnabled.Enabled.bMaximum = true;
	FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_AdvancedSettings.InterpolationType = EConstraintInterpType::Shortest;
	FWD_Basic_Twist_Rig_RotationConstraintLocalSpaceOffset_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::ZXY;
	ComputePoleVector_DebugTransformMutableItemSpace_Mode = ERigUnitDebugTransformMode::Axes;
	ComputePoleVector_MathQuaternionToEuler_RotationOrder = EEulerRotationOrder::XYZ;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	Has_Socket_CollectionChildrenArray_TypeToSearch = ERigElementType::Socket;
	IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind = EControlRigVectorKind::Location;
	Get_Side_Metadata_Get_Module_Metadata_4_NameSpace = ERigMetaDataNameSpace::Root;
	ConstructionGraph___Get_Module_Metadata_1_NameSpace = ERigMetaDataNameSpace::Parent;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace = ERigMetaDataNameSpace::Self;
	ConstructionGraph___If_False = ERigVMTransformSpace::LocalSpace;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = ERigUnitDebugTransformMode::Point;
	ConstructionGraph___Create_Sockets_CollectionChildrenArray_2_1_TypeToSearch = ERigElementType::Bone;
	Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform = false;
	IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space = ERigVMTransformSpace::GlobalSpace;
	Parent_Set_Transform_bInitial = false;
	IKTwoBone_ProjectTransformToNewParent_bNewParentInitial = false;
	FWD_TwoBoneLimb_GetTransform_1_1_Space = ERigVMTransformSpace::LocalSpace;
}

// Initializes work memory defaults for FWD_TwoBoneLimb_57e15b20_01b53ba8. Safe to call multiple times.
void FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO.Target = FVector(0.000000,0.000000,1.000000);
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO.Kind = EControlRigVectorKind::Location;
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO.Space.Type = ERigElementType::None;
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO.Space.Name = TEXT("");
	FWD_TwoBoneLimb_Multiply_1_2_B__IO = FVector(1.000000,1.000000,1.000000);
	FWD_TwoBoneLimb_Multiply_1_B__IO = FVector(1.000000,1.000000,1.000000);
	FWD_TwoBoneLimb_IKTwoBone_Secondary_Axis__IO = FVector(0.000000,1.000000,0.000000);
	FWD_TwoBoneLimb_Multiply_1_1_B__IO = FVector(1.000000,1.000000,1.000000);
	FWD_TwoBoneLimb_IKTwoBone_Primary_Axis__IO = FVector(1.000000,0.000000,0.000000);
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedParent.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element.Name = TEXT("");
	LocalVariable__FWD_TwoBoneLimb_Effector_Null.Type = ERigElementType::Bone;
	LocalVariable__FWD_TwoBoneLimb_Effector_Null.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element.Name = TEXT("");
	LocalVariable__FWD_TwoBoneLimb_Effector_Ori.Type = ERigElementType::Bone;
	LocalVariable__FWD_TwoBoneLimb_Effector_Ori.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value.Name = TEXT("");
	FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedChild.SetNum(1);
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_bIsInitialized.SetNum(1);
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_bIsInitialized[0] = false;
	FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent.Name = TEXT("");
	FWD_TwoBoneLimb_ParentConstraint_2_ChildCache.SetNum(1);
	FWD_TwoBoneLimb_ParentConstraint_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedChild.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_GetTransform_1_1_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element.Name = TEXT("");
	FWD_TwoBoneLimb_FindClosestBone_0_Value.Type = ERigElementType::None;
	FWD_TwoBoneLimb_FindClosestBone_0_Value.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value.Name = TEXT("");
	FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedChild.SetNum(1);
	FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent.SetNum(1);
	FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_Set_Transform_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ChildCache.SetNum(1);
	FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ChildCache.SetNum(1);
	FWD_TwoBoneLimb_At_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_At_Element.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element.Name = TEXT("");
	FWD_TwoBoneLimb_Get_Module_Metadata_3_Value.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_Get_Module_Metadata_3_Value.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value.Name = TEXT("");
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUpSpaceCache.SetNum(1);
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ChildCache.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_HierarchyGetParent_Parent.Name = TEXT("");
	FWD_TwoBoneLimb_HierarchyGetParent_CachedChild.SetNum(1);
	FWD_TwoBoneLimb_HierarchyGetParent_CachedParent.SetNum(1);
	FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_HierarchyGetParent_1_Parent.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_HierarchyGetParent_1_Parent.Name = TEXT("");
	FWD_TwoBoneLimb_HierarchyGetParent_1_CachedChild.SetNum(1);
	FWD_TwoBoneLimb_HierarchyGetParent_1_CachedParent.SetNum(1);
	FWD_TwoBoneLimb_At_2_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_At_2_Element.Name = TEXT("");
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_Parent.Type = ERigElementType::Bone;
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_Parent.Name = TEXT("");
	FWD_TwoBoneLimb_ParentConstraint_ChildCache.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element.Name = TEXT("");
	FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO.SetNum(1);
	FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ChildCache.SetNum(1);
	LocalVariable__FWD_TwoBoneLimb_Aligned_Null.Type = ERigElementType::Bone;
	LocalVariable__FWD_TwoBoneLimb_Aligned_Null.Name = TEXT("");
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_GetTransform_3_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedNewParent.SetNum(1);
	FWD_TwoBoneLimb_Set_Transform_1_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedOldParent.SetNum(1);
	FWD_TwoBoneLimb_ParentConstraint_1_ChildCache.SetNum(1);
	FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element.Name = TEXT("");
	FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedChild.SetNum(1);
	FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedParent.SetNum(1);
	FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element.Type = ERigElementType::None;
	FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element.Name = TEXT("");
	FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_CachedIndex.SetNum(1);
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun = NAME_None;
	FWD_TwoBoneLimb_Multiply_2_A = 1.000000;
	FWD_TwoBoneLimb_If_False = 1.000000f;
	FWD_TwoBoneLimb_Softness_MathFloatGreater_A = 1.000000f;
	FWD_TwoBoneLimb_Softness_MathFloatMul_4_B = 1.000000f;
	FWD_TwoBoneLimb_Get_Module_Metadata_4_Found = false;
	FWD_TwoBoneLimb_Get_Module_Metadata_5_Found = false;
	FWD_TwoBoneLimb_If_1_Condition = false;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Found = false;
	FWD_TwoBoneLimb_Get_Module_Metadata_3_Found = false;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Found = false;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Found = false;
	FWD_TwoBoneLimb_Get_Side_Metadata_Result = false;
	FWD_TwoBoneLimb_If_1_1_Condition = false;
	FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition = false;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Found = false;
	FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found = false;
	LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side = false;
	FWD_TwoBoneLimb_If_Condition = false;
	FWD_TwoBoneLimb_Softness_MathFloatGreater_Result = false;
	FWD_TwoBoneLimb_Softness_MathFloatGreater_1_Result = false;
	FWD_TwoBoneLimb_Softness_MathBoolAnd_Result = false;
	FWD_TwoBoneLimb_Softness_If_Condition = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(290);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(7);
}

void FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_GetTransform_3_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_GetTransform_1_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Set_Transform_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathVectorDistance_B);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Subtract_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Subtract_2_B);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Subtract_2_A);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathVectorDistance_A);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_1_2_B__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_1_B__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_IKTwoBone_Secondary_Axis__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_1_1_B__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Module_Metadata_4_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_IKTwoBone_Primary_Axis__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Unit_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_1_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Mirror_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Module_Metadata_5_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Effector_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Effector_Ori);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_1_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_bIsInitialized);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_2_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_2_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_GetTransform_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Aim_Follow_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_SetControlVisibility_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_FindClosestBone_0_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_SetControlVisibility_2_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Rig_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_SetControlVisibility_2_1_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Module_Metadata_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUpSpaceCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_At_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_2_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ParentCaches);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_SetControlVisibility_3_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_SetControlVisibility_3_1_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Aligned_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_GetTransform_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_ParentConstraint_1_ChildCache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_SetControlVisibility_1_CachedControlIndices);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Multiply_2_A);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatAbs_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatMul_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatMul_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatAdd_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatMul_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_False);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatAbs_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatGreater_A);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathVectorDistance_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatSub_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatNegate_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatExponential_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatMax_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatMul_4_B);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Module_Metadata_4_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Module_Metadata_5_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Module_Metadata_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Get_Side_Metadata_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_1_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatGreater_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathFloatGreater_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_MathBoolAnd_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_TwoBoneLimb_Softness_If_Condition);
	Get_Side_Metadata_9c46a1d5_1d1c929f_Work_144.GetUserDefinedDependencies(OutDependencies);
	IKTwoBone_d0b1c39d_3fbea959_Work_172.GetUserDefinedDependencies(OutDependencies);
	Project_to_New_Parents_bc5c9122_0f5bffa2_Work_173.GetUserDefinedDependencies(OutDependencies);
	Match_2_Bones_IK_onto_FK_a36e141c_754eca20_Work_227.GetUserDefinedDependencies(OutDependencies);
	FindClosestBone_b2163490_86dab4e6_Work_246.GetUserDefinedDependencies(OutDependencies);
	Parent_ab59ad2c_487d523a_Work_287.GetUserDefinedDependencies(OutDependencies);
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FQuat& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(const FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(*const_cast<FRigUnit_AimConstraint_WorldUp*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(const FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(*const_cast<FRigUnit_AimConstraint_WorldUp*>(&Value_0));
}

FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0.Space;
	return Value_1;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.Prefix_20_9FB234E04294BF8728C826BB7A5A144F;
	return Value_1;
}

const FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175;
	return Value_1;
}

const FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4;
	return Value_1;
}

const FTransform& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FTransform__0(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__0(*const_cast<TArray<FTransform>*>(&Value_0));
}

FTransform& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FTransform__0(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[0];
	return Value_1;
}

const double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FLinearColor& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	float& Value_2 = Value_1.Weight;
	return Value_2;
}

const FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

float& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	float& Value_2 = Value_1.Weight;
	return Value_2;
}

const FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4;
	return Value_1;
}

const FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D;
	return Value_1;
}

// /ControlRigModules/Modules58/Arm.Arm_C:FWD TwoBoneLimb
FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_Execute()
{ 
	namespace Literals = FWD_TwoBoneLimb_57e15b20_01b53ba8_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0010_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0011_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0013_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0015_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0016_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0017_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0019_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0021_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0022_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0024_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0025_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0027_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0029_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0031_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0032_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0034_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0036_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0037_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0039_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0040_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0041_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0043_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0284_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0285_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0286_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0287_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0288_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0289_RunInstructions;
	RunBlock_0010_True = [&]() -> ERigVMExecuteResult { 
		// {"BlockIndex":13,"LazyValueName":"True_150_1","NativeType":"FVector","Operand":{"Direction":"Input","NativeType":"FVector","Property":194,"Type":"Work"}}
		static const FProperty* Lazy_True_150_1_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties, True_150_1));
		TRigVMNativizedLazyValue<FVector> Lazy_True_150_1(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True__IO, Lazy_True_150_1_Property, 13, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0013_True();
		});
		// {"BlockIndex":14,"LazyValueName":"False_150_2","NativeType":"FVector","Operand":{"CallableArgumentName":"Primary_Axis","Direction":"Input","NativeType":"FVector","Type":"Work"}}
		static const FProperty* Lazy_False_150_2_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties, False_150_2));
		TRigVMNativizedLazyValue<FVector> Lazy_False_150_2(Primary_Axis, Lazy_False_150_2_Property);
		// {"BlockIndex":15,"LazyValueName":"True_165_1","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":207,"Type":"Work"}}
		static const FProperty* Lazy_True_165_1_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties, True_165_1));
		TRigVMNativizedLazyValue<float> Lazy_True_165_1(Work.FWD_TwoBoneLimb_Softness_MathFloatMul_Result, Lazy_True_165_1_Property, 15, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0015_True();
		});
		// {"BlockIndex":16,"LazyValueName":"True_171_1","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":211,"Type":"Work"}}
		static const FProperty* Lazy_True_171_1_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties, True_171_1));
		TRigVMNativizedLazyValue<float> Lazy_True_171_1(Work.FWD_TwoBoneLimb_Softness_MathFloatMul_1_Result, Lazy_True_171_1_Property, 16, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0016_True();
		});
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_143(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_143 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_143);
			if (!ensureMsgf(DispatchFn_143 && DispatchFn_143->Factory && DispatchFn_143->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_143_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_143_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_143_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_143;
			MemoryHandles_143.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_143_Prop, nullptr));
			MemoryHandles_143.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_143_Prop, nullptr));
			MemoryHandles_143.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_143_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_143;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_143(ExtendedExecuteContext.Factory, DispatchFn_143->Factory);
			(*DispatchFn_143->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_143, Predicates_143);
		}
		FRigUnit_Get_Side_Metadata_9c46a1d5_1d1c929f::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_1_Element, Work.FWD_TwoBoneLimb_Get_Side_Metadata_Result, Work.Get_Side_Metadata_9c46a1d5_1d1c929f_Work_144);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_Get_Side_Metadata_Result, Work.LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side);
		URigVMNativized::Copy(Auto_Determine_Axis, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_012
			static const FName DispatchName_150(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector"));
			const FRigVMFunction* DispatchFn_150 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_150);
			if (!ensureMsgf(DispatchFn_150 && DispatchFn_150->Factory && DispatchFn_150->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_012_Condition_150_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_012_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_012_Result_150_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_012_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_150;
			MemoryHandles_150.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition), Invoke_RigVMDispatch_If_012_Condition_150_Prop, nullptr));
			MemoryHandles_150.Add(Lazy_True_150_1.GetMemoryHandle());
			MemoryHandles_150.Add(Lazy_False_150_2.GetMemoryHandle());
			MemoryHandles_150.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result), Invoke_RigVMDispatch_If_012_Result_150_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_150;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_150(ExtendedExecuteContext.Factory, DispatchFn_150->Factory);
			(*DispatchFn_150->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_150, Predicates_150);
		}
		URigVMNativized::Copy(Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result), Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_IKTwoBone_Primary_Axis__IO));
		if (const ERigVMExecuteResult BlockResult = RunBlock_0284_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_Unit_1_Result), Work.FWD_TwoBoneLimb_Multiply_2_A);
		FRigVMFunction_MathDoubleMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Multiply_2_A, Mirror_Threshold, Work.FWD_TwoBoneLimb_Multiply_2_Result);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_Multiply_2_Result, Resolve_PropertyPath_FVector_Y(Work.FWD_TwoBoneLimb_IKTwoBone_Secondary_Axis__IO));
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_156(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_156 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_156);
			if (!ensureMsgf(DispatchFn_156 && DispatchFn_156->Factory && DispatchFn_156->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_156_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_156_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_156_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_156;
			MemoryHandles_156.Add(FRigVMMemoryHandle((uint8*)&(IK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_156_Prop, nullptr));
			MemoryHandles_156.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_156_Prop, nullptr));
			MemoryHandles_156.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_156_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_156;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_156(ExtendedExecuteContext.Factory, DispatchFn_156->Factory);
			(*DispatchFn_156->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_156, Predicates_156);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_157(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_157 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_157);
			if (!ensureMsgf(DispatchFn_157 && DispatchFn_157->Factory && DispatchFn_157->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_157_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_157_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_157_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_157;
			MemoryHandles_157.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_157_Prop, nullptr));
			MemoryHandles_157.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_157_Prop, nullptr));
			MemoryHandles_157.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_157_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_157;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_157(ExtendedExecuteContext.Factory, DispatchFn_157->Factory);
			(*DispatchFn_157->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_157, Predicates_157);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_158(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_158 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_158);
			if (!ensureMsgf(DispatchFn_158 && DispatchFn_158->Factory && DispatchFn_158->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_158_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_158_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_158_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_158;
			MemoryHandles_158.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_158_Prop, nullptr));
			MemoryHandles_158.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_158_Prop, nullptr));
			MemoryHandles_158.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_158_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_158;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_158(ExtendedExecuteContext.Factory, DispatchFn_158->Factory);
			(*DispatchFn_158->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_158, Predicates_158);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_159(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_159 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_159);
			if (!ensureMsgf(DispatchFn_159 && DispatchFn_159->Factory && DispatchFn_159->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_159_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_159_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_159_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_159;
			MemoryHandles_159.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_159_Prop, nullptr));
			MemoryHandles_159.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_159_Prop, nullptr));
			MemoryHandles_159.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_159_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_159;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_159(ExtendedExecuteContext.Factory, DispatchFn_159->Factory);
			(*DispatchFn_159->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_159, Predicates_159);
		}
		URigVMNativized::Copy(Enable_Softness, Work.FWD_TwoBoneLimb_If_1_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_013
			static const FName DispatchName_165(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
			const FRigVMFunction* DispatchFn_165 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_165);
			if (!ensureMsgf(DispatchFn_165 && DispatchFn_165->Factory && DispatchFn_165->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_013_False_165_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_False));
			static const FProperty* Invoke_RigVMDispatch_If_013_Condition_165_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_013_Result_165_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_165;
			MemoryHandles_165.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_If_1_Condition), Invoke_RigVMDispatch_If_013_Condition_165_Prop, nullptr));
			MemoryHandles_165.Add(Lazy_True_165_1.GetMemoryHandle());
			{
				TRigVMNativizedLazyValue<float> LazyArg_165_2(Literals::FWD_TwoBoneLimb_If_1_False, Invoke_RigVMDispatch_If_013_False_165_Property);
				MemoryHandles_165.Add(LazyArg_165_2.GetMemoryHandle());
			}
			MemoryHandles_165.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_If_1_Result), Invoke_RigVMDispatch_If_013_Result_165_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_165;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_165(ExtendedExecuteContext.Factory, DispatchFn_165->Factory);
			(*DispatchFn_165->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_165, Predicates_165);
		}
		URigVMNativized::Copy(Enable_Softness, Work.FWD_TwoBoneLimb_If_1_1_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_013
			static const FName DispatchName_171(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
			const FRigVMFunction* DispatchFn_171 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_171);
			if (!ensureMsgf(DispatchFn_171 && DispatchFn_171->Factory && DispatchFn_171->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_013_False_171_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_False));
			static const FProperty* Invoke_RigVMDispatch_If_013_Condition_171_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_013_Result_171_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_171;
			MemoryHandles_171.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_If_1_1_Condition), Invoke_RigVMDispatch_If_013_Condition_171_Prop, nullptr));
			MemoryHandles_171.Add(Lazy_True_171_1.GetMemoryHandle());
			{
				TRigVMNativizedLazyValue<float> LazyArg_171_2(Literals::FWD_TwoBoneLimb_If_1_False, Invoke_RigVMDispatch_If_013_False_171_Property);
				MemoryHandles_171.Add(LazyArg_171_2.GetMemoryHandle());
			}
			MemoryHandles_171.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_If_1_1_Result), Invoke_RigVMDispatch_If_013_Result_171_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_171;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_171(ExtendedExecuteContext.Factory, DispatchFn_171->Factory);
			(*DispatchFn_171->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_171, Predicates_171);
		}
		FRigUnit_IKTwoBone_d0b1c39d_3fbea959::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_IKTwoBone_Primary_Axis__IO, Work.FWD_TwoBoneLimb_IKTwoBone_Secondary_Axis__IO, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_Element, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Null, Enable_Stretch, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_OffsetFactor, Literals::FWD_TwoBoneLimb_IKTwoBone_Line_Thickness, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_If_1_Result, Work.FWD_TwoBoneLimb_If_1_1_Result, Work.IKTwoBone_d0b1c39d_3fbea959_Work_172);
		FRigUnit_Project_to_New_Parents_bc5c9122_0f5bffa2::StaticExecute(ExecuteContext, FK_Controls, Bones, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Project_to_New_Parents_bc5c9122_0f5bffa2_Work_173);
		Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
				static const FName DispatchName_175(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_175 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_175);
				if (!ensureMsgf(DispatchFn_175 && DispatchFn_175->Factory && DispatchFn_175->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_175_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_175_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_175_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_175_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_175_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_175_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_175;
				MemoryHandles_175.Add(FRigVMMemoryHandle((uint8*)&(IK_Controls), Invoke_RigVMDispatch_ArrayIterator_001_Array_175_Prop, nullptr));
				MemoryHandles_175.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_175_Prop, nullptr));
				MemoryHandles_175.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_175_Prop, nullptr));
				MemoryHandles_175.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_175_Prop, nullptr));
				MemoryHandles_175.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_175_Prop, nullptr));
				MemoryHandles_175.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_175_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_175;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_175(ExtendedExecuteContext.Factory, DispatchFn_175->Factory);
				(*DispatchFn_175->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_175, Predicates_175);
			}
			if(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0017_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
				static const FName DispatchName_182(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_182 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_182);
				if (!ensureMsgf(DispatchFn_182 && DispatchFn_182->Factory && DispatchFn_182->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_182_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_182_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_182_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_182_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_182_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_182_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_182;
				MemoryHandles_182.Add(FRigVMMemoryHandle((uint8*)&(FK_Controls), Invoke_RigVMDispatch_ArrayIterator_001_Array_182_Prop, nullptr));
				MemoryHandles_182.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_182_Prop, nullptr));
				MemoryHandles_182.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_182_Prop, nullptr));
				MemoryHandles_182.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_182_Prop, nullptr));
				MemoryHandles_182.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_182_Prop, nullptr));
				MemoryHandles_182.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_182_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_182;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_182(ExtendedExecuteContext.Factory, DispatchFn_182->Factory);
				(*DispatchFn_182->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_182, Predicates_182);
			}
			if(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0019_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0011_False = [&]() -> ERigVMExecuteResult { 
		FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
		Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, FK_Space, Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun);
			if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun == FLazyName(TEXT("True")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0021_True(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
			if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun == FLazyName(TEXT("False")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0022_False(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, local, Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun);
			if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("True")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0024_True(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
			if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("False")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0025_False(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
		Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
				static const FName DispatchName_214(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_214 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_214);
				if (!ensureMsgf(DispatchFn_214 && DispatchFn_214->Factory && DispatchFn_214->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_214_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_214_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_214_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_214_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_214_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_214_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_214;
				MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(FK_Controls), Invoke_RigVMDispatch_ArrayIterator_001_Array_214_Prop, nullptr));
				MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_214_Prop, nullptr));
				MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_214_Prop, nullptr));
				MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_214_Prop, nullptr));
				MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_214_Prop, nullptr));
				MemoryHandles_214.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_214_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_214;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_214(ExtendedExecuteContext.Factory, DispatchFn_214->Factory);
				(*DispatchFn_214->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_214, Predicates_214);
			}
			if(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0027_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_225(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_225 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_225);
			if (!ensureMsgf(DispatchFn_225 && DispatchFn_225->Factory && DispatchFn_225->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_225_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_225_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_225_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_225;
			MemoryHandles_225.Add(FRigVMMemoryHandle((uint8*)&(IK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_225_Prop, nullptr));
			MemoryHandles_225.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_225_Prop, nullptr));
			MemoryHandles_225.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_225_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_225;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_225(ExtendedExecuteContext.Factory, DispatchFn_225->Factory);
			(*DispatchFn_225->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_225, Predicates_225);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_226(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_226 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_226);
			if (!ensureMsgf(DispatchFn_226 && DispatchFn_226->Factory && DispatchFn_226->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_226_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_226_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_226_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_226;
			MemoryHandles_226.Add(FRigVMMemoryHandle((uint8*)&(IK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_226_Prop, nullptr));
			MemoryHandles_226.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_226_Prop, nullptr));
			MemoryHandles_226.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_226_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_226;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_226(ExtendedExecuteContext.Factory, DispatchFn_226->Factory);
			(*DispatchFn_226->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_226, Predicates_226);
		}
		FRigUnit_Match_2_Bones_IK_onto_FK_a36e141c_754eca20::StaticExecute(ExecuteContext, Bones, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_Element, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_1_1_Element, Work.Match_2_Bones_IK_onto_FK_a36e141c_754eca20_Work_227);
		FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
		Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
				static const FName DispatchName_230(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_230 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_230);
				if (!ensureMsgf(DispatchFn_230 && DispatchFn_230->Factory && DispatchFn_230->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_230_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_230_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_230_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_230_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_230_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_230_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_230;
				MemoryHandles_230.Add(FRigVMMemoryHandle((uint8*)&(IK_Controls), Invoke_RigVMDispatch_ArrayIterator_001_Array_230_Prop, nullptr));
				MemoryHandles_230.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_230_Prop, nullptr));
				MemoryHandles_230.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_230_Prop, nullptr));
				MemoryHandles_230.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_230_Prop, nullptr));
				MemoryHandles_230.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_230_Prop, nullptr));
				MemoryHandles_230.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_230_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_230;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_230(ExtendedExecuteContext.Factory, DispatchFn_230->Factory);
				(*DispatchFn_230->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_230, Predicates_230);
			}
			if(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0029_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0013_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0284_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_Unit_1_Result), Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True__IO));
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0015_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0285_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0286_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_Result, Work.FWD_TwoBoneLimb_Softness_If_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0016_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0287_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0286_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Result, Work.FWD_TwoBoneLimb_Softness_If_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_1_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0017_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Count, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Index);
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_Element, Literals::FWD_TwoBoneLimb_SetControlVisibility_2_Pattern, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_SetControlVisibility_2_CachedControlIndices));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0019_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Count, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Index);
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_1_1_Element, Literals::FWD_TwoBoneLimb_SetControlVisibility_2_Pattern, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_SetControlVisibility_2_1_CachedControlIndices));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0021_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0288_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0288_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		{ // Dispatch: Invoke_RigDispatch_GetMetadata_020
			static const FName DispatchName_195(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
			const FRigVMFunction* DispatchFn_195 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_195);
			if (!ensureMsgf(DispatchFn_195 && DispatchFn_195->Factory && DispatchFn_195->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Item_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Item));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Name_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Name));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_NameSpace_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Cache_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Cache));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Default_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Default));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Value_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Value));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Found_195_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_195;
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element), Invoke_RigDispatch_GetMetadata_020_Item_195_Prop, nullptr));
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name), Invoke_RigDispatch_GetMetadata_020_Name_195_Prop, nullptr));
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetMetadata_020_NameSpace_195_Prop, nullptr));
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Cache), Invoke_RigDispatch_GetMetadata_020_Cache_195_Prop, nullptr));
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetMetadata_020_Default_195_Prop, nullptr));
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value), Invoke_RigDispatch_GetMetadata_020_Value_195_Prop, nullptr));
			MemoryHandles_195.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Found), Invoke_RigDispatch_GetMetadata_020_Found_195_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_195;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_195(ExtendedExecuteContext.Factory, DispatchFn_195->Factory);
			(*DispatchFn_195->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_195, Predicates_195);
		}
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Value, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_CachedParent));
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_Parent, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO));
		FRigUnit_ParentConstraint::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::FWD_TwoBoneLimb_ParentConstraint_2_Filter, Work.FWD_TwoBoneLimb_ParentConstraint_2_Parents__IO, Literals::FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ParentConstraint_2_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ParentConstraint_2_ParentCaches));
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0022_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0024_True = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0025_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0288_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0288_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, FK_Arm_Rotation_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, FK_Arm_Rotation_Space, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_1_CachedNewParent));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_1_Transform), Work.FWD_TwoBoneLimb_Set_Transform_1_Value);
		FRigUnit_SetRotation::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_Set_Transform_1_Value, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_Set_Transform_1_CachedIndex));
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0027_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Count, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Index);
		{ // Dispatch: Invoke_RigDispatch_GetMetadata_020
			static const FName DispatchName_217(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
			const FRigVMFunction* DispatchFn_217 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_217);
			if (!ensureMsgf(DispatchFn_217 && DispatchFn_217->Factory && DispatchFn_217->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Item_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Item));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Name_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Name));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_NameSpace_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Cache_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Cache));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Default_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Default));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Value_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Value));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Found_217_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_217;
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element), Invoke_RigDispatch_GetMetadata_020_Item_217_Prop, nullptr));
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name), Invoke_RigDispatch_GetMetadata_020_Name_217_Prop, nullptr));
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetMetadata_020_NameSpace_217_Prop, nullptr));
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache), Invoke_RigDispatch_GetMetadata_020_Cache_217_Prop, nullptr));
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetMetadata_020_Default_217_Prop, nullptr));
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value), Invoke_RigDispatch_GetMetadata_020_Value_217_Prop, nullptr));
			MemoryHandles_217.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found), Invoke_RigDispatch_GetMetadata_020_Found_217_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_217;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_217(ExtendedExecuteContext.Factory, DispatchFn_217->Factory);
			(*DispatchFn_217->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_217, Predicates_217);
		}
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO));
		FRigUnit_ParentConstraint::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::FWD_TwoBoneLimb_ParentConstraint_2_Filter, Work.FWD_TwoBoneLimb_ParentConstraint_1_Parents__IO, Literals::FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ParentConstraint_1_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ParentConstraint_1_ParentCaches));
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_5_Element, Literals::FWD_TwoBoneLimb_SetControlVisibility_2_Pattern, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_SetControlVisibility_1_CachedControlIndices));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0029_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Count, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Index);
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_6_Element, Literals::FWD_TwoBoneLimb_SetControlVisibility_2_Pattern, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_SetControlVisibility_CachedControlIndices));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0031_True = [&]() -> ERigVMExecuteResult { 
		Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
		while(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
				static const FName DispatchName_243(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_243 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_243);
				if (!ensureMsgf(DispatchFn_243 && DispatchFn_243->Factory && DispatchFn_243->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_243_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_243_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_243_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_243_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_243_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_243_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_243;
				MemoryHandles_243.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayIterator_001_Array_243_Prop, nullptr));
				MemoryHandles_243.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_243_Prop, nullptr));
				MemoryHandles_243.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_243_Prop, nullptr));
				MemoryHandles_243.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_243_Prop, nullptr));
				MemoryHandles_243.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_243_Prop, nullptr));
				MemoryHandles_243.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_243_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_243;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_243(ExtendedExecuteContext.Factory, DispatchFn_243->Factory);
				(*DispatchFn_243->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_243, Predicates_243);
			}
			if(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0034_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0032_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0034_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index);
		FRigUnit_FindClosestBone_b2163490_86dab4e6::StaticExecute(ExecuteContext, Driven_Bones, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element, Work.FWD_TwoBoneLimb_FindClosestBone_0_Value, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FindClosestBone_b2163490_86dab4e6_Work_246);
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_FindClosestBone_0_Value, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_FindClosestBone_0_Value, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_ProjectTransformToNewParent_Transform, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_Set_Transform_CachedIndex));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0036_True = [&]() -> ERigVMExecuteResult { 
		// {"BlockIndex":39,"LazyValueName":"False_267_2","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":285,"Type":"Work"}}
		static const FProperty* Lazy_False_267_2_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties, False_267_2));
		TRigVMNativizedLazyValue<float> Lazy_False_267_2(Work.FWD_TwoBoneLimb_If_False, Lazy_False_267_2_Property, 39, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0039_False();
		});
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO);
		URigVMNativized::Copy(Work.LocalVariable__FWD_TwoBoneLimb_Effector_Null, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO));
		FRigUnit_PositionConstraintLocalSpaceOffset::StaticExecute(ExecuteContext, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Ori, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter, Work.FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Parents__IO, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_ParentCaches));
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO);
		URigVMNativized::Copy(Work.LocalVariable__FWD_TwoBoneLimb_Effector_Null, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO));
		FRigUnit_RotationConstraintLocalSpaceOffset::StaticExecute(ExecuteContext, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Ori, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, PV_Follow_Twist_Lock, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_Parents__IO, Literals::FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_ParentCaches));
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_263(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_263 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_263);
			if (!ensureMsgf(DispatchFn_263 && DispatchFn_263->Factory && DispatchFn_263->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_263_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_263_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_263_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_263;
			MemoryHandles_263.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__FWD_TwoBoneLimb_Aim_Follow_Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_263_Prop, nullptr));
			MemoryHandles_263.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_263_Prop, nullptr));
			MemoryHandles_263.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_At_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_263_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_263;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_263(ExtendedExecuteContext.Factory, DispatchFn_263->Factory);
			(*DispatchFn_263->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_263, Predicates_263);
		}
		URigVMNativized::Copy(Work.LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side, Work.FWD_TwoBoneLimb_If_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_013
			static const FName DispatchName_267(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
			const FRigVMFunction* DispatchFn_267 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_267);
			if (!ensureMsgf(DispatchFn_267 && DispatchFn_267->Factory && DispatchFn_267->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_013_True_267_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_True));
			static const FProperty* Invoke_RigVMDispatch_If_013_Condition_267_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_013_Result_267_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_267;
			MemoryHandles_267.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_If_Condition), Invoke_RigVMDispatch_If_013_Condition_267_Prop, nullptr));
			{
				TRigVMNativizedLazyValue<float> LazyArg_267_1(Literals::FWD_TwoBoneLimb_If_True, Invoke_RigVMDispatch_If_013_True_267_Property);
				MemoryHandles_267.Add(LazyArg_267_1.GetMemoryHandle());
			}
			MemoryHandles_267.Add(Lazy_False_267_2.GetMemoryHandle());
			MemoryHandles_267.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_If_Result), Invoke_RigVMDispatch_If_013_Result_267_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_267;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_267(ExtendedExecuteContext.Factory, DispatchFn_267->Factory);
			(*DispatchFn_267->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_267, Predicates_267);
		}
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_Multiply_1_B__IO));
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_Y(Work.FWD_TwoBoneLimb_Multiply_1_B__IO));
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_Z(Work.FWD_TwoBoneLimb_Multiply_1_B__IO));
		FRigVMFunction_MathVectorMul::StaticExecute(ExecuteContext, PV_Follow_Aim_Axis, Work.FWD_TwoBoneLimb_Multiply_1_B__IO, Work.FWD_TwoBoneLimb_Multiply_1_Result);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_Multiply_1_1_B__IO));
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_Y(Work.FWD_TwoBoneLimb_Multiply_1_1_B__IO));
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_Z(Work.FWD_TwoBoneLimb_Multiply_1_1_B__IO));
		FRigVMFunction_MathVectorMul::StaticExecute(ExecuteContext, PV_Follow_Up_Axis, Work.FWD_TwoBoneLimb_Multiply_1_1_B__IO, Work.FWD_TwoBoneLimb_Multiply_1_1_Result);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_X(Work.FWD_TwoBoneLimb_Multiply_1_2_B__IO));
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_Y(Work.FWD_TwoBoneLimb_Multiply_1_2_B__IO));
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_If_Result, Resolve_PropertyPath_FVector_Z(Work.FWD_TwoBoneLimb_Multiply_1_2_B__IO));
		FRigVMFunction_MathVectorMul::StaticExecute(ExecuteContext, PV_Follow_Aim_Direction, Work.FWD_TwoBoneLimb_Multiply_1_2_B__IO, Work.FWD_TwoBoneLimb_Multiply_1_2_Result);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_Multiply_1_2_Result, Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO));
		URigVMNativized::Copy(Work.LocalVariable__FWD_TwoBoneLimb_Effector_Ori, Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO));
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_Parents__IO);
		URigVMNativized::Copy(Work.LocalVariable__FWD_TwoBoneLimb_Effector_Ori, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_Parents__IO));
		FRigUnit_AimConstraintLocalSpaceOffset::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_At_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter, Work.FWD_TwoBoneLimb_Multiply_1_Result, Work.FWD_TwoBoneLimb_Multiply_1_1_Result, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUp__IO, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_Parents__IO, Literals::FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_AdvancedSettings, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_WorldUpSpaceCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_ParentCaches), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_AimConstraintLocalSpaceOffset_bIsInitialized));
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_285(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_285 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_285);
			if (!ensureMsgf(DispatchFn_285 && DispatchFn_285->Factory && DispatchFn_285->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_285_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_285_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_285_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_285;
			MemoryHandles_285.Add(FRigVMMemoryHandle((uint8*)&(IK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_285_Prop, nullptr));
			MemoryHandles_285.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_285_Prop, nullptr));
			MemoryHandles_285.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_285_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_285;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_285(ExtendedExecuteContext.Factory, DispatchFn_285->Factory);
			(*DispatchFn_285->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_285, Predicates_285);
		}
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_1_1_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_HierarchyGetParent_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_CachedParent));
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_Parent, Work.FWD_TwoBoneLimb_At_Element, Work.Parent_ab59ad2c_487d523a_Work_287);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0037_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0039_False = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Mirror_Threshold, Work.FWD_TwoBoneLimb_If_False);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0040_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.LocalVariable__FWD_TwoBoneLimb_Aligned_Null, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_HierarchyGetParent_1_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_1_CachedParent));
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_295(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_295 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_295);
			if (!ensureMsgf(DispatchFn_295 && DispatchFn_295->Factory && DispatchFn_295->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_295_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_295_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_295_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_295;
			MemoryHandles_295.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__FWD_TwoBoneLimb_Rig_Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_295_Prop, nullptr));
			MemoryHandles_295.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_295_Prop, nullptr));
			MemoryHandles_295.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_At_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_295_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_295;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_295(ExtendedExecuteContext.Factory, DispatchFn_295->Factory);
			(*DispatchFn_295->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_295, Predicates_295);
		}
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_ParentConstraint_Parents__IO);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_At_2_Element, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_ParentConstraint_Parents__IO));
		FRigUnit_ParentConstraint::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_1_Parent, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::FWD_TwoBoneLimb_ParentConstraint_2_Filter, Work.FWD_TwoBoneLimb_ParentConstraint_Parents__IO, Literals::FWD_TwoBoneLimb_ParentConstraint_2_AdvancedSettings, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ParentConstraint_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_ParentConstraint_ParentCaches));
		FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Items);
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_300(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_300 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_300);
			if (!ensureMsgf(DispatchFn_300 && DispatchFn_300->Factory && DispatchFn_300->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_300_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_300_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_300_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_300;
			MemoryHandles_300.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_300_Prop, nullptr));
			MemoryHandles_300.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_300_Prop, nullptr));
			MemoryHandles_300.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_300_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_300;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_300(ExtendedExecuteContext.Factory, DispatchFn_300->Factory);
			(*DispatchFn_300->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_300, Predicates_300);
		}
		URigVMNativized::Copy(Literals::FWD_TwoBoneLimb_ParentConstraint_2_Parents, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO);
		URigVMNativized::Copy(Work.LocalVariable__FWD_TwoBoneLimb_Aligned_Null, Resolve_PropertyPath_TArray_FConstraintParent__0_Item(Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO));
		FRigUnit_RotationConstraintLocalSpaceOffset::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_6_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::FWD_TwoBoneLimb_PositionConstraintLocalSpaceOffset_Filter, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_Parents__IO, Literals::FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_AdvancedSettings, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ChildCache), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_RotationConstraintLocalSpaceOffset_1_ParentCaches));
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.LocalVariable__FWD_TwoBoneLimb_Aligned_Null, Literals::FWD_TwoBoneLimb_SetControlVisibility_2_Pattern, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_SetControlVisibility_3_CachedControlIndices));
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0041_False = [&]() -> ERigVMExecuteResult { 
		FRigUnit_SetControlVisibility::StaticExecute(ExecuteContext, Work.LocalVariable__FWD_TwoBoneLimb_Aligned_Null, Literals::FWD_TwoBoneLimb_SetControlVisibility_2_Pattern, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_SetControlVisibility_3_1_CachedControlIndices));
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0043_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatSub::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatSub_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_1_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatDiv::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_1_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_1_Result);
		FRigVMFunction_MathFloatNegate::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_1_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatNegate_Result);
		FRigVMFunction_MathFloatExponential::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatNegate_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatExponential_Result);
		FRigVMFunction_MathFloatSub::StaticExecute(ExecuteContext, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatExponential_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_2_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_2_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatAdd::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatSub_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result);
		FRigVMFunction_MathFloatDiv::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result);
		FRigVMFunction_MathFloatMax::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Work.FWD_TwoBoneLimb_Softness_MathFloatMax_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0284_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[284].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_310(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_310 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_310);
			if (!ensureMsgf(DispatchFn_310 && DispatchFn_310->Factory && DispatchFn_310->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_310_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_310_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_310_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_310;
			MemoryHandles_310.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_310_Prop, nullptr));
			MemoryHandles_310.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_310_Prop, nullptr));
			MemoryHandles_310.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_310_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_310;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_310(ExtendedExecuteContext.Factory, DispatchFn_310->Factory);
			(*DispatchFn_310->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_310, Predicates_310);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_GetTransform_1_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_GetTransform_1_1_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.FWD_TwoBoneLimb_GetTransform_1_1_Transform), Work.FWD_TwoBoneLimb_Subtract_2_A);
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_313(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_313 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_313);
			if (!ensureMsgf(DispatchFn_313 && DispatchFn_313->Factory && DispatchFn_313->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_313_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_313_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_313_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_313;
			MemoryHandles_313.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_313_Prop, nullptr));
			MemoryHandles_313.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_313_Prop, nullptr));
			MemoryHandles_313.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_313_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_313;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_313(ExtendedExecuteContext.Factory, DispatchFn_313->Factory);
			(*DispatchFn_313->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_313, Predicates_313);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_GetTransform_3_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_GetTransform_3_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.FWD_TwoBoneLimb_GetTransform_3_Transform), Work.FWD_TwoBoneLimb_Subtract_2_B);
		FRigVMFunction_MathVectorSub::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Subtract_2_A, Work.FWD_TwoBoneLimb_Subtract_2_B, Work.FWD_TwoBoneLimb_Subtract_2_Result);
		FRigVMFunction_MathVectorUnit::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Subtract_2_Result, Work.FWD_TwoBoneLimb_Unit_1_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0285_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[285].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_318(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_318 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_318);
			if (!ensureMsgf(DispatchFn_318 && DispatchFn_318->Factory && DispatchFn_318->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_318_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_318_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_318_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_318;
			MemoryHandles_318.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_318_Prop, nullptr));
			MemoryHandles_318.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_318_Prop, nullptr));
			MemoryHandles_318.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_318_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_318;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_318(ExtendedExecuteContext.Factory, DispatchFn_318->Factory);
			(*DispatchFn_318->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_318, Predicates_318);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation_X(Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_4_Transform), Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_Value);
		FRigVMFunction_MathFloatAbs::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_Value, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0286_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[286].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		// {"BlockIndex":43,"LazyValueName":"True_345_1","NativeType":"float","Operand":{"Direction":"Input","NativeType":"float","Property":347,"Type":"Work"}}
		static const FProperty* Lazy_True_345_1_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_LazyProperties, True_345_1));
		TRigVMNativizedLazyValue<float> Lazy_True_345_1(Work.FWD_TwoBoneLimb_Softness_MathFloatMax_Result, Lazy_True_345_1_Property, 43, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0043_True();
		});
		URigVMNativized::Copy(Softness, Work.FWD_TwoBoneLimb_Softness_MathFloatGreater_A);
		FRigVMFunction_MathFloatGreater::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatGreater_A, Literals::FWD_TwoBoneLimb_Softness_MathFloatGreater_B, Work.FWD_TwoBoneLimb_Softness_MathFloatGreater_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatGreater::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatSub_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatGreater_1_Result);
		FRigVMFunction_MathBoolAnd::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatGreater_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatGreater_1_Result, Work.FWD_TwoBoneLimb_Softness_MathBoolAnd_Result);
		URigVMNativized::Copy(Work.FWD_TwoBoneLimb_Softness_MathBoolAnd_Result, Work.FWD_TwoBoneLimb_Softness_If_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_013
			static const FName DispatchName_345(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float"));
			const FRigVMFunction* DispatchFn_345 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_345);
			if (!ensureMsgf(DispatchFn_345 && DispatchFn_345->Factory && DispatchFn_345->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:float,False:float,Result:float' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_013_False_345_Property = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_False));
			static const FProperty* Invoke_RigVMDispatch_If_013_Condition_345_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_013_Result_345_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_If_013_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_345;
			MemoryHandles_345.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Softness_If_Condition), Invoke_RigVMDispatch_If_013_Condition_345_Prop, nullptr));
			MemoryHandles_345.Add(Lazy_True_345_1.GetMemoryHandle());
			{
				TRigVMNativizedLazyValue<float> LazyArg_345_2(Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Invoke_RigVMDispatch_If_013_False_345_Property);
				MemoryHandles_345.Add(LazyArg_345_2.GetMemoryHandle());
			}
			MemoryHandles_345.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Softness_If_Result), Invoke_RigVMDispatch_If_013_Result_345_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_345;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_345(ExtendedExecuteContext.Factory, DispatchFn_345->Factory);
			(*DispatchFn_345->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_345, Predicates_345);
		}
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatSub::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatSub_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_1_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatDiv::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_1_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_1_Result);
		FRigVMFunction_MathFloatNegate::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_1_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatNegate_Result);
		FRigVMFunction_MathFloatExponential::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatNegate_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatExponential_Result);
		FRigVMFunction_MathFloatSub::StaticExecute(ExecuteContext, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatExponential_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_2_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatSub_2_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0289_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatAdd::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatMul_6_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatSub_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result);
		FRigVMFunction_MathFloatDiv::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatAdd_1_Result, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result);
		FRigVMFunction_MathFloatMax::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_Exponential_Softness_MathFloatDiv_2_Result, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Work.FWD_TwoBoneLimb_Softness_MathFloatMax_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0287_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[287].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_361(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_361 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_361);
			if (!ensureMsgf(DispatchFn_361 && DispatchFn_361->Factory && DispatchFn_361->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_361_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_361_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_361_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_361;
			MemoryHandles_361.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_361_Prop, nullptr));
			MemoryHandles_361.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_361_Prop, nullptr));
			MemoryHandles_361.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_361_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_361;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_361(ExtendedExecuteContext.Factory, DispatchFn_361->Factory);
			(*DispatchFn_361->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_361, Predicates_361);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_1_1_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation_X(Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_5_Transform), Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Value);
		FRigVMFunction_MathFloatAbs::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Value, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0288_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[288].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_365(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_365 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_365);
			if (!ensureMsgf(DispatchFn_365 && DispatchFn_365->Factory && DispatchFn_365->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_365_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_365_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_365_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_365;
			MemoryHandles_365.Add(FRigVMMemoryHandle((uint8*)&(FK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_365_Prop, nullptr));
			MemoryHandles_365.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_365_Prop, nullptr));
			MemoryHandles_365.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_365_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_365;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_365(ExtendedExecuteContext.Factory, DispatchFn_365->Factory);
			(*DispatchFn_365->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_365, Predicates_365);
		}
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_2_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_HierarchyGetParent_2_1_1_CachedParent));
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0289_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[289].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_367(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_367 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_367);
			if (!ensureMsgf(DispatchFn_367 && DispatchFn_367->Factory && DispatchFn_367->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_367_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_367_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_367_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_367;
			MemoryHandles_367.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_367_Prop, nullptr));
			MemoryHandles_367.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_367_Prop, nullptr));
			MemoryHandles_367.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_367_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_367;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_367(ExtendedExecuteContext.Factory, DispatchFn_367->Factory);
			(*DispatchFn_367->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_367, Predicates_367);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_ArrayGetAtIndex_Element, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_3_Transform), Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_A);
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Null, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Draw_Transform, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.FWD_TwoBoneLimb_Softness_RigUnit_GetTransform_2_Transform), Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_B);
		FRigVMFunction_MathVectorDistance::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_A, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_B, Work.FWD_TwoBoneLimb_Softness_MathVectorDistance_Result);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0285_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0287_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigVMFunction_MathFloatAdd::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatAbs_1_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatAdd_Result);
		URigVMNativized::Copy(Softness, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_4_B);
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAdd_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_4_B, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_4_Result);
		FRigVMFunction_MathFloatMul::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_4_Result, Literals::FWD_TwoBoneLimb_Softness_MathFloatMul_5_B, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result);
		FRigVMFunction_MathFloatSub::StaticExecute(ExecuteContext, Work.FWD_TwoBoneLimb_Softness_MathFloatAdd_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatMul_5_Result, Work.FWD_TwoBoneLimb_Softness_MathFloatSub_Result);
		return ERigVMExecuteResult::Succeeded;
	};
	URigVMNativized::Copy(Literals::IKTwoBone_ProjectTransformToNewParent_bNewParentInitial, Work.LocalVariable__FWD_TwoBoneLimb_Is_on_Right_Side);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Ori);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones, Work.LocalVariable__FWD_TwoBoneLimb_Aim_Follow_Bones);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones, Work.LocalVariable__FWD_TwoBoneLimb_Rig_Bones);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__FWD_TwoBoneLimb_Aligned_Null);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Null);
	URigVMNativized::Copy(Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale, Work.LocalVariable__FWD_TwoBoneLimb_Mirror_Axis);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_003
		static const FName DispatchName_127(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FVector,Value:FVector,Found:bool"));
		const FRigVMFunction* DispatchFn_127 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_127);
		if (!ensureMsgf(DispatchFn_127 && DispatchFn_127->Factory && DispatchFn_127->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FVector,Value:FVector,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Name_127_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_NameSpace_127_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Default_127_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Value_127_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Found_127_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_127;
		MemoryHandles_127.Add(FRigVMMemoryHandle((uint8*)&(Literals::Get_Side_Metadata_Get_Module_Metadata_4_Name), Invoke_RigDispatch_GetModuleMetadata_003_Name_127_Prop, nullptr));
		MemoryHandles_127.Add(FRigVMMemoryHandle((uint8*)&(Literals::Get_Side_Metadata_Get_Module_Metadata_4_NameSpace), Invoke_RigDispatch_GetModuleMetadata_003_NameSpace_127_Prop, nullptr));
		MemoryHandles_127.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale), Invoke_RigDispatch_GetModuleMetadata_003_Default_127_Prop, nullptr));
		MemoryHandles_127.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_4_Value), Invoke_RigDispatch_GetModuleMetadata_003_Value_127_Prop, nullptr));
		MemoryHandles_127.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_4_Found), Invoke_RigDispatch_GetModuleMetadata_003_Found_127_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_127;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_127(ExtendedExecuteContext.Factory, DispatchFn_127->Factory);
		(*DispatchFn_127->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_127, Predicates_127);
	}
	URigVMNativized::Copy(Work.FWD_TwoBoneLimb_Get_Module_Metadata_4_Value, Work.LocalVariable__FWD_TwoBoneLimb_Mirror_Axis);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_129(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* DispatchFn_129 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_129);
		if (!ensureMsgf(DispatchFn_129 && DispatchFn_129->Factory && DispatchFn_129->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_129_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_129_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_129_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_129_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_129_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_129;
		MemoryHandles_129.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_129_Prop, nullptr));
		MemoryHandles_129.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_129_Prop, nullptr));
		MemoryHandles_129.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetModuleMetadata_004_Default_129_Prop, nullptr));
		MemoryHandles_129.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_129_Prop, nullptr));
		MemoryHandles_129.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_129_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_129;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_129(ExtendedExecuteContext.Factory, DispatchFn_129->Factory);
		(*DispatchFn_129->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_129, Predicates_129);
	}
	URigVMNativized::Copy(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Value, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Null);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_131(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* DispatchFn_131 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_131);
		if (!ensureMsgf(DispatchFn_131 && DispatchFn_131->Factory && DispatchFn_131->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_131_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_131_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_131_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_131_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_131_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_131;
		MemoryHandles_131.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_Get_Module_Metadata_3_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_131_Prop, nullptr));
		MemoryHandles_131.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_131_Prop, nullptr));
		MemoryHandles_131.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetModuleMetadata_004_Default_131_Prop, nullptr));
		MemoryHandles_131.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_3_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_131_Prop, nullptr));
		MemoryHandles_131.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_3_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_131_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_131;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_131(ExtendedExecuteContext.Factory, DispatchFn_131->Factory);
		(*DispatchFn_131->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_131, Predicates_131);
	}
	URigVMNativized::Copy(Work.FWD_TwoBoneLimb_Get_Module_Metadata_3_Value, Work.LocalVariable__FWD_TwoBoneLimb_Aligned_Null);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_005
		static const FName DispatchName_133(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_133 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_133);
		if (!ensureMsgf(DispatchFn_133 && DispatchFn_133->Factory && DispatchFn_133->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Name_133_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_NameSpace_133_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Default_133_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Value_133_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Found_133_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_133;
		MemoryHandles_133.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_Get_Module_Metadata_5_Name), Invoke_RigDispatch_GetModuleMetadata_005_Name_133_Prop, nullptr));
		MemoryHandles_133.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetModuleMetadata_005_NameSpace_133_Prop, nullptr));
		MemoryHandles_133.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones), Invoke_RigDispatch_GetModuleMetadata_005_Default_133_Prop, nullptr));
		MemoryHandles_133.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_5_Value), Invoke_RigDispatch_GetModuleMetadata_005_Value_133_Prop, nullptr));
		MemoryHandles_133.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_5_Found), Invoke_RigDispatch_GetModuleMetadata_005_Found_133_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_133;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_133(ExtendedExecuteContext.Factory, DispatchFn_133->Factory);
		(*DispatchFn_133->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_133, Predicates_133);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayClone_4590
		static const FName DispatchName_134(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>"));
		const FRigVMFunction* DispatchFn_134 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_134);
		if (!ensureMsgf(DispatchFn_134 && DispatchFn_134->Factory && DispatchFn_134->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Array_134_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Clone_134_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Clone));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_134;
		MemoryHandles_134.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_Get_Module_Metadata_5_Value), Invoke_RigVMDispatch_ArrayClone_4590_Array_134_Prop, nullptr));
		MemoryHandles_134.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__FWD_TwoBoneLimb_Rig_Bones), Invoke_RigVMDispatch_ArrayClone_4590_Clone_134_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_134;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_134(ExtendedExecuteContext.Factory, DispatchFn_134->Factory);
		(*DispatchFn_134->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_134, Predicates_134);
	}
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_005
		static const FName DispatchName_135(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
		const FRigVMFunction* DispatchFn_135 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_135);
		if (!ensureMsgf(DispatchFn_135 && DispatchFn_135->Factory && DispatchFn_135->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Name_135_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_NameSpace_135_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Default_135_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Value_135_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_005_Found_135_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_005_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_135;
		MemoryHandles_135.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Name), Invoke_RigDispatch_GetModuleMetadata_005_Name_135_Prop, nullptr));
		MemoryHandles_135.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetModuleMetadata_005_NameSpace_135_Prop, nullptr));
		MemoryHandles_135.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones), Invoke_RigDispatch_GetModuleMetadata_005_Default_135_Prop, nullptr));
		MemoryHandles_135.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Value), Invoke_RigDispatch_GetModuleMetadata_005_Value_135_Prop, nullptr));
		MemoryHandles_135.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Found), Invoke_RigDispatch_GetModuleMetadata_005_Found_135_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_135;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_135(ExtendedExecuteContext.Factory, DispatchFn_135->Factory);
		(*DispatchFn_135->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_135, Predicates_135);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayClone_4590
		static const FName DispatchName_136(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>"));
		const FRigVMFunction* DispatchFn_136 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_136);
		if (!ensureMsgf(DispatchFn_136 && DispatchFn_136->Factory && DispatchFn_136->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Array_136_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Clone_136_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Clone));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_136;
		MemoryHandles_136.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Value), Invoke_RigVMDispatch_ArrayClone_4590_Array_136_Prop, nullptr));
		MemoryHandles_136.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__FWD_TwoBoneLimb_Aim_Follow_Bones), Invoke_RigVMDispatch_ArrayClone_4590_Clone_136_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_136;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_136(ExtendedExecuteContext.Factory, DispatchFn_136->Factory);
		(*DispatchFn_136->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_136, Predicates_136);
	}
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_137(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* DispatchFn_137 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_137);
		if (!ensureMsgf(DispatchFn_137 && DispatchFn_137->Factory && DispatchFn_137->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_137_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_137_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_137_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_137_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_137_Prop = FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_TwoBoneLimb_57e15b20_01b53ba8_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_137;
		MemoryHandles_137.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_137_Prop, nullptr));
		MemoryHandles_137.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_137_Prop, nullptr));
		MemoryHandles_137.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetModuleMetadata_004_Default_137_Prop, nullptr));
		MemoryHandles_137.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_137_Prop, nullptr));
		MemoryHandles_137.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_137_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_137;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_137(ExtendedExecuteContext.Factory, DispatchFn_137->Factory);
		(*DispatchFn_137->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_137, Predicates_137);
	}
	URigVMNativized::Copy(Work.FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Value, Work.LocalVariable__FWD_TwoBoneLimb_Effector_Ori);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun = NAME_None;
	while(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, FK_or_IK, Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun);
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0010_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_6_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0011_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	while(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Attach_Skeleton, Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0031_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0032_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	while(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Enable_PV_Follow, Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0036_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0037_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	while(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Keep_Aligned, Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0040_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.FWD_TwoBoneLimb_RigVMFunction_ControlFlowBranch_2_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0041_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	// Jump Forward: Nothing to do here
}

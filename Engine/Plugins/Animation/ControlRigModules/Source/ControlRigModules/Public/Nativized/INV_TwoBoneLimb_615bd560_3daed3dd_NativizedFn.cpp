// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "INV_TwoBoneLimb_615bd560_3daed3dd_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(INV_TwoBoneLimb_615bd560_3daed3dd_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for INV_TwoBoneLimb_615bd560_3daed3dd. Safe to call multiple times.
void INV_TwoBoneLimb_615bd560_3daed3dd_Literals::InitializeLiterals()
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

// Initializes work memory defaults for INV_TwoBoneLimb_615bd560_3daed3dd. Safe to call multiple times.
void FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	INV_TwoBoneLimb_Get_Module_Metadata_Value.Type = ERigElementType::Bone;
	INV_TwoBoneLimb_Get_Module_Metadata_Value.Name = TEXT("");
	INV_TwoBoneLimb_SetAnimationChannel_CachedChannelKey.SetNum(1);
	INV_TwoBoneLimb_SetAnimationChannel_CachedChannelHash.SetNum(1);
	INV_TwoBoneLimb_SetAnimationChannel_CachedChannelHash[0] = -1;
	INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
	INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
	INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value.Type = ERigElementType::Bone;
	INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value.Name = TEXT("");
	INV_TwoBoneLimb_ProjectTransformToNewParent_CachedChild.SetNum(1);
	INV_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent.SetNum(1);
	INV_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent.SetNum(1);
	INV_TwoBoneLimb_Set_Transform_CachedIndex.SetNum(1);
	INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Type = ERigElementType::None;
	INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element.Name = TEXT("");
	INV_TwoBoneLimb_At_Element.Type = ERigElementType::None;
	INV_TwoBoneLimb_At_Element.Name = TEXT("");
	INV_TwoBoneLimb_At_1_Element.Type = ERigElementType::None;
	INV_TwoBoneLimb_At_1_Element.Name = TEXT("");
	INV_TwoBoneLimb_Get_Metadata_1_Value.Type = ERigElementType::Bone;
	INV_TwoBoneLimb_Get_Metadata_1_Value.Name = TEXT("");
	INV_TwoBoneLimb_For_Each_Element.Type = ERigElementType::None;
	INV_TwoBoneLimb_For_Each_Element.Name = TEXT("");
	INV_TwoBoneLimb_ResolveConnector_1_Result.Type = ERigElementType::Connector;
	INV_TwoBoneLimb_ResolveConnector_1_Result.Name = TEXT("");
	INV_TwoBoneLimb_GetTransform_CachedIndex.SetNum(1);
	INV_TwoBoneLimb_Set_Transform_1_CachedIndex.SetNum(1);
	INV_TwoBoneLimb_At_2_Element.Type = ERigElementType::None;
	INV_TwoBoneLimb_At_2_Element.Name = TEXT("");
	INV_TwoBoneLimb_ResolveConnector_2_Result.Type = ERigElementType::Connector;
	INV_TwoBoneLimb_ResolveConnector_2_Result.Name = TEXT("");
	INV_TwoBoneLimb_ResolveConnector_Result.Type = ERigElementType::Connector;
	INV_TwoBoneLimb_ResolveConnector_Result.Name = TEXT("");
	INV_TwoBoneLimb_Get_Metadata_Value.Type = ERigElementType::Bone;
	INV_TwoBoneLimb_Get_Metadata_Value.Name = TEXT("");
	INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
	INV_TwoBoneLimb_SetAnimationChannel_Control = NAME_None;
	INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	INV_TwoBoneLimb_For_Each_BlockToRun = NAME_None;
	INV_TwoBoneLimb_Get_Metadata_1_Found = false;
	INV_TwoBoneLimb_ResolveConnector_2_bIsConnected = false;
	INV_TwoBoneLimb_ResolveConnector_1_bIsConnected = false;
	INV_TwoBoneLimb_ResolveConnector_bIsConnected = false;
	INV_TwoBoneLimb_Get_Metadata_Found = false;
	INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found = false;
	INV_TwoBoneLimb_Get_Module_Metadata_Found = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(291);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(6);
}

void FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ProjectTransformToNewParent_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Module_Metadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_SetAnimationChannel_CachedChannelKey);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_SetAnimationChannel_CachedChannelHash);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_FindItemsWithMetadataTag_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ProjectTransformToNewParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_At_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Metadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_FindItemsWithMetadataTag_2_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Metadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_For_Each_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Metadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ResolveConnector_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_At_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ResolveConnector_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ResolveConnector_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Metadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_SetAnimationChannel_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_For_Each_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_For_Each_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_For_Each_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_For_Each_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Metadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ResolveConnector_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ResolveConnector_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_ResolveConnector_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Metadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, INV_TwoBoneLimb_Get_Module_Metadata_Found);
	Parent_ab59ad2c_487d523a_Work_409.GetUserDefinedDependencies(OutDependencies);
	Parent_ab59ad2c_487d523a_Work_416.GetUserDefinedDependencies(OutDependencies);
	Parent_ab59ad2c_487d523a_Work_419.GetUserDefinedDependencies(OutDependencies);
	Parent_ab59ad2c_487d523a_Work_422.GetUserDefinedDependencies(OutDependencies);
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FQuat& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(const FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(*const_cast<FRigUnit_AimConstraint_WorldUp*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(const FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(*const_cast<FRigUnit_AimConstraint_WorldUp*>(&Value_0));
}

FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0.Space;
	return Value_1;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.Prefix_20_9FB234E04294BF8728C826BB7A5A144F;
	return Value_1;
}

const FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175;
	return Value_1;
}

const FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4;
	return Value_1;
}

const FTransform& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FTransform__0(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__0(*const_cast<TArray<FTransform>*>(&Value_0));
}

FTransform& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FTransform__0(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[0];
	return Value_1;
}

const double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FLinearColor& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	float& Value_2 = Value_1.Weight;
	return Value_2;
}

const FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

float& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	float& Value_2 = Value_1.Weight;
	return Value_2;
}

const FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4;
	return Value_1;
}

const FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D;
	return Value_1;
}

// /ControlRigModules/Modules58/Arm.Arm_C:INV TwoBoneLimb
FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_Execute()
{ 
	namespace Literals = INV_TwoBoneLimb_615bd560_3daed3dd_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0044_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0046_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0047_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0049_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0051_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0290_RunInstructions;
	RunBlock_0044_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count, Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index);
		if (const ERigVMExecuteResult BlockResult = RunBlock_0290_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		Work.INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
		while(Work.INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found, Work.INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun);
			if(Work.INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("True")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0046_True(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
			if(Work.INV_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("False")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0047_False(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0046_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0290_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		if (const ERigVMExecuteResult BlockResult = RunBlock_0290_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigUnit_ProjectTransformToNewParent::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element, Literals::IKTwoBone_ProjectTransformToNewParent_bChildInitial, Work.INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value, Literals::IKTwoBone_ProjectTransformToNewParent_bChildInitial, Work.INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_ProjectTransformToNewParent_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_ProjectTransformToNewParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_ProjectTransformToNewParent_CachedOldParent), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_ProjectTransformToNewParent_CachedNewParent));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_ProjectTransformToNewParent_Transform, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::IKTwoBone_ProjectTransformToNewParent_bChildInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_Set_Transform_CachedIndex));
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0047_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0049_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Count, Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
		{ // Dispatch: Invoke_RigDispatch_GetMetadata_020
			static const FName DispatchName_408(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
			const FRigVMFunction* DispatchFn_408 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_408);
			if (!ensureMsgf(DispatchFn_408 && DispatchFn_408->Factory && DispatchFn_408->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Item_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Item));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Name_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Name));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_NameSpace_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Cache_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Cache));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Default_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Default));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Value_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Value));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Found_408_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_408;
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element), Invoke_RigDispatch_GetMetadata_020_Item_408_Prop, nullptr));
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Literals::INV_TwoBoneLimb_Get_Metadata_Name), Invoke_RigDispatch_GetMetadata_020_Name_408_Prop, nullptr));
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetMetadata_020_NameSpace_408_Prop, nullptr));
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Metadata_Cache), Invoke_RigDispatch_GetMetadata_020_Cache_408_Prop, nullptr));
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetMetadata_020_Default_408_Prop, nullptr));
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Metadata_Value), Invoke_RigDispatch_GetMetadata_020_Value_408_Prop, nullptr));
			MemoryHandles_408.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Metadata_Found), Invoke_RigDispatch_GetMetadata_020_Found_408_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_408;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_408(ExtendedExecuteContext.Factory, DispatchFn_408->Factory);
			(*DispatchFn_408->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_408, Predicates_408);
		}
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element, Work.INV_TwoBoneLimb_Get_Metadata_Value, Work.Parent_ab59ad2c_487d523a_Work_409);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0051_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.INV_TwoBoneLimb_For_Each_Count, Work.INV_TwoBoneLimb_For_Each_Index);
		{ // Dispatch: Invoke_RigDispatch_GetMetadata_020
			static const FName DispatchName_428(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
			const FRigVMFunction* DispatchFn_428 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_428);
			if (!ensureMsgf(DispatchFn_428 && DispatchFn_428->Factory && DispatchFn_428->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Item_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Item));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Name_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Name));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_NameSpace_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Cache_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Cache));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Default_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Default));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Value_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Value));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Found_428_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_428;
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_For_Each_Element), Invoke_RigDispatch_GetMetadata_020_Item_428_Prop, nullptr));
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Literals::INV_TwoBoneLimb_Get_Metadata_Name), Invoke_RigDispatch_GetMetadata_020_Name_428_Prop, nullptr));
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetMetadata_020_NameSpace_428_Prop, nullptr));
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Metadata_1_Cache), Invoke_RigDispatch_GetMetadata_020_Cache_428_Prop, nullptr));
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetMetadata_020_Default_428_Prop, nullptr));
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Metadata_1_Value), Invoke_RigDispatch_GetMetadata_020_Value_428_Prop, nullptr));
			MemoryHandles_428.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Metadata_1_Found), Invoke_RigDispatch_GetMetadata_020_Found_428_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_428;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_428(ExtendedExecuteContext.Factory, DispatchFn_428->Factory);
			(*DispatchFn_428->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_428, Predicates_428);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_Get_Metadata_1_Value, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_GetTransform_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_GetTransform_CachedIndex));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_For_Each_Element, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_GetTransform_Transform, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::IKTwoBone_ProjectTransformToNewParent_bChildInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_Set_Transform_1_CachedIndex));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0290_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[290].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigDispatch_GetMetadata_020
			static const FName DispatchName_434(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
			const FRigVMFunction* DispatchFn_434 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_434);
			if (!ensureMsgf(DispatchFn_434 && DispatchFn_434->Factory && DispatchFn_434->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Item_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Item));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Name_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Name));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_NameSpace_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Cache_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Cache));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Default_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Default));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Value_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Value));
			static const FProperty* Invoke_RigDispatch_GetMetadata_020_Found_434_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetMetadata_020_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_434;
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element), Invoke_RigDispatch_GetMetadata_020_Item_434_Prop, nullptr));
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_1_Name), Invoke_RigDispatch_GetMetadata_020_Name_434_Prop, nullptr));
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetMetadata_020_NameSpace_434_Prop, nullptr));
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Cache), Invoke_RigDispatch_GetMetadata_020_Cache_434_Prop, nullptr));
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetMetadata_020_Default_434_Prop, nullptr));
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Value), Invoke_RigDispatch_GetMetadata_020_Value_434_Prop, nullptr));
			MemoryHandles_434.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigDispatch_GetMetadata_Found), Invoke_RigDispatch_GetMetadata_020_Found_434_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_434;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_434(ExtendedExecuteContext.Factory, DispatchFn_434->Factory);
			(*DispatchFn_434->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_434, Predicates_434);
		}
		return ERigVMExecuteResult::Succeeded;
	};
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
		static const FName DispatchName_381(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* DispatchFn_381 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_381);
		if (!ensureMsgf(DispatchFn_381 && DispatchFn_381->Factory && DispatchFn_381->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_381_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_381_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_381_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_381_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_381_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_381;
		MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Literals::INV_TwoBoneLimb_Get_Module_Metadata_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_381_Prop, nullptr));
		MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_381_Prop, nullptr));
		MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_GetModuleMetadata_004_Default_381_Prop, nullptr));
		MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Module_Metadata_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_381_Prop, nullptr));
		MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_Get_Module_Metadata_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_381_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_381;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_381(ExtendedExecuteContext.Factory, DispatchFn_381->Factory);
		(*DispatchFn_381->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_381, Predicates_381);
	}
	URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.INV_TwoBoneLimb_Get_Module_Metadata_Value), Work.INV_TwoBoneLimb_SetAnimationChannel_Control);
	FRigUnit_SetBoolAnimationChannel::StaticExecute(ExecuteContext, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_SetAnimationChannel_Control, Literals::INV_TwoBoneLimb_SetAnimationChannel_Channel, Literals::Parent_Set_Transform_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_SetAnimationChannel_CachedChannelKey), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.INV_TwoBoneLimb_SetAnimationChannel_CachedChannelHash));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_Items);
	Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	while(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
		static const FName DispatchName_387(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_387 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_387);
		if (!ensureMsgf(DispatchFn_387 && DispatchFn_387->Factory && DispatchFn_387->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_387_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_387_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_387_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_387_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_387_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_387_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_387;
		MemoryHandles_387.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_Items), Invoke_RigVMDispatch_ArrayIterator_001_Array_387_Prop, nullptr));
		MemoryHandles_387.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_387_Prop, nullptr));
		MemoryHandles_387.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_387_Prop, nullptr));
		MemoryHandles_387.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_387_Prop, nullptr));
		MemoryHandles_387.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_387_Prop, nullptr));
		MemoryHandles_387.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_387_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_387;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_387(ExtendedExecuteContext.Factory, DispatchFn_387->Factory);
		(*DispatchFn_387->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_387, Predicates_387);
	}
	if(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0044_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Items);
	Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
	while(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
		static const FName DispatchName_405(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_405 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_405);
		if (!ensureMsgf(DispatchFn_405 && DispatchFn_405->Factory && DispatchFn_405->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_405_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_405_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_405_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_405_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_405_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_405_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_405;
		MemoryHandles_405.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Items), Invoke_RigVMDispatch_ArrayIterator_001_Array_405_Prop, nullptr));
		MemoryHandles_405.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_405_Prop, nullptr));
		MemoryHandles_405.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_405_Prop, nullptr));
		MemoryHandles_405.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_405_Prop, nullptr));
		MemoryHandles_405.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_405_Prop, nullptr));
		MemoryHandles_405.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_405_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_405;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_405(ExtendedExecuteContext.Factory, DispatchFn_405->Factory);
		(*DispatchFn_405->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_405, Predicates_405);
	}
	if(Work.INV_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0049_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Items);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_414(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_414 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_414);
		if (!ensureMsgf(DispatchFn_414 && DispatchFn_414->Factory && DispatchFn_414->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_414_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_414_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_414_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_414;
		MemoryHandles_414.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_414_Prop, nullptr));
		MemoryHandles_414.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_414_Prop, nullptr));
		MemoryHandles_414.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_At_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_414_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_414;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_414(ExtendedExecuteContext.Factory, DispatchFn_414->Factory);
		(*DispatchFn_414->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_414, Predicates_414);
	}
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_ResolveConnector_Connector, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_ResolveConnector_Result, Work.INV_TwoBoneLimb_ResolveConnector_bIsConnected);
	FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_At_Element, Work.INV_TwoBoneLimb_ResolveConnector_Result, Work.Parent_ab59ad2c_487d523a_Work_416);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_417(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_417 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_417);
		if (!ensureMsgf(DispatchFn_417 && DispatchFn_417->Factory && DispatchFn_417->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_417_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_417_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_417_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_417;
		MemoryHandles_417.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_417_Prop, nullptr));
		MemoryHandles_417.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_417_Prop, nullptr));
		MemoryHandles_417.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_At_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_417_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_417;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_417(ExtendedExecuteContext.Factory, DispatchFn_417->Factory);
		(*DispatchFn_417->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_417, Predicates_417);
	}
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_ResolveConnector_1_Connector, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_ResolveConnector_1_Result, Work.INV_TwoBoneLimb_ResolveConnector_1_bIsConnected);
	FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_At_1_Element, Work.INV_TwoBoneLimb_ResolveConnector_1_Result, Work.Parent_ab59ad2c_487d523a_Work_419);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_420(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_420 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_420);
		if (!ensureMsgf(DispatchFn_420 && DispatchFn_420->Factory && DispatchFn_420->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_420_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_420_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_420_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_420;
		MemoryHandles_420.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_420_Prop, nullptr));
		MemoryHandles_420.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_420_Prop, nullptr));
		MemoryHandles_420.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_At_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_420_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_420;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_420(ExtendedExecuteContext.Factory, DispatchFn_420->Factory);
		(*DispatchFn_420->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_420, Predicates_420);
	}
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_ResolveConnector_2_Connector, Literals::Parent_Set_Transform_bInitial, Work.INV_TwoBoneLimb_ResolveConnector_2_Result, Work.INV_TwoBoneLimb_ResolveConnector_2_bIsConnected);
	FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.INV_TwoBoneLimb_At_2_Element, Work.INV_TwoBoneLimb_ResolveConnector_2_Result, Work.Parent_ab59ad2c_487d523a_Work_422);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_2_3_Items);
	Work.INV_TwoBoneLimb_For_Each_BlockToRun = NAME_None;
	while(Work.INV_TwoBoneLimb_For_Each_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
		static const FName DispatchName_425(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_425 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_425);
		if (!ensureMsgf(DispatchFn_425 && DispatchFn_425->Factory && DispatchFn_425->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_425_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_425_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_425_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_425_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_425_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_425_Prop = FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_INV_TwoBoneLimb_615bd560_3daed3dd_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_425;
		MemoryHandles_425.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_FindItemsWithMetadataTag_2_3_Items), Invoke_RigVMDispatch_ArrayIterator_001_Array_425_Prop, nullptr));
		MemoryHandles_425.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_For_Each_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_425_Prop, nullptr));
		MemoryHandles_425.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_For_Each_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_425_Prop, nullptr));
		MemoryHandles_425.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_For_Each_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_425_Prop, nullptr));
		MemoryHandles_425.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_For_Each_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_425_Prop, nullptr));
		MemoryHandles_425.Add(FRigVMMemoryHandle((uint8*)&(Work.INV_TwoBoneLimb_For_Each_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_425_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_425;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_425(ExtendedExecuteContext.Factory, DispatchFn_425->Factory);
		(*DispatchFn_425->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_425, Predicates_425);
	}
	if(Work.INV_TwoBoneLimb_For_Each_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0051_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	// Jump Forward: Nothing to do here
}

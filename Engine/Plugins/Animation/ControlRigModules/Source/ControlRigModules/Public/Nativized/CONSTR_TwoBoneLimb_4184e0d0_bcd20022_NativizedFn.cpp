// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "CONSTR_TwoBoneLimb_4184e0d0_bcd20022_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONSTR_TwoBoneLimb_4184e0d0_bcd20022_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for CONSTR_TwoBoneLimb_4184e0d0_bcd20022. Safe to call multiple times.
void CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Literals::InitializeLiterals()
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

// Initializes work memory defaults for CONSTR_TwoBoneLimb_4184e0d0_bcd20022. Safe to call multiple times.
void FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD = false;
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283 = FLinearColor(0.000000f,0.023085f,0.411458f,1.000000f);
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7 = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.CenterColor_9_451815E74D067531F58F1481A1F1093A = FLinearColor(1.000000f,1.000000f,0.000000f,1.000000f);
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA = 1.000000;
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.Prefix_20_9FB234E04294BF8728C826BB7A5A144F = TEXT("");
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.ControlSuffix_38_22656303422ECA15BCBD2B9A8541606C = TEXT("_ctrl");
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4 = TEXT("_l");
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175 = TEXT("_r");
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.CharacterFacingDownAxis_27_BF33E8B6479558C5C061D1B8F7EE63F5 = FVector(0.000000,1.000000,0.000000);
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4 = FVector(1.000000,0.000000,0.000000);
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4 = FVector(1.000000,0.000000,0.000000);
	LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D = FVector(0.000000,0.000000,1.000000);
	CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedChild.SetNum(1);
	CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedParent.SetNum(1);
	CONSTR_TwoBoneLimb_GetTransform_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_ResolveConnector_7_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_7_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_HierarchyGetParent_1_Parent.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_HierarchyGetParent_1_Parent.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Control.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Control.Name = TEXT("");
	CONSTR_TwoBoneLimb_At_2_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_At_2_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Secondary.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Secondary.Name = TEXT("");
	CONSTR_TwoBoneLimb_SetMetadataTag_5_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Item.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Item.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element.Name = TEXT("");
	LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl.Type = ERigElementType::None;
	LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl.Name = TEXT("");
	CONSTR_TwoBoneLimb_SetMetadataTag_2_1_1_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_HierarchyGetParent_CachedChild.SetNum(1);
	CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedChild.SetNum(1);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_HierarchyGetParent_2_Parent.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_HierarchyGetParent_2_Parent.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Bottom_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Bottom_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Secondary.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Secondary.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control.Name = TEXT("");
	CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms__IO.SetNum(1);
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Item.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Item.Name = TEXT("");
	LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori.Type = ERigElementType::Bone;
	LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori.Name = TEXT("");
	LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl.Type = ERigElementType::Bone;
	LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl.Name = TEXT("");
	CONSTR_TwoBoneLimb_GetTransform_1_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_ResolveConnector_4_1_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_4_1_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_SetMetadataTag_2_1_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_ResolveConnector_4_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_4_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_SetMetadataTag_2_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_HierarchyGetParent_CachedParent.SetNum(1);
	CONSTR_TwoBoneLimb_GetTransform_5_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_Item.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_Item.Name = TEXT("");
	CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedParent.SetNum(1);
	CONSTR_TwoBoneLimb_ResolveConnector_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary.Name = TEXT("");
	CONSTR_TwoBoneLimb_Add_Null_Below_Null.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_Add_Null_Below_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_SetMetadataTag_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_SetMetadataTag_1_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Bottom_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Bottom_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_HierarchyGetParent_Parent.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_HierarchyGetParent_Parent.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Position_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Bottom_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Bottom_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_Item.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_Item.Name = TEXT("");
	LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl.Type = ERigElementType::Bone;
	LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl.Name = TEXT("");
	CONSTR_TwoBoneLimb_ResolveConnector_1_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_1_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Item.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Item.Name = TEXT("");
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Item.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Item.Name = TEXT("");
	CONSTR_TwoBoneLimb_Set_Transform_2_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_GetTransform_3_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_ResolveConnector_2_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_2_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Bottom_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_Bottom_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_Add_Null_Below_1_Null.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_Add_Null_Below_1_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Secondary.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Secondary.Name = TEXT("");
	CONSTR_TwoBoneLimb_Set_Transform_1_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Null.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control.Name = TEXT("");
	CONSTR_TwoBoneLimb_For_Each_1_1_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_For_Each_1_1_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Result.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_False__IO.Type = ERigElementType::Control;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_False__IO.Name = TEXT("");
	CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedParent.SetNum(1);
	CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedChild.SetNum(1);
	CONSTR_TwoBoneLimb_HierarchyGetParent_5_Parent.Type = ERigElementType::Bone;
	CONSTR_TwoBoneLimb_HierarchyGetParent_5_Parent.Name = TEXT("");
	CONSTR_TwoBoneLimb_At_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_At_Element.Name = TEXT("");
	CONSTR_TwoBoneLimb_ResolveConnector_8_Result.Type = ERigElementType::Connector;
	CONSTR_TwoBoneLimb_ResolveConnector_8_Result.Name = TEXT("");
	CONSTR_TwoBoneLimb_For_Each_1_Element.Type = ERigElementType::None;
	CONSTR_TwoBoneLimb_For_Each_1_Element.Name = TEXT("");
	LocalVariable__CONSTR_TwoBoneLimb_Effector_Null.Type = ERigElementType::Bone;
	LocalVariable__CONSTR_TwoBoneLimb_Effector_Null.Name = TEXT("");
	CONSTR_TwoBoneLimb_Set_Transform_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_SetMetadataTag_3_CachedIndex.SetNum(1);
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True = NAME_None;
	CONSTR_TwoBoneLimb_Concat_Result = NAME_None;
	CONSTR_TwoBoneLimb_Format_Name_1_Result = NAME_None;
	CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	CONSTR_TwoBoneLimb_Format_Name_1_1_Result = NAME_None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_False = NAME_None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result = NAME_None;
	CONSTR_TwoBoneLimb_For_Each_1_BlockToRun = NAME_None;
	CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun = NAME_None;
	LocalVariable__CONSTR_TwoBoneLimb_name_prefix = NAME_None;
	LocalVariable__CONSTR_TwoBoneLimb_fk_ik_Switch = NAME_None;
	LocalVariable__CONSTR_TwoBoneLimb_Template_Bone_Chain_Name = TEXT("template");
	CONSTR_TwoBoneLimb_Format_Name_Result = NAME_None;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun = NAME_None;
	CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	CONSTR_TwoBoneLimb_Concat_2_A = NAME_None;
	CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	CONSTR_TwoBoneLimb_Concat_2_Result = NAME_None;
	CONSTR_TwoBoneLimb_Concat_3_Concat_3_A = NAME_None;
	CONSTR_TwoBoneLimb_Format_Name_2_Result = NAME_None;
	CONSTR_TwoBoneLimb_Concat_3_Concat_3_1_Result = NAME_None;
	CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun = NAME_None;
	CONSTR_TwoBoneLimb_Concat_3_Concat_3_Result = NAME_None;
	CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Global_Scale = 1.000000;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_1_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_Success = false;
	CONSTR_TwoBoneLimb_Set_Module_Metadata_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_6_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_5_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_2_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Success = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_Result = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_4_Result = false;
	CONSTR_TwoBoneLimb_ResolveConnector_8_bIsConnected = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Condition = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_5_Result = false;
	CONSTR_TwoBoneLimb_ResolveConnector_7_bIsConnected = false;
	CONSTR_TwoBoneLimb_ResolveConnector_4_2_bIsConnected = false;
	CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition = false;
	CONSTR_TwoBoneLimb_Is_Right_Side_v2_Right_Side = false;
	CONSTR_TwoBoneLimb_ResolveConnector_4_bIsConnected = false;
	CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_bIsConnected = false;
	CONSTR_TwoBoneLimb_ResolveConnector_4_1_bIsConnected = false;
	CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Found = false;
	LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side = false;
	CONSTR_TwoBoneLimb_ResolveConnector_bIsConnected = false;
	CONSTR_TwoBoneLimb_ResolveConnector_2_bIsConnected = false;
	CONSTR_TwoBoneLimb_ResolveConnector_1_bIsConnected = false;
	CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_Override = false;
	CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(302);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(23);
}

void FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ComputePoleVector_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_3_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_5_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Add_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Add_A);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Multiply_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Multiply_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Mirror_Axis);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_7_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_1_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_At_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_5_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_2_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Aim_Follow_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_2_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransformItemArray_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransformItemArray_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Position_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_2_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransformItemArray_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_5_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SpawnAnimationChannel_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetTransformItemArray_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Add_Null_Below_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Position_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Position_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransformItemArray_1_Transforms);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Item);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Set_Transform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_GetTransform_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Bones);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_Bottom_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Add_Null_Below_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_5_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Secondary);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Set_Transform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_False__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_HierarchyGetParent_5_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_2_3_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_8_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Effector_Null);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Set_Transform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_SetMetadataTag_3_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Concat_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Format_Name_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Format_Name_1_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_False);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_name_prefix);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_fk_ik_Switch);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Template_Bone_Chain_Name);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Format_Name_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Concat_2_A);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Concat_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Concat_3_Concat_3_A);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Format_Name_2_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Concat_3_Concat_3_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Concat_3_Concat_3_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_For_Each_1_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_1_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Set_Module_Metadata_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_6_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_5_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_2_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Success);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_4_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_8_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_5_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_7_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Is_Right_Side_v2_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_4_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_2_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_ResolveConnector_1_bIsConnected);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_Override);
	URigVMNativized::CollectObjectReference(OutDependencies, CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found);
	Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work_1014.GetUserDefinedDependencies(OutDependencies);
	Create_Bone_Chain_f5195166_52799948_Work_1033.GetUserDefinedDependencies(OutDependencies);
	Orient_Bones_38a0dbcb_d70e04fd_Work_1040.GetUserDefinedDependencies(OutDependencies);
	Create_Bone_Chain_f5195166_52799948_Work_1048.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1054.GetUserDefinedDependencies(OutDependencies);
	Add_Null_Below_e1ea8967_1ad505cf_Work_1058.GetUserDefinedDependencies(OutDependencies);
	Add_Null_Below_e1ea8967_1ad505cf_Work_1061.GetUserDefinedDependencies(OutDependencies);
	Format_Name_5ad5388a_eb64c81f_Work_1068.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1069.GetUserDefinedDependencies(OutDependencies);
	Offset_Initial_Transform_cb526a58_6df20973_Work_1083.GetUserDefinedDependencies(OutDependencies);
	Format_Name_5ad5388a_eb64c81f_Work_1085.GetUserDefinedDependencies(OutDependencies);
	ComputePoleVector_49e17481_9c615a06_Work_1111.GetUserDefinedDependencies(OutDependencies);
	Format_Name_5ad5388a_eb64c81f_Work_1112.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Position_c073e5b5_d7bcefe2_Work_1113.GetUserDefinedDependencies(OutDependencies);
	Offset_Initial_Transform_cb526a58_6df20973_Work_1117.GetUserDefinedDependencies(OutDependencies);
	Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1139.GetUserDefinedDependencies(OutDependencies);
	Set_Closest_Bone_60f35dc5_b3fa8be8_Work_1181.GetUserDefinedDependencies(OutDependencies);
	Scale_Module_Controls_08834c22_8d4cb142_Work_1186.GetUserDefinedDependencies(OutDependencies);
	Color_Module_Controls_d3c16e96_6ff05409_Work_1203.GetUserDefinedDependencies(OutDependencies);
	Format_Name_5ad5388a_eb64c81f_Work_1208.GetUserDefinedDependencies(OutDependencies);
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FQuat& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(const FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(*const_cast<FRigUnit_AimConstraint_WorldUp*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Target(FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(const FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(*const_cast<FRigUnit_AimConstraint_WorldUp*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimConstraint_WorldUp_Space(FRigUnit_AimConstraint_WorldUp& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0.Space;
	return Value_1;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.Prefix_20_9FB234E04294BF8728C826BB7A5A144F;
	return Value_1;
}

const FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175;
	return Value_1;
}

const FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FName& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FName& Value_1 = Value_0.LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4;
	return Value_1;
}

const FTransform& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FTransform__0(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__0(*const_cast<TArray<FTransform>*>(&Value_0));
}

FTransform& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FTransform__0(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[0];
	return Value_1;
}

const double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FLinearColor& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__0_Weight(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	float& Value_2 = Value_1.Weight;
	return Value_2;
}

const FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

float& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FConstraintParent__1_Weight(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	float& Value_2 = Value_1.Weight;
	return Value_2;
}

const FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4;
	return Value_1;
}

const FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D;
	return Value_1;
}

// /ControlRigModules/Modules58/Arm.Arm_C:CONSTR TwoBoneLimb
FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Execute()
{ 
	namespace Literals = CONSTR_TwoBoneLimb_4184e0d0_bcd20022_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0152_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0153_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0154_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0155_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0157_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0158_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0160_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0161_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0163_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0164_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0166_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0168_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0169_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0170_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0172_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0299_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0300_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0301_RunInstructions;
	RunBlock_0152_True = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightSideSuffix_24_BE663DAD44EDF30D2B2A25A7CA2C2175(Module_Settings), Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0153_False = [&]() -> ERigVMExecuteResult { 
		URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftSideSuffix_23_F8BB44E641ACB29C10E9F987EFD35CD4(Module_Settings), Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_False);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0154_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_2_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_2_CachedParent));
		FRigUnit_Format_Name_5ad5388a_eb64c81f::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Format_Name_1_1_Result, Work.LocalVariable__CONSTR_TwoBoneLimb_name_prefix, IK_Control_Basename, Current_Side_Name, Literals::CONSTR_TwoBoneLimb_Format_Name_1_1_suffix, Work.Format_Name_5ad5388a_eb64c81f_Work_1068);
		FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_2_Parent, Work.CONSTR_TwoBoneLimb_Format_Name_1_1_Result, Wrist_Control_Settings, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Control, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Null, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Secondary, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Bottom_Null, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1069);
		URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_2_Control, Work.LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0155_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0157_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_HierarchyAddAnimationChannelFloat::StaticExecute(ExecuteContext, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::FWD_TwoBoneLimb_If_1_False, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_OffsetFactor, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_LimitsEnabled, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Name, Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_2_Item);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0158_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0160_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_HierarchyAddAnimationChannelBool::StaticExecute(ExecuteContext, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Literals::INV_TwoBoneLimb_SetAnimationChannel_Channel, Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_Item);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0161_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0163_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_HierarchyAddAnimationChannelBool::StaticExecute(ExecuteContext, Literals::Parent_Set_Transform_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Name, Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_1_1_Item);
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0164_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0166_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		// {"BlockIndex":168,"LazyValueName":"True_1133_1","NativeType":"FRigElementKey","Operand":{"Direction":"Input","NativeType":"FRigElementKey","Property":984,"Type":"Work"}}
		static const FProperty* Lazy_True_1133_1_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties, True_1133_1));
		TRigVMNativizedLazyValue<FRigElementKey> Lazy_True_1133_1(Work.CONSTR_TwoBoneLimb_ResolveConnector_8_Result, Lazy_True_1133_1_Property, 168, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0168_True();
		});
		// {"BlockIndex":169,"LazyValueName":"False_1133_2","NativeType":"FRigElementKey","Operand":{"Direction":"Input","NativeType":"FRigElementKey","Property":993,"Type":"Work"}}
		static const FProperty* Lazy_False_1133_2_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties, False_1133_2));
		TRigVMNativizedLazyValue<FRigElementKey> Lazy_False_1133_2(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_False__IO, Lazy_False_1133_2_Property, 169, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0169_False();
		});
		ExtendedExecuteContext.BeginLoopSlice(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Count, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index);
		{ // Dispatch: Invoke_RigVMDispatch_CoreEquals_026
			static const FName DispatchName_1123(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
			const FRigVMFunction* DispatchFn_1123 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1123);
			if (!ensureMsgf(DispatchFn_1123 && DispatchFn_1123->Factory && DispatchFn_1123->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_026_A_1123_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_A));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_026_B_1123_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_B));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_026_Result_1123_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1123;
			MemoryHandles_1123.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index), Invoke_RigVMDispatch_CoreEquals_026_A_1123_Prop, nullptr));
			MemoryHandles_1123.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_CoreEquals_026_B_1123_Prop, nullptr));
			MemoryHandles_1123.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_5_Result), Invoke_RigVMDispatch_CoreEquals_026_Result_1123_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_1123;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1123(ExtendedExecuteContext.Factory, DispatchFn_1123->Factory);
			(*DispatchFn_1123->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1123, Predicates_1123);
		}
		URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_5_Result, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_014
			static const FName DispatchName_1133(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FRigElementKey,False:FRigElementKey,Result:FRigElementKey"));
			const FRigVMFunction* DispatchFn_1133 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1133);
			if (!ensureMsgf(DispatchFn_1133 && DispatchFn_1133->Factory && DispatchFn_1133->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FRigElementKey,False:FRigElementKey,Result:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_014_Condition_1133_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_014_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_014_Result_1133_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_014_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1133;
			MemoryHandles_1133.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Condition), Invoke_RigVMDispatch_If_014_Condition_1133_Prop, nullptr));
			MemoryHandles_1133.Add(Lazy_True_1133_1.GetMemoryHandle());
			MemoryHandles_1133.Add(Lazy_False_1133_2.GetMemoryHandle());
			MemoryHandles_1133.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Result), Invoke_RigVMDispatch_If_014_Result_1133_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_1133;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1133(ExtendedExecuteContext.Factory, DispatchFn_1133->Factory);
			(*DispatchFn_1133->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1133, Predicates_1133);
		}
		if (const ERigVMExecuteResult BlockResult = RunBlock_0301_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_TwoBoneLimb_At_Element), Work.CONSTR_TwoBoneLimb_Concat_2_A);
		FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Concat_2_A, Literals::CONSTR_TwoBoneLimb_Concat_3_Concat_3_B, Work.CONSTR_TwoBoneLimb_Concat_2_Result);
		{ // Dispatch: Invoke_RigVMDispatch_CoreEquals_026
			static const FName DispatchName_1137(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
			const FRigVMFunction* DispatchFn_1137 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1137);
			if (!ensureMsgf(DispatchFn_1137 && DispatchFn_1137->Factory && DispatchFn_1137->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_026_A_1137_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_A));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_026_B_1137_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_B));
			static const FProperty* Invoke_RigVMDispatch_CoreEquals_026_Result_1137_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_026_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1137;
			MemoryHandles_1137.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index), Invoke_RigVMDispatch_CoreEquals_026_A_1137_Prop, nullptr));
			MemoryHandles_1137.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_CoreEquals_026_B_1137_Prop, nullptr));
			MemoryHandles_1137.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_4_Result), Invoke_RigVMDispatch_CoreEquals_026_Result_1137_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_1137;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1137(ExtendedExecuteContext.Factory, DispatchFn_1137->Factory);
			(*DispatchFn_1137->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1137, Predicates_1137);
		}
		{ // Dispatch: Invoke_RigVMDispatch_If_017
			static const FName DispatchName_1138(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:bool,False:bool,Result:bool"));
			const FRigVMFunction* DispatchFn_1138 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1138);
			if (!ensureMsgf(DispatchFn_1138 && DispatchFn_1138->Factory && DispatchFn_1138->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:bool,False:bool,Result:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_017_True_1138_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_017_True));
			static const FProperty* Invoke_RigVMDispatch_If_017_False_1138_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_017_False));
			static const FProperty* Invoke_RigVMDispatch_If_017_Condition_1138_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_017_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_017_Result_1138_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_017_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1138;
			MemoryHandles_1138.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_CoreEquals_4_Result), Invoke_RigVMDispatch_If_017_Condition_1138_Prop, nullptr));
			{
				TRigVMNativizedLazyValue<bool> LazyArg_1138_1(Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Invoke_RigVMDispatch_If_017_True_1138_Property);
				MemoryHandles_1138.Add(LazyArg_1138_1.GetMemoryHandle());
			}
			{
				TRigVMNativizedLazyValue<bool> LazyArg_1138_2(Literals::Parent_Set_Transform_bInitial, Invoke_RigVMDispatch_If_017_False_1138_Property);
				MemoryHandles_1138.Add(LazyArg_1138_2.GetMemoryHandle());
			}
			MemoryHandles_1138.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_Result), Invoke_RigVMDispatch_If_017_Result_1138_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_1138;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1138(ExtendedExecuteContext.Factory, DispatchFn_1138->Factory);
			(*DispatchFn_1138->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1138, Predicates_1138);
		}
		FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Element, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_Result, Work.CONSTR_TwoBoneLimb_Concat_2_Result, FK_Control_Settings, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_Result, Literals::Parent_Set_Transform_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Null, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Secondary, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Bottom_Null, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix, Literals::Create_Bone_Chain_Concat_1_Concat_3_B, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1139);
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransform_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_GetTransform_CachedIndex));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransform_Transform, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_Set_Transform_CachedIndex));
		FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_3_CachedIndex));
		{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_033
			static const FName DispatchName_1143(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
			const FRigVMFunction* DispatchFn_1143 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1143);
			if (!ensureMsgf(DispatchFn_1143 && DispatchFn_1143->Factory && DispatchFn_1143->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Name_1143_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1143_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Value_1143_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
			static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Success_1143_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1143;
			MemoryHandles_1143.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name), Invoke_RigDispatch_SetModuleMetadata_033_Name_1143_Prop, nullptr));
			MemoryHandles_1143.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1143_Prop, nullptr));
			MemoryHandles_1143.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_1_Control), Invoke_RigDispatch_SetModuleMetadata_033_Value_1143_Prop, nullptr));
			MemoryHandles_1143.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Success), Invoke_RigDispatch_SetModuleMetadata_033_Success_1143_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_1143;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1143(ExtendedExecuteContext.Factory, DispatchFn_1143->Factory);
			(*DispatchFn_1143->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1143, Predicates_1143);
		}
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0168_True = [&]() -> ERigVMExecuteResult { 
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Parent_Control_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_8_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_8_bIsConnected);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0169_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0301_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_At_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_5_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_5_CachedParent));
		URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_TwoBoneLimb_HierarchyGetParent_5_Parent), Work.CONSTR_TwoBoneLimb_Concat_3_Concat_3_A);
		FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Concat_3_Concat_3_A, Literals::CONSTR_TwoBoneLimb_Concat_3_Concat_3_B, Work.CONSTR_TwoBoneLimb_Concat_3_Concat_3_Result);
		FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Concat_3_Concat_3_Result, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix, Work.CONSTR_TwoBoneLimb_Concat_3_Concat_3_1_Result);
		URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Concat_3_Concat_3_1_Result, Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_2_False__IO));
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0170_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.CONSTR_TwoBoneLimb_For_Each_1_1_Count, Work.CONSTR_TwoBoneLimb_For_Each_1_1_Index);
		FRigUnit_AddParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Work.CONSTR_TwoBoneLimb_For_Each_1_1_Element, Literals::Add_Null_Above_Replace_New);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0172_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.CONSTR_TwoBoneLimb_For_Each_1_Count, Work.CONSTR_TwoBoneLimb_For_Each_1_Index);
		FRigUnit_AddParent::StaticExecute(ExecuteContext, Work.LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl, Work.CONSTR_TwoBoneLimb_For_Each_1_Element, Literals::Add_Null_Above_Replace_New);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0299_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[299].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, End_Bone_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_1_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_1_bIsConnected);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0300_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[300].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, End_Bone_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_2_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_2_bIsConnected);
		FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Parent_Control_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_bIsConnected);
		FRigUnit_Format_Name_5ad5388a_eb64c81f::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Format_Name_1_Result, Work.LocalVariable__CONSTR_TwoBoneLimb_name_prefix, IK_Control_Basename, Current_Side_Name, Literals::Add_Null_Above_Replace_New, Work.Format_Name_5ad5388a_eb64c81f_Work_1208);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0301_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[301].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_1_Items);
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
			static const FName DispatchName_1210(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_1210 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1210);
			if (!ensureMsgf(DispatchFn_1210 && DispatchFn_1210->Factory && DispatchFn_1210->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1210_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1210_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1210_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1210;
			MemoryHandles_1210.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_1_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1210_Prop, nullptr));
			MemoryHandles_1210.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1210_Prop, nullptr));
			MemoryHandles_1210.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_At_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1210_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_1210;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1210(ExtendedExecuteContext.Factory, DispatchFn_1210->Factory);
			(*DispatchFn_1210->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1210, Predicates_1210);
		}
		return ERigVMExecuteResult::Succeeded;
	};
	// {"BlockIndex":152,"LazyValueName":"True_1020_1","NativeType":"FName","Operand":{"Direction":"Input","NativeType":"FName","Property":900,"Type":"Work"}}
	static const FProperty* Lazy_True_1020_1_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties, True_1020_1));
	TRigVMNativizedLazyValue<FName> Lazy_True_1020_1(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_True, Lazy_True_1020_1_Property, 152, [&]() -> ERigVMExecuteResult
	{
		return RunBlock_0152_True();
	});
	// {"BlockIndex":153,"LazyValueName":"False_1020_2","NativeType":"FName","Operand":{"Direction":"Input","NativeType":"FName","Property":901,"Type":"Work"}}
	static const FProperty* Lazy_False_1020_2_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_LazyProperties, False_1020_2));
	TRigVMNativizedLazyValue<FName> Lazy_False_1020_2(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_False, Lazy_False_1020_2_Property, 153, [&]() -> ERigVMExecuteResult
	{
		return RunBlock_0153_False();
	});
	URigVMNativized::Copy(Literals::Create_Bone_Chain_Concat_1_Concat_3_B, Current_Side_Name);
	URigVMNativized::Copy(Literals::LocalVariableDefault__CONSTR_TwoBoneLimb_Module_Settings_Constr, Work.LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr);
	URigVMNativized::Copy(Literals::Create_Bone_Chain_Concat_1_Concat_3_B, Work.LocalVariable__CONSTR_TwoBoneLimb_name_prefix);
	URigVMNativized::Copy(Literals::LocalVariableDefault__CONSTR_TwoBoneLimb_Aligned_Ctrl, Work.LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__CONSTR_TwoBoneLimb_Effector_Null);
	URigVMNativized::Copy(Literals::Add_Null_Above_Replace_New, Work.LocalVariable__CONSTR_TwoBoneLimb_fk_ik_Switch);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Effector_Ori, Work.LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl);
	URigVMNativized::Copy(Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale, Work.LocalVariable__CONSTR_TwoBoneLimb_Mirror_Axis);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones, Template_Bones);
	URigVMNativized::Copy(Literals::LocalVariableDefault__FWD_TwoBoneLimb_Aim_Follow_Bones, Work.LocalVariable__CONSTR_TwoBoneLimb_Aim_Follow_Bones);
	URigVMNativized::Copy(Literals::Create_Bone_Chain_Concat_1_Concat_3_B, Work.LocalVariable__CONSTR_TwoBoneLimb_Template_Bone_Chain_Name);
	URigVMNativized::Copy(Literals::IKTwoBone_ProjectTransformToNewParent_bNewParentInitial, Work.LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_003
		static const FName DispatchName_1001(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FVector,Value:FVector,Found:bool"));
		const FRigVMFunction* DispatchFn_1001 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1001);
		if (!ensureMsgf(DispatchFn_1001 && DispatchFn_1001->Factory && DispatchFn_1001->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:FVector,Value:FVector,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Name_1001_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_NameSpace_1001_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Default_1001_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Value_1001_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_003_Found_1001_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_003_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_1001;
		MemoryHandles_1001.Add(FRigVMMemoryHandle((uint8*)&(Literals::Get_Side_Metadata_Get_Module_Metadata_4_Name), Invoke_RigDispatch_GetModuleMetadata_003_Name_1001_Prop, nullptr));
		MemoryHandles_1001.Add(FRigVMMemoryHandle((uint8*)&(Literals::Get_Side_Metadata_Get_Module_Metadata_4_NameSpace), Invoke_RigDispatch_GetModuleMetadata_003_NameSpace_1001_Prop, nullptr));
		MemoryHandles_1001.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale), Invoke_RigDispatch_GetModuleMetadata_003_Default_1001_Prop, nullptr));
		MemoryHandles_1001.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Value), Invoke_RigDispatch_GetModuleMetadata_003_Value_1001_Prop, nullptr));
		MemoryHandles_1001.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Found), Invoke_RigDispatch_GetModuleMetadata_003_Found_1001_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1001;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1001(ExtendedExecuteContext.Factory, DispatchFn_1001->Factory);
		(*DispatchFn_1001->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1001, Predicates_1001);
	}
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Get_Module_Metadata_1_Value, Work.LocalVariable__CONSTR_TwoBoneLimb_Mirror_Axis);
	URigVMNativized::Copy(Literals::LocalVariable__FunctionLibrary___CONSTR_TwoBoneLimb_VariableNode_34_Value, Work.LocalVariable__CONSTR_TwoBoneLimb_Template_Bone_Chain_Name);
	URigVMNativized::Copy(Module_Settings, Work.LocalVariable__CONSTR_TwoBoneLimb_Module_Settings_Constr);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_Prefix_20_9FB234E04294BF8728C826BB7A5A144F(Module_Settings), Work.LocalVariable__CONSTR_TwoBoneLimb_name_prefix);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, End_Bone_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_1_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_1_bIsConnected);
	FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_1_Result, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_2_1_CachedIndex));
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Middle_Bone_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_bIsConnected);
	FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_1_1_Result, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_2_1_1_CachedIndex));
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Start_Bone_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_bIsConnected);
	FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_Result, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_2_CachedIndex));
	if (RunBlock_0299_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_Is_Right_Side_v2_0e9c63e3_ce5c9b65::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_1_Result, Work.CONSTR_TwoBoneLimb_Is_Right_Side_v2_Right_Side, Work.LocalVariable__CONSTR_TwoBoneLimb_Mirror_Axis, Work.Is_Right_Side_v2_0e9c63e3_ce5c9b65_Work_1014);
	if (RunBlock_0299_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Is_Right_Side_v2_Right_Side, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition);
	// Jump Forward: Nothing to do here
	{ // Dispatch: Invoke_RigVMDispatch_If_015
		static const FName DispatchName_1020(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FName,False:FName,Result:FName"));
		const FRigVMFunction* DispatchFn_1020 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1020);
		if (!ensureMsgf(DispatchFn_1020 && DispatchFn_1020->Factory && DispatchFn_1020->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FName,False:FName,Result:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_If_015_Condition_1020_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_015_Condition));
		static const FProperty* Invoke_RigVMDispatch_If_015_Result_1020_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_015_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1020;
		MemoryHandles_1020.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Condition), Invoke_RigVMDispatch_If_015_Condition_1020_Prop, nullptr));
		MemoryHandles_1020.Add(Lazy_True_1020_1.GetMemoryHandle());
		MemoryHandles_1020.Add(Lazy_False_1020_2.GetMemoryHandle());
		MemoryHandles_1020.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result), Invoke_RigVMDispatch_If_015_Result_1020_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1020;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1020(ExtendedExecuteContext.Factory, DispatchFn_1020->Factory);
		(*DispatchFn_1020->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1020, Predicates_1020);
	}
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_If_1_Result, Current_Side_Name);
	if (RunBlock_0299_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Is_Right_Side_v2_Right_Side, Work.LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_NameConcat::StaticExecute(ExecuteContext, Basename, Current_Side_Name, Work.CONSTR_TwoBoneLimb_Concat_Result);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_2_Items);
	FRigUnit_GetTransformItemArray::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_2_Items, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::Parent_Set_Transform_bInitial, Work.CONSTR_TwoBoneLimb_GetTransformItemArray_Transforms, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_GetTransformItemArray_CachedIndex));
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_1028(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_1028 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1028);
		if (!ensureMsgf(DispatchFn_1028 && DispatchFn_1028->Factory && DispatchFn_1028->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1028_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1028_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1028_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1028;
		MemoryHandles_1028.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_2_2_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1028_Prop, nullptr));
		MemoryHandles_1028.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1028_Prop, nullptr));
		MemoryHandles_1028.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1028_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1028;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1028(ExtendedExecuteContext.Factory, DispatchFn_1028->Factory);
		(*DispatchFn_1028->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1028, Predicates_1028);
	}
	FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_Element, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_CachedParent));
	{ // Dispatch: Invoke_RigVMDispatch_If_012
		static const FName DispatchName_1030(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector"));
		const FRigVMFunction* DispatchFn_1030 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1030);
		if (!ensureMsgf(DispatchFn_1030 && DispatchFn_1030->Factory && DispatchFn_1030->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_If_012_True_1030_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_012_True));
		static const FProperty* Invoke_RigVMDispatch_If_012_False_1030_Property = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_012_False));
		static const FProperty* Invoke_RigVMDispatch_If_012_Condition_1030_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_012_Condition));
		static const FProperty* Invoke_RigVMDispatch_If_012_Result_1030_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_If_012_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1030;
		MemoryHandles_1030.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side), Invoke_RigVMDispatch_If_012_Condition_1030_Prop, nullptr));
		{
			TRigVMNativizedLazyValue<FVector> LazyArg_1030_1(Literals::CONSTR_TwoBoneLimb_If_True, Invoke_RigVMDispatch_If_012_True_1030_Property);
			MemoryHandles_1030.Add(LazyArg_1030_1.GetMemoryHandle());
		}
		{
			TRigVMNativizedLazyValue<FVector> LazyArg_1030_2(Literals::CONSTR_TwoBoneLimb_If_False, Invoke_RigVMDispatch_If_012_False_1030_Property);
			MemoryHandles_1030.Add(LazyArg_1030_2.GetMemoryHandle());
		}
		MemoryHandles_1030.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_If_Result), Invoke_RigVMDispatch_If_012_Result_1030_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1030;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1030(ExtendedExecuteContext.Factory, DispatchFn_1030->Factory);
		(*DispatchFn_1030->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1030, Predicates_1030);
	}
	FRigVMFunction_MathVectorMul::StaticExecute(ExecuteContext, Primary_Axis, Work.CONSTR_TwoBoneLimb_If_Result, Work.CONSTR_TwoBoneLimb_Multiply_Result);
	FRigVMFunction_MathVectorMul::StaticExecute(ExecuteContext, Secondary_Axis, Work.CONSTR_TwoBoneLimb_If_Result, Work.CONSTR_TwoBoneLimb_Multiply_1_Result);
	FRigUnit_Create_Bone_Chain_f5195166_52799948::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Concat_Result, Work.LocalVariable__CONSTR_TwoBoneLimb_Template_Bone_Chain_Name, Work.CONSTR_TwoBoneLimb_GetTransformItemArray_Transforms, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_Parent, Literals::Parent_Set_Transform_bInitial, Literals::ComputePoleVector_MathVectorScale_3_Factor, Literals::Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale, Work.CONSTR_TwoBoneLimb_Multiply_Result, Work.CONSTR_TwoBoneLimb_Multiply_1_Result, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones, Literals::IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Create_Bone_Chain_f5195166_52799948_Work_1033);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayClone_4590
		static const FName DispatchName_1034(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>"));
		const FRigVMFunction* DispatchFn_1034 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1034);
		if (!ensureMsgf(DispatchFn_1034 && DispatchFn_1034->Factory && DispatchFn_1034->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Array_1034_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Clone_1034_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Clone));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_1034;
		MemoryHandles_1034.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones), Invoke_RigVMDispatch_ArrayClone_4590_Array_1034_Prop, nullptr));
		MemoryHandles_1034.Add(FRigVMMemoryHandle((uint8*)&(Template_Bones), Invoke_RigVMDispatch_ArrayClone_4590_Clone_1034_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1034;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1034(ExtendedExecuteContext.Factory, DispatchFn_1034->Factory);
		(*DispatchFn_1034->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1034, Predicates_1034);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_1035(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_1035 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1035);
		if (!ensureMsgf(DispatchFn_1035 && DispatchFn_1035->Factory && DispatchFn_1035->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1035_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1035_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1035_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1035;
		MemoryHandles_1035.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1035_Prop, nullptr));
		MemoryHandles_1035.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1035_Prop, nullptr));
		MemoryHandles_1035.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_At_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1035_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1035;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1035(ExtendedExecuteContext.Factory, DispatchFn_1035->Factory);
		(*DispatchFn_1035->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1035, Predicates_1035);
	}
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_At_2_Element, Offset_Elbow_Bone_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransform_5_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_GetTransform_5_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.CONSTR_TwoBoneLimb_GetTransform_5_Transform), Work.CONSTR_TwoBoneLimb_Add_A);
	FRigVMFunction_MathVectorAdd::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Add_A, Offset_Elbow_Bone, Work.CONSTR_TwoBoneLimb_Add_Result);
	FRigUnit_SetTranslation::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_At_2_Element, Offset_Elbow_Bone_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_Add_Result, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::Parent_Set_Transform_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_Set_Transform_2_CachedIndex));
	FRigUnit_Orient_Bones_38a0dbcb_d70e04fd::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones, Work.CONSTR_TwoBoneLimb_Multiply_Result, Work.CONSTR_TwoBoneLimb_Multiply_1_Result, Literals::Parent_Set_Transform_bInitial, Literals::IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind, Work.Orient_Bones_38a0dbcb_d70e04fd_Work_1040);
	FRigUnit_GetTransformItemArray::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransformItemArray_1_Transforms, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_GetTransformItemArray_1_CachedIndex));
	FRigUnit_SetTransformItemArray::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_Bones, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransformItemArray_1_Transforms, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetTransformItemArray_CachedIndex));
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Start_Bone_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_2_bIsConnected);
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransform_3_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_GetTransform_3_CachedIndex));
	URigVMNativized::Copy(Literals::CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms__IO);
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_GetTransform_3_Transform, Resolve_PropertyPath_TArray_FTransform__0(Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms__IO));
	FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_4_2_Result, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_1_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_1_CachedParent));
	FRigUnit_Create_Bone_Chain_f5195166_52799948::StaticExecute(ExecuteContext, Basename, Literals::CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Optional_Suffix, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Transforms__IO, Work.CONSTR_TwoBoneLimb_HierarchyGetParent_1_Parent, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::ComputePoleVector_MathVectorScale_3_Factor, Literals::Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale, Primary_Axis, Secondary_Axis, Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Bones, Literals::IKTwoBone_TwoBoneIKSimplePerItem_PoleVectorKind, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Create_Bone_Chain_f5195166_52799948_Work_1048);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayClone_4590
		static const FName DispatchName_1049(TEXT("DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>"));
		const FRigVMFunction* DispatchFn_1049 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1049);
		if (!ensureMsgf(DispatchFn_1049 && DispatchFn_1049->Factory && DispatchFn_1049->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayClone::Array:TArray<bool>,Clone:TArray<bool>' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Array_1049_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayClone_4590_Clone_1049_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayClone_4590_Clone));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_1049;
		MemoryHandles_1049.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Create_Bone_Chain_1_Bones), Invoke_RigVMDispatch_ArrayClone_4590_Array_1049_Prop, nullptr));
		MemoryHandles_1049.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Aim_Follow_Bones), Invoke_RigVMDispatch_ArrayClone_4590_Clone_1049_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1049;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1049(ExtendedExecuteContext.Factory, DispatchFn_1049->Factory);
		(*DispatchFn_1049->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1049, Predicates_1049);
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_Control_Stack_at_Item_9ba18fc2_dee584a8::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ResolveConnector_2_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_Result, Work.CONSTR_TwoBoneLimb_Format_Name_1_Result, IK_Control_Settings, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Bottom_Null, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Orient_to_World, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Control_Stack_at_Item_9ba18fc2_dee584a8_Work_1054);
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl);
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_Add_Null_Below_e1ea8967_1ad505cf::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Literals::CONSTR_TwoBoneLimb_Add_Null_Below_New_Suffix, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix, Work.CONSTR_TwoBoneLimb_Add_Null_Below_Null, Literals::Parent_Set_Transform_bInitial, Literals::IKTwoBone_DebugLineItemSpace_WorldOffset, Work.Add_Null_Below_e1ea8967_1ad505cf_Work_1058);
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Add_Null_Below_Null, Work.LocalVariable__CONSTR_TwoBoneLimb_Effector_Null);
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_Add_Null_Below_e1ea8967_1ad505cf::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Literals::CONSTR_TwoBoneLimb_Add_Null_Below_1_New_Suffix, Literals::CONSTR_TwoBoneLimb_Add_Null_Below_1_New_Suffix, Work.CONSTR_TwoBoneLimb_Add_Null_Below_1_Null, Literals::Parent_Set_Transform_bInitial, Literals::IKTwoBone_DebugLineItemSpace_WorldOffset, Work.Add_Null_Below_e1ea8967_1ad505cf_Work_1061);
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Add_Null_Below_1_Null, Work.LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori);
	Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Enable_Keep_Aligned, Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0154_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0155_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_SetDefaultParent::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Add_Null_Below_1_Null, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null);
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Literals::CONSTR_TwoBoneLimb_SetMetadataTag_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_CachedIndex));
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransform_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_GetTransform_1_CachedIndex));
	FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Literals::IKTwoBone_RigUnit_GetTransform_14_1_1_1_Space, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_GetTransform_1_Transform, Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_Set_Transform_1_CachedIndex));
	if (RunBlock_0300_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigUnit_Offset_Initial_Transform_cb526a58_6df20973::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control, Offset_IK_Ctrl_Transform, Literals::FWD_TwoBoneLimb_GetTransform_1_1_Space, Work.Offset_Initial_Transform_cb526a58_6df20973_Work_1083);
	FRigUnit_ResolveConnector::StaticExecute(ExecuteContext, Settings_Control_Connector, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ResolveConnector_7_Result, Work.CONSTR_TwoBoneLimb_ResolveConnector_7_bIsConnected);
	FRigUnit_Format_Name_5ad5388a_eb64c81f::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Format_Name_Result, Work.LocalVariable__CONSTR_TwoBoneLimb_name_prefix, Basename, Current_Side_Name, Literals::CONSTR_TwoBoneLimb_Format_Name_suffix, Work.Format_Name_5ad5388a_eb64c81f_Work_1085);
	FRigUnit_HierarchyAddAnimationChannelBool::StaticExecute(ExecuteContext, FK_IK_Default, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode, Work.CONSTR_TwoBoneLimb_ResolveConnector_7_Result, Work.CONSTR_TwoBoneLimb_Format_Name_Result, Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_Item);
	URigVMNativized::Copy(Resolve_PropertyPath_FRigElementKey_Name(Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_Item), Work.LocalVariable__CONSTR_TwoBoneLimb_fk_ik_Switch);
	Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Enable_Softness, Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun);
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0157_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0158_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigUnit_HierarchyAddAnimationChannelBool::StaticExecute(ExecuteContext, Literals::Parent_Set_Transform_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode, Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Name, Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_3_Item);
	Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Enable_PV_Follow, Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun);
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0160_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_4_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0161_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Enable_Keep_Aligned, Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun);
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0163_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.CONSTR_TwoBoneLimb_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0164_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_1108(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_1108 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1108);
		if (!ensureMsgf(DispatchFn_1108 && DispatchFn_1108->Factory && DispatchFn_1108->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1108_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1108_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1108_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1108;
		MemoryHandles_1108.Add(FRigVMMemoryHandle((uint8*)&(Template_Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1108_Prop, nullptr));
		MemoryHandles_1108.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1108_Prop, nullptr));
		MemoryHandles_1108.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1108_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1108;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1108(ExtendedExecuteContext.Factory, DispatchFn_1108->Factory);
		(*DispatchFn_1108->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1108, Predicates_1108);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_1109(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_1109 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1109);
		if (!ensureMsgf(DispatchFn_1109 && DispatchFn_1109->Factory && DispatchFn_1109->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1109_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1109_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1109_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1109;
		MemoryHandles_1109.Add(FRigVMMemoryHandle((uint8*)&(Template_Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1109_Prop, nullptr));
		MemoryHandles_1109.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1109_Prop, nullptr));
		MemoryHandles_1109.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1109_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1109;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1109(ExtendedExecuteContext.Factory, DispatchFn_1109->Factory);
		(*DispatchFn_1109->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1109, Predicates_1109);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_1110(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_1110 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1110);
		if (!ensureMsgf(DispatchFn_1110 && DispatchFn_1110->Factory && DispatchFn_1110->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1110_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1110_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1110_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1110;
		MemoryHandles_1110.Add(FRigVMMemoryHandle((uint8*)&(Template_Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1110_Prop, nullptr));
		MemoryHandles_1110.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1110_Prop, nullptr));
		MemoryHandles_1110.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1110_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1110;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1110(ExtendedExecuteContext.Factory, DispatchFn_1110->Factory);
		(*DispatchFn_1110->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1110, Predicates_1110);
	}
	FRigUnit_ComputePoleVector_49e17481_9c615a06::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.CONSTR_TwoBoneLimb_ComputePoleVector_1_Transform, Literals::Match_2_Bones_IK_onto_FK_ComputePoleVector_Origin_Scale, PV_Offset_Factor, Work.ComputePoleVector_49e17481_9c615a06_Work_1111);
	FRigUnit_Format_Name_5ad5388a_eb64c81f::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Format_Name_2_Result, Work.LocalVariable__CONSTR_TwoBoneLimb_name_prefix, Basename, Current_Side_Name, Literals::CONSTR_TwoBoneLimb_Format_Name_2_suffix, Work.Format_Name_5ad5388a_eb64c81f_Work_1112);
	FRigUnit_Control_Stack_at_Position_c073e5b5_d7bcefe2::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_ComputePoleVector_1_Transform, Pole_Vector_Parent_Connector, Work.CONSTR_TwoBoneLimb_Format_Name_2_Result, PV_Control_Settings, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Secondary_Settings, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Null, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Secondary, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Bottom_Null, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Control_Suffix, Literals::CONSTR_TwoBoneLimb_Control_Stack_at_Item_Null_Suffix, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Work.Control_Stack_at_Position_c073e5b5_d7bcefe2_Work_1113);
	FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control, Literals::CONSTR_TwoBoneLimb_SetMetadataTag_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_1_CachedIndex));
	FRigUnit_SetMetadataTag::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.CONSTR_TwoBoneLimb_SetMetadataTag_5_CachedIndex));
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control, Work.LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl);
	FRigUnit_Offset_Initial_Transform_cb526a58_6df20973::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Control_Stack_at_Position_Control, Offset_PV_Control, Literals::FWD_TwoBoneLimb_GetTransform_1_1_Space, Work.Offset_Initial_Transform_cb526a58_6df20973_Work_1117);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
		static const FName DispatchName_1120(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_1120 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1120);
		if (!ensureMsgf(DispatchFn_1120 && DispatchFn_1120->Factory && DispatchFn_1120->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_1120_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_1120_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_1120_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_1120_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_1120_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_1120_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_1120;
		MemoryHandles_1120.Add(FRigVMMemoryHandle((uint8*)&(Template_Bones), Invoke_RigVMDispatch_ArrayIterator_001_Array_1120_Prop, nullptr));
		MemoryHandles_1120.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_1120_Prop, nullptr));
		MemoryHandles_1120.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_1120_Prop, nullptr));
		MemoryHandles_1120.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_1120_Prop, nullptr));
		MemoryHandles_1120.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_1120_Prop, nullptr));
		MemoryHandles_1120.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_1120_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1120;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1120(ExtendedExecuteContext.Factory, DispatchFn_1120->Factory);
		(*DispatchFn_1120->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1120, Predicates_1120);
	}
	if(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayIterator_3_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0166_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_3_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_5_Items);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_000
		static const FName DispatchName_1147(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_1147 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1147);
		if (!ensureMsgf(DispatchFn_1147 && DispatchFn_1147->Factory && DispatchFn_1147->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1147_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1147_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1147_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_1147;
		MemoryHandles_1147.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_FindItemsWithMetadataTag_5_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Array_1147_Prop, nullptr));
		MemoryHandles_1147.Add(FRigVMMemoryHandle((uint8*)&(Literals::Match_2_Bones_IK_onto_FK_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Index_1147_Prop, nullptr));
		MemoryHandles_1147.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_000_Element_1147_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1147;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1147(ExtendedExecuteContext.Factory, DispatchFn_1147->Factory);
		(*DispatchFn_1147->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1147, Predicates_1147);
	}
	FRigUnit_HierarchyAddAnimationChannelBool::StaticExecute(ExecuteContext, Local_Default, Literals::Parent_Set_Transform_bInitial, Literals::FWD_TwoBoneLimb_GetTransform_1_1_bInitial, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LimitsEnabled, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_LayeredCombineMode, Work.CONSTR_TwoBoneLimb_DISPATCH_RigVMDispatch_ArrayGetAtIndex_4_Element, Literals::CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Name, Work.CONSTR_TwoBoneLimb_SpawnAnimationChannel_1_Item);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
		static const FName DispatchName_1152(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_1152 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1152);
		if (!ensureMsgf(DispatchFn_1152 && DispatchFn_1152->Factory && DispatchFn_1152->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_1152_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_1152_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_1152_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_1152_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_1152_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_1152_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_1152;
		MemoryHandles_1152.Add(FRigVMMemoryHandle((uint8*)&(IK_Control_Spaces), Invoke_RigVMDispatch_ArrayIterator_001_Array_1152_Prop, nullptr));
		MemoryHandles_1152.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_1_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_1152_Prop, nullptr));
		MemoryHandles_1152.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_1_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_1152_Prop, nullptr));
		MemoryHandles_1152.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_1_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_1152_Prop, nullptr));
		MemoryHandles_1152.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_1152_Prop, nullptr));
		MemoryHandles_1152.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_1152_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1152;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1152(ExtendedExecuteContext.Factory, DispatchFn_1152->Factory);
		(*DispatchFn_1152->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1152, Predicates_1152);
	}
	if(Work.CONSTR_TwoBoneLimb_For_Each_1_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0170_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	Work.CONSTR_TwoBoneLimb_For_Each_1_BlockToRun = NAME_None;
	while(Work.CONSTR_TwoBoneLimb_For_Each_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_001
		static const FName DispatchName_1159(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_1159 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1159);
		if (!ensureMsgf(DispatchFn_1159 && DispatchFn_1159->Factory && DispatchFn_1159->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Array_1159_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Element_1159_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Index_1159_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Count_1159_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_Ratio_1159_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_1159_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_1159;
		MemoryHandles_1159.Add(FRigVMMemoryHandle((uint8*)&(PV_Control_Spaces), Invoke_RigVMDispatch_ArrayIterator_001_Array_1159_Prop, nullptr));
		MemoryHandles_1159.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_Element), Invoke_RigVMDispatch_ArrayIterator_001_Element_1159_Prop, nullptr));
		MemoryHandles_1159.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_Index), Invoke_RigVMDispatch_ArrayIterator_001_Index_1159_Prop, nullptr));
		MemoryHandles_1159.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_Count), Invoke_RigVMDispatch_ArrayIterator_001_Count_1159_Prop, nullptr));
		MemoryHandles_1159.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_001_Ratio_1159_Prop, nullptr));
		MemoryHandles_1159.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_For_Each_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_001_BlockToRun_1159_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1159;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1159(ExtendedExecuteContext.Factory, DispatchFn_1159->Factory);
		(*DispatchFn_1159->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1159, Predicates_1159);
	}
	if(Work.CONSTR_TwoBoneLimb_For_Each_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0172_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_033
		static const FName DispatchName_1167(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_1167 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1167);
		if (!ensureMsgf(DispatchFn_1167 && DispatchFn_1167->Factory && DispatchFn_1167->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Name_1167_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1167_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Value_1167_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Success_1167_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1167;
		MemoryHandles_1167.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_Get_Module_Metadata_3_Name), Invoke_RigDispatch_SetModuleMetadata_033_Name_1167_Prop, nullptr));
		MemoryHandles_1167.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1167_Prop, nullptr));
		MemoryHandles_1167.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Aligned_Ctrl), Invoke_RigDispatch_SetModuleMetadata_033_Value_1167_Prop, nullptr));
		MemoryHandles_1167.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_2_Success), Invoke_RigDispatch_SetModuleMetadata_033_Success_1167_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1167;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1167(ExtendedExecuteContext.Factory, DispatchFn_1167->Factory);
		(*DispatchFn_1167->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1167, Predicates_1167);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_033
		static const FName DispatchName_1168(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_1168 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1168);
		if (!ensureMsgf(DispatchFn_1168 && DispatchFn_1168->Factory && DispatchFn_1168->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Name_1168_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1168_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Value_1168_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Success_1168_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1168;
		MemoryHandles_1168.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_2_2_Name), Invoke_RigDispatch_SetModuleMetadata_033_Name_1168_Prop, nullptr));
		MemoryHandles_1168.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1168_Prop, nullptr));
		MemoryHandles_1168.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Effector_Ori), Invoke_RigDispatch_SetModuleMetadata_033_Value_1168_Prop, nullptr));
		MemoryHandles_1168.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Success), Invoke_RigDispatch_SetModuleMetadata_033_Success_1168_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1168;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1168(ExtendedExecuteContext.Factory, DispatchFn_1168->Factory);
		(*DispatchFn_1168->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1168, Predicates_1168);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_033
		static const FName DispatchName_1169(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_1169 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1169);
		if (!ensureMsgf(DispatchFn_1169 && DispatchFn_1169->Factory && DispatchFn_1169->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Name_1169_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1169_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Value_1169_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Success_1169_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1169;
		MemoryHandles_1169.Add(FRigVMMemoryHandle((uint8*)&(Literals::INV_TwoBoneLimb_Get_Module_Metadata_Name), Invoke_RigDispatch_SetModuleMetadata_033_Name_1169_Prop, nullptr));
		MemoryHandles_1169.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1169_Prop, nullptr));
		MemoryHandles_1169.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_IK_Ctrl), Invoke_RigDispatch_SetModuleMetadata_033_Value_1169_Prop, nullptr));
		MemoryHandles_1169.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_5_Success), Invoke_RigDispatch_SetModuleMetadata_033_Success_1169_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1169;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1169(ExtendedExecuteContext.Factory, DispatchFn_1169->Factory);
		(*DispatchFn_1169->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1169, Predicates_1169);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_033
		static const FName DispatchName_1170(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_1170 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1170);
		if (!ensureMsgf(DispatchFn_1170 && DispatchFn_1170->Factory && DispatchFn_1170->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Name_1170_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1170_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Value_1170_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Success_1170_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1170;
		MemoryHandles_1170.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_Name), Invoke_RigDispatch_SetModuleMetadata_033_Name_1170_Prop, nullptr));
		MemoryHandles_1170.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1170_Prop, nullptr));
		MemoryHandles_1170.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Effector_Null), Invoke_RigDispatch_SetModuleMetadata_033_Value_1170_Prop, nullptr));
		MemoryHandles_1170.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_6_Success), Invoke_RigDispatch_SetModuleMetadata_033_Success_1170_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1170;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1170(ExtendedExecuteContext.Factory, DispatchFn_1170->Factory);
		(*DispatchFn_1170->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1170, Predicates_1170);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_034
		static const FName DispatchName_1171(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FName,Success:bool"));
		const FRigVMFunction* DispatchFn_1171 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1171);
		if (!ensureMsgf(DispatchFn_1171 && DispatchFn_1171->Factory && DispatchFn_1171->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FName,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_034_Name_1171_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_034_NameSpace_1171_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_034_Value_1171_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_034_Success_1171_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_034_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1171;
		MemoryHandles_1171.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Name), Invoke_RigDispatch_SetModuleMetadata_034_Name_1171_Prop, nullptr));
		MemoryHandles_1171.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_034_NameSpace_1171_Prop, nullptr));
		MemoryHandles_1171.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_fk_ik_Switch), Invoke_RigDispatch_SetModuleMetadata_034_Value_1171_Prop, nullptr));
		MemoryHandles_1171.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_7_Success), Invoke_RigDispatch_SetModuleMetadata_034_Success_1171_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1171;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1171(ExtendedExecuteContext.Factory, DispatchFn_1171->Factory);
		(*DispatchFn_1171->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1171, Predicates_1171);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_033
		static const FName DispatchName_1172(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool"));
		const FRigVMFunction* DispatchFn_1172 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1172);
		if (!ensureMsgf(DispatchFn_1172 && DispatchFn_1172->Factory && DispatchFn_1172->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:FRigElementKey,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Name_1172_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1172_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Value_1172_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_033_Success_1172_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_033_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1172;
		MemoryHandles_1172.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name), Invoke_RigDispatch_SetModuleMetadata_033_Name_1172_Prop, nullptr));
		MemoryHandles_1172.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_033_NameSpace_1172_Prop, nullptr));
		MemoryHandles_1172.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_PV_Ctrl), Invoke_RigDispatch_SetModuleMetadata_033_Value_1172_Prop, nullptr));
		MemoryHandles_1172.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Success), Invoke_RigDispatch_SetModuleMetadata_033_Success_1172_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1172;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1172(ExtendedExecuteContext.Factory, DispatchFn_1172->Factory);
		(*DispatchFn_1172->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1172, Predicates_1172);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_035
		static const FName DispatchName_1173(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:bool,Success:bool"));
		const FRigVMFunction* DispatchFn_1173 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1173);
		if (!ensureMsgf(DispatchFn_1173 && DispatchFn_1173->Factory && DispatchFn_1173->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:bool,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_035_Name_1173_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_035_NameSpace_1173_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_035_Value_1173_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_035_Success_1173_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_035_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1173;
		MemoryHandles_1173.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_TwoBoneLimb_Set_Module_Metadata_Name), Invoke_RigDispatch_SetModuleMetadata_035_Name_1173_Prop, nullptr));
		MemoryHandles_1173.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_035_NameSpace_1173_Prop, nullptr));
		MemoryHandles_1173.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Is_on_Right_Side), Invoke_RigDispatch_SetModuleMetadata_035_Value_1173_Prop, nullptr));
		MemoryHandles_1173.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Set_Module_Metadata_Success), Invoke_RigDispatch_SetModuleMetadata_035_Success_1173_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1173;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1173(ExtendedExecuteContext.Factory, DispatchFn_1173->Factory);
		(*DispatchFn_1173->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1173, Predicates_1173);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_036
		static const FName DispatchName_1174(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool"));
		const FRigVMFunction* DispatchFn_1174 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1174);
		if (!ensureMsgf(DispatchFn_1174 && DispatchFn_1174->Factory && DispatchFn_1174->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_Name_1174_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_NameSpace_1174_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_Value_1174_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_Success_1174_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1174;
		MemoryHandles_1174.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_Get_Module_Metadata_5_Name), Invoke_RigDispatch_SetModuleMetadata_036_Name_1174_Prop, nullptr));
		MemoryHandles_1174.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_036_NameSpace_1174_Prop, nullptr));
		MemoryHandles_1174.Add(FRigVMMemoryHandle((uint8*)&(Template_Bones), Invoke_RigDispatch_SetModuleMetadata_036_Value_1174_Prop, nullptr));
		MemoryHandles_1174.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_Success), Invoke_RigDispatch_SetModuleMetadata_036_Success_1174_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1174;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1174(ExtendedExecuteContext.Factory, DispatchFn_1174->Factory);
		(*DispatchFn_1174->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1174, Predicates_1174);
	}
	{ // Dispatch: Invoke_RigDispatch_SetModuleMetadata_036
		static const FName DispatchName_1175(TEXT("DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool"));
		const FRigVMFunction* DispatchFn_1175 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1175);
		if (!ensureMsgf(DispatchFn_1175 && DispatchFn_1175->Factory && DispatchFn_1175->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_SetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Value:TArray<FRigElementKey>,Success:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_Name_1175_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Name));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_NameSpace_1175_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_NameSpace));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_Value_1175_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Value));
		static const FProperty* Invoke_RigDispatch_SetModuleMetadata_036_Success_1175_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_SetModuleMetadata_036_Success));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_1175;
		MemoryHandles_1175.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_4_Name), Invoke_RigDispatch_SetModuleMetadata_036_Name_1175_Prop, nullptr));
		MemoryHandles_1175.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace), Invoke_RigDispatch_SetModuleMetadata_036_NameSpace_1175_Prop, nullptr));
		MemoryHandles_1175.Add(FRigVMMemoryHandle((uint8*)&(Work.LocalVariable__CONSTR_TwoBoneLimb_Aim_Follow_Bones), Invoke_RigDispatch_SetModuleMetadata_036_Value_1175_Prop, nullptr));
		MemoryHandles_1175.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_1_Success), Invoke_RigDispatch_SetModuleMetadata_036_Success_1175_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1175;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1175(ExtendedExecuteContext.Factory, DispatchFn_1175->Factory);
		(*DispatchFn_1175->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1175, Predicates_1175);
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_2_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_2_3_Items);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_TwoBoneLimb_FindItemsWithMetadataTag_7_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_1_Items);
	FRigUnit_Set_Closest_Bone_60f35dc5_b3fa8be8::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_2_3_Items, Work.CONSTR_TwoBoneLimb_Set_Closest_Bones_and_Controls_FindItemsWithMetadataTag_1_Items, Work.Set_Closest_Bone_60f35dc5_b3fa8be8_Work_1181);
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::INV_TwoBoneLimb_FindItemsWithMetadataTag_Tag, Literals::FWD_TwoBoneLimb_DISPATCH_RigDispatch_GetModuleMetadata_3_NameSpace, Work.CONSTR_TwoBoneLimb_Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(Module_Settings), Work.CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Local_Scale);
	{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_007
		static const FName DispatchName_1184(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool"));
		const FRigVMFunction* DispatchFn_1184 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_1184);
		if (!ensureMsgf(DispatchFn_1184 && DispatchFn_1184->Factory && DispatchFn_1184->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:float,Value:float,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Name_1184_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Name));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_NameSpace_1184_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Default_1184_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Default));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Value_1184_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Value));
		static const FProperty* Invoke_RigDispatch_GetModuleMetadata_007_Found_1184_Prop = FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_CONSTR_TwoBoneLimb_4184e0d0_bcd20022_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_007_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_1184;
		MemoryHandles_1184.Add(FRigVMMemoryHandle((uint8*)&(Literals::CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name), Invoke_RigDispatch_GetModuleMetadata_007_Name_1184_Prop, nullptr));
		MemoryHandles_1184.Add(FRigVMMemoryHandle((uint8*)&(Literals::Get_Side_Metadata_Get_Module_Metadata_4_NameSpace), Invoke_RigDispatch_GetModuleMetadata_007_NameSpace_1184_Prop, nullptr));
		MemoryHandles_1184.Add(FRigVMMemoryHandle((uint8*)&(Literals::IKTwoBone_TwoBoneIKSimplePerItem_SecondaryAxisWeight), Invoke_RigDispatch_GetModuleMetadata_007_Default_1184_Prop, nullptr));
		MemoryHandles_1184.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value), Invoke_RigDispatch_GetModuleMetadata_007_Value_1184_Prop, nullptr));
		MemoryHandles_1184.Add(FRigVMMemoryHandle((uint8*)&(Work.CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Found), Invoke_RigDispatch_GetModuleMetadata_007_Found_1184_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_1184;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_1184(ExtendedExecuteContext.Factory, DispatchFn_1184->Factory);
		(*DispatchFn_1184->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_1184, Predicates_1184);
	}
	URigVMNativized::Copy(Work.CONSTR_TwoBoneLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Value, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Global_Scale);
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Finalize_Controls_FindItemsWithMetadataTag_3_Items, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Local_Scale, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Scale_Module_Controls_Global_Scale, Work.Scale_Module_Controls_08834c22_8d4cb142_Work_1186);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(Module_Settings), Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_Override);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(Module_Settings), Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(Module_Settings), Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(Module_Settings), Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor);
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(Module_Settings), Resolve_PropertyPath_FLinearColor_R(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(Module_Settings), Resolve_PropertyPath_FLinearColor_G(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(Module_Settings), Resolve_PropertyPath_FLinearColor_B(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor));
	URigVMNativized::Copy(Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(Module_Settings), Resolve_PropertyPath_FLinearColor_A(Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor));
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409::StaticExecute(ExecuteContext, Work.CONSTR_TwoBoneLimb_Finalize_Controls_FindItemsWithMetadataTag_3_Items, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_Override, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_LeftColor, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_RightColor, Work.CONSTR_TwoBoneLimb_Finalize_Controls_Color_Module_Controls_CenterColor, Work.Color_Module_Controls_d3c16e96_6ff05409_Work_1203);
	// Jump Forward: Nothing to do here
}

// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "Compute_Spline_Positions_d49da7f6_83ec66cc_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Compute_Spline_Positions_d49da7f6_83ec66cc_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for Compute_Spline_Positions_d49da7f6_83ec66cc. Safe to call multiple times.
void Compute_Spline_Positions_d49da7f6_83ec66cc_Literals::InitializeLiterals()
{
	if (bLiteralsInitialized) return;
	bLiteralsInitialized = true;

	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.bUsePreferredRotationOrder = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Limits.bDrawLimits = true;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Shape.bVisible = true;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Shape.Name = TEXT("Default");
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Proxy.bIsProxy = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Proxy.DrivenControls.Reset();
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.FilteredChannels.Reset();
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.DisplayName = TEXT("");
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.bSelectable = true;
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.bUsePreferredRotationOrder = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Limits.bDrawLimits = true;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Shape.bVisible = true;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Shape.Name = TEXT("Default");
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Proxy.bIsProxy = false;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Proxy.DrivenControls.Reset();
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.FilteredChannels.Reset();
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.DisplayName = TEXT("");
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.bSelectable = true;
	CONSTR_SpineLimb_Control_Stack_at_Position_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_DebugSettings.bEnabled = false;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_DebugSettings.Scale = 1.000000f;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_DebugSettings.CurveColor = FLinearColor(1.000000f,1.000000f,0.000000f,1.000000f);
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_DebugSettings.SegmentsColor = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	Orient_Bones_AimBoneMath_DebugSettings.bEnabled = false;
	Orient_Bones_AimBoneMath_DebugSettings.Scale = 10.000000f;
	Orient_Bones_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	Create_Dual_Spline_for_Spine_AimBoneMath_DebugSettings.bEnabled = false;
	Create_Dual_Spline_for_Spine_AimBoneMath_DebugSettings.Scale = 10.000000f;
	Create_Dual_Spline_for_Spine_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	Create_Dual_Spline_for_Spine_AimBoneMath_Secondary.Weight = 0.000000f;
	Create_Dual_Spline_for_Spine_AimBoneMath_Secondary.Axis = FVector(0.000000,0.000000,0.000000);
	Create_Dual_Spline_for_Spine_AimBoneMath_Secondary.Target = FVector(0.000000,0.000000,0.000000);
	Create_Dual_Spline_for_Spine_AimBoneMath_Secondary.Kind = EControlRigVectorKind::Location;
	Create_Dual_Spline_for_Spine_AimBoneMath_Secondary.Space.Type = ERigElementType::Bone;
	Create_Dual_Spline_for_Spine_AimBoneMath_Secondary.Space.Name = TEXT("");
	CONSTR_SpineLimb_TransformFromControlRigSpline_UpVector = FVector(0.000000,1.000000,0.000000);
	Color_Module_Controls_Get_Module_Metadata_4_1_Default = FVector(1.000000,0.000000,0.000000);
	CONSTR_SpineLimb_Divide_B = FVector(2.000000,2.000000,2.000000);
	FWD_SpineLimb_ParentConstraint_2_Parents.SetNum(1);
	RigVMModel_Connector_Event_Graph___ResolveConnector_Connector.Type = ERigElementType::Connector;
	RigVMModel_Connector_Event_Graph___ResolveConnector_Connector.Name = TEXT("Spine Primary");
	LocalVariableDefault__Control_Stack_at_Position_the_null.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_null.Name = TEXT("");
	Control_Stack_at_Position_SpawnControl_Parent.Type = ERigElementType::Bone;
	Control_Stack_at_Position_SpawnControl_Parent.Name = TEXT("");
	RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for.SetNum(1);
	RigVMModel_Connector_Event_Graph___Find_first_in_Hierarchy_1_Search_for[0] = TEXT("spine");
	FWD_SpineLimb_ParentConstraint_1_Parents.SetNum(2);
	FWD_SpineLimb_ParentConstraint_1_Parents[0].Weight = 0.300000f;
	FWD_SpineLimb_ParentConstraint_1_Parents[1].Weight = 0.700000f;
	LocalVariableDefault__Control_Stack_at_Position_the_control.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_control.Name = TEXT("");
	LocalVariableDefault__Find_first_in_Hierarchy_found_item.Type = ERigElementType::None;
	LocalVariableDefault__Find_first_in_Hierarchy_found_item.Name = TEXT("");
	FWD_SpineLimb_ResolveConnector_1_Connector.Type = ERigElementType::Connector;
	FWD_SpineLimb_ResolveConnector_1_Connector.Name = TEXT("Pelvis Bone");
	ResolveConnector_1_1_Connector.Type = ERigElementType::Connector;
	ResolveConnector_1_1_Connector.Name = TEXT("Spine End Bone");
	SplineThrough4Points_ControlRigSplineFromPoints_Points.SetNum(4);
	SplineThrough4Points_ControlRigSplineFromPoints_Points[0] = FVector(0.000000,0.000000,0.000000);
	SplineThrough4Points_ControlRigSplineFromPoints_Points[1] = FVector(0.000000,0.000000,0.000000);
	SplineThrough4Points_ControlRigSplineFromPoints_Points[2] = FVector(0.000000,0.000000,0.000000);
	SplineThrough4Points_ControlRigSplineFromPoints_Points[3] = FVector(0.000000,0.000000,0.000000);
	CONSTR_SpineLimb_ResolveConnector_3_Connector.Type = ERigElementType::Connector;
	CONSTR_SpineLimb_ResolveConnector_3_Connector.Name = TEXT("Spine Start Bone");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_1_Description = TEXT("Place the neck module here");
	CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Ignore.SetNum(3);
	CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Ignore[0] = TEXT("corrective");
	CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Ignore[1] = TEXT("ik");
	CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Ignore[2] = TEXT("twist");
	LocalVariableDefault__Compute_Spline_Positions_Positions.SetNum(1);
	LocalVariableDefault__Compute_Spline_Positions_Positions[0] = FVector(0.000000,0.000000,0.000000);
	CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Search_for.SetNum(1);
	CONSTR_SpineLimb_Find_first_in_Hierarchy_5_1_1_Search_for[0] = TEXT("neck");
	Create_Dual_Spline_for_Spine_DebugTransformMutableItemSpace_2_Space.Type = ERigElementType::Bone;
	Create_Dual_Spline_for_Spine_DebugTransformMutableItemSpace_2_Space.Name = TEXT("");
	CONSTR_SpineLimb_Find_first_in_Hierarchy_2_1_Ignore.SetNum(1);
	CONSTR_SpineLimb_Find_first_in_Hierarchy_2_1_Ignore[0] = TEXT("corrective");
	CONSTR_SpineLimb_Find_first_in_Hierarchy_2_1_Search_for.SetNum(1);
	CONSTR_SpineLimb_Find_first_in_Hierarchy_2_1_Search_for[0] = TEXT("");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_Description = TEXT("Place the shoulder module here");
	CONSTR_SpineLimb_ResolveConnector_4_Connector.Type = ERigElementType::Connector;
	CONSTR_SpineLimb_ResolveConnector_4_Connector.Name = TEXT("Settings Control");
	CONSTR_SpineLimb_Tag_IK_Spine_Controls_Item.SetNum(4);
	Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	FWD_SpineLimb_ParentConstraint_Parents.SetNum(2);
	FWD_SpineLimb_ParentConstraint_Parents[0].Weight = 0.700000f;
	FWD_SpineLimb_ParentConstraint_Parents[1].Weight = 0.300000f;
	CONSTR_SpineLimb_DrawTransforms_Transforms.SetNum(4);
	CONSTR_SpineLimb_Create_Socket_at_Metadata_2_Description = TEXT("Place the leg module here");
	Create_Dual_Spline_for_Spine_ParentConstraint_Parents.SetNum(1);
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
	CONSTR_SpineLimb_ResolveConnector_1_1_1_Connector.Type = ERigElementType::Connector;
	CONSTR_SpineLimb_ResolveConnector_1_1_1_Connector.Name = TEXT("Parent Control");
	Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Name = TEXT("Item");
	Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Orig Parent");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = TEXT("Bottom Null");
	Control_Stack_at_Position_SetMetadataTag_Tag = TEXT("Controls");
	Control_Stack_at_Position_Concat_1_1_B = TEXT("_ctrl_null");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Secondary");
	Tag_IK_Spine_Controls_SetMetadataTag_1_Tag = TEXT("IK Spine Controls");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Null");
	Control_Stack_at_Position_Concat_2_B = TEXT("_sec");
	Create_Bone_Chain_Concat_Concat_B = TEXT("_");
	Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	Add_Null_Above_Replace_New = NAME_None;
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_2_Name = TEXT("Hips Bone");
	CONSTR_SpineLimb_Concat_5_1_Concat_5_1_A = TEXT("spine_");
	CONSTR_SpineLimb_SetMetadataTag_2_2_Tag = TEXT("FK Spine Controls");
	CONSTR_SpineLimb_HierarchyAddNull_Name = TEXT("chest_space_null");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_2_Name = TEXT("Chest Space Null");
	RigVMModel_Connector_Event_Graph___Contains_Search = TEXT("spine_03");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_1_1_Name = TEXT("Right Side Suffix");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_Name = TEXT("shoulder_l_socket");
	CONSTR_SpineLimb_Finalize_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = TEXT("Control Size");
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_1_Module_Metadata_Name = TEXT("Spine End Bone");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_1_Metadata_Name = TEXT("neck");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_1_Name = TEXT("neck_socket");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_2_Metadata_Name = TEXT("thigh_r");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_2_Name = TEXT("thigh_r_socket");
	Set_Closest_Bone_Set_Metadata_Name = TEXT("Closest Bone");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = TEXT("Color left");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("Color Right");
	Color_Module_Controls_Get_Module_Metadata_4_1_Name = TEXT("Mirror Axis");
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_1_Module_Metadata_Name = TEXT("Spine Start Bone");
	CONSTR_SpineLimb_Set_Module_Metadata_1_Name = TEXT("Even IK Middle Controls");
	RigVMModel_Connector_Event_Graph___Contains_3_1_Search = TEXT("pelvis");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_1_2_Name = TEXT("Chest Bone");
	CONSTR_SpineLimb_Concat_3_A = TEXT("thigh");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Color Center");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_2_Metadata_Name = TEXT("thigh_l");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_1_Name = TEXT("Spine Bones");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_Name = TEXT("Bones");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_2_2_Name = TEXT("Pelvis Bone");
	CONSTR_SpineLimb_Create_Bone_Chain_Optional_Suffix = TEXT("rig");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_1_1_Default = TEXT("_r");
	CONSTR_SpineLimb_Set_Module_Metadata_Name = TEXT("Spine Rig Bones");
	CONSTR_SpineLimb_Control_Stack_at_Position_Name = TEXT("body");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_2_Name = TEXT("thigh_l_socket");
	CONSTR_SpineLimb_Control_Stack_at_Position_Control_Suffix = TEXT("_ctrl");
	CONSTR_SpineLimb_Control_Stack_at_Position_Null_Suffix = TEXT("_null");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_Name = TEXT("Body Control");
	CONSTR_SpineLimb_Control_Stack_at_Item_1_1_1_Name = TEXT("hips");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_Name = TEXT("Hips Control");
	CONSTR_SpineLimb_Control_Stack_at_Item_1_1_1_1_1_Name = TEXT("chest");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_Name = TEXT("Chest Control");
	CONSTR_SpineLimb_Set_Module_Metadata_2_Name = TEXT("Original Positions");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_1_1_1_Name = TEXT("Parent Control");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_Metadata_Name = TEXT("shoulder_r");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_1_Name = TEXT("Spine Offsets");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_1_Name = TEXT("shoulder_r_socket");
	CONSTR_SpineLimb_Control_Stack_at_Position_1_Name = TEXT("hips_tan");
	CONSTR_SpineLimb_Concat_A = TEXT("upperarm");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_1_1_Name = TEXT("Hips Tan Control");
	CONSTR_SpineLimb_Control_Stack_at_Position_1_1_Name = TEXT("chest_tan");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_1_1_Name = TEXT("Chest Tan Control");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_3_Default = TEXT("_l");
	RigVMModel_Connector_Event_Graph___Contains_2_Search = TEXT("spine_04");
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = TEXT("Settings Control");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name = TEXT("FK Parent");
	CONSTR_SpineLimb_Create_Socket_at_Metadata_Metadata_Name = TEXT("shoulder_l");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_GetModuleMetadata_1_3_Name = TEXT("Left Side Suffix");
	CONSTR_SpineLimb_Set_Module_Metadata_2_1_Name = TEXT("New Positions");
	CONSTR_SpineLimb_SpawnAnimationChannel_Name = TEXT("spine_fk_ik_switch");
	CONSTR_SpineLimb_DISPATCH_RigDispatch_SetModuleMetadata_4_Name = TEXT("IK FK Switch");
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.TranslationFilter.bX = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.TranslationFilter.bY = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.TranslationFilter.bZ = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.RotationFilter.bX = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.RotationFilter.bY = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.RotationFilter.bZ = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.ScaleFilter.bX = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.ScaleFilter.bY = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_Filter.ScaleFilter.bZ = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.TranslationFilter.bX = false;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.TranslationFilter.bY = false;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.TranslationFilter.bZ = false;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.RotationFilter.bX = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.RotationFilter.bY = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.RotationFilter.bZ = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.ScaleFilter.bX = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.ScaleFilter.bY = true;
	Create_Dual_Spline_for_Spine_ParentConstraint_1_Filter.ScaleFilter.bZ = true;
	DrawTransforms_DebugTransformMutableItemSpace_DebugDrawSettings.DepthPriority = SDPG_Foreground;
	DrawTransforms_DebugTransformMutableItemSpace_DebugDrawSettings.Lifetime = -1.000000f;
	Generate_Spline_Points_SplineThrough3Points_t = 0.500000;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index = 1;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_1_Index = -1;
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 15.000000f;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_True = 4;
	Compute_Spline_Positions_LessEqual_B = 3;
	Orient_Bones_Interpolate_T = 0.500000f;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_SamplingPrecision = 12;
	Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Scale = 10.000000f;
	ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.001000f;
	SplineThrough4Points_ControlRigSplineFromPoints_SamplesPerSegment = 16;
	LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = -1.000000f;
	LocalVariable__FunctionLibrary___FindClosestBone_VariableNode_1_Value = 1000000000.000000f;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index = 2;
	Create_Dual_Spline_for_Spine_DebugTransformMutableItemSpace_2_Thickness = 0.150000f;
	Control_Stack_at_Position_Set_Transform_1_Weight = 1.000000f;
	SplineThrough4Points_b0t1_MathFloatPow_B = 3.000000f;
	FWD_SpineLimb_ParentConstraint_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
	FWD_SpineLimb_ParentConstraint_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	Create_Dual_Spline_for_Spine_ParentConstraint_AdvancedSettings.InterpolationType = EConstraintInterpType::Average;
	Create_Dual_Spline_for_Spine_ParentConstraint_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = ERigUnitDebugTransformMode::Point;
	CONSTR_SpineLimb_Create_Bone_Chain_Kind = EControlRigVectorKind::Direction;
	LocalVariable__FunctionLibrary___Find_first_in_Hierarchy_VariableNode_2_Value = false;
	LocalVariableDefault__Find_first_in_Hierarchy_bad_name = false;
	LocalVariableDefault__Find_first_in_Hierarchy_found = false;
	CONSTR_SpineLimb_SpawnAnimationChannel_LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Mode = ERigUnitDebugTransformMode::Axes;
	CONSTR_SpineLimb_CollectionChildrenArray_TypeToSearch = ERigElementType::Bone;
	SplineThrough4Points_ControlRigSplineFromPoints_SplineMode = ESplineType::BSpline;
	Create_Socket_at_Metadata_Get_Module_Metadata_NameSpace = ERigMetaDataNameSpace::Root;
	Control_Stack_at_Position_SpawnControl_OffsetSpace = ERigVMTransformSpace::LocalSpace;
	Add_Null_Above_GetTransform_1_Space = ERigVMTransformSpace::GlobalSpace;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_Alignment = EControlRigCurveAlignment::Stretched;
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_NameSpace = ERigMetaDataNameSpace::Self;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_1_RotationEaseType = ERigVMAnimEasingType::Linear;
	Create_Dual_Spline_for_Spine_FitChainToSplineCurveItemArray_Alignment = EControlRigCurveAlignment::Front;
}

// Initializes work memory defaults for Compute_Spline_Positions_d49da7f6_83ec66cc. Safe to call multiple times.
void FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Element.Type = ERigElementType::None;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Element.Name = TEXT("");
	Compute_Spline_Positions_GetTransform_2_4_CachedIndex.SetNum(1);
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
	Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_1_Result = false;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_Result = false;
	Compute_Spline_Positions_Greater_Result = false;
	Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Condition = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(292);
}

void FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Transform__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_GetTransform_2_4_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_2_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_5_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_GetTransform_2_4_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_2_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_Greater_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Condition);
	URigVMNativized::CollectObjectReference(OutDependencies, Compute_Spline_Positions_LessEqual_Result);
}

const FName& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__0(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__0(*const_cast<TArray<FVector>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__0(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[0];
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__1(*const_cast<TArray<FVector>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[1];
	return Value_1;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1_X(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__1_X(*const_cast<TArray<FVector>*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1_X(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[1];
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1_Y(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__1_Y(*const_cast<TArray<FVector>*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1_Y(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[1];
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1_Z(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__1_Z(*const_cast<TArray<FVector>*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__1_Z(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[1];
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__2(*const_cast<TArray<FVector>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[2];
	return Value_1;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2_X(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__2_X(*const_cast<TArray<FVector>*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2_X(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[2];
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2_Y(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__2_Y(*const_cast<TArray<FVector>*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2_Y(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[2];
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2_Z(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__2_Z(*const_cast<TArray<FVector>*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__2_Z(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[2];
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__3(const TArray<FVector>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FVector__3(*const_cast<TArray<FVector>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FVector__3(TArray<FVector>& Value_0)
{ 
	FVector& Value_1 = Value_0[3];
	return Value_1;
}

const FQuat& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__0_Translation(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__0_Translation(*const_cast<TArray<FTransform>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__0_Translation(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[0];
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_2 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_1);
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__1_Translation(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__1_Translation(*const_cast<TArray<FTransform>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__1_Translation(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[1];
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_2 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_1);
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__2_Translation(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__2_Translation(*const_cast<TArray<FTransform>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__2_Translation(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[2];
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_2 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_1);
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__3_Translation(const TArray<FTransform>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FTransform__3_Translation(*const_cast<TArray<FTransform>*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FTransform__3_Translation(TArray<FTransform>& Value_0)
{ 
	FTransform& Value_1 = Value_0[3];
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_2 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_1);
	return Value_2;
}

const FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__3(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__3(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FRigElementKey__3(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[3];
	return Value_1;
}

const FName& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FName__0(const TArray<FName>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FName__0(*const_cast<TArray<FName>*>(&Value_0));
}

FName& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FName__0(TArray<FName>& Value_0)
{ 
	FName& Value_1 = Value_0[0];
	return Value_1;
}

const double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FLinearColor& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__1_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_TArray_FConstraintParent__1_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[1];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4;
	return Value_1;
}

const FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D;
	return Value_1;
}

// /ControlRigModules/Modules58/Spine.Spine_C:Compute Spline Positions
FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_Execute()
{ 
	namespace Literals = Compute_Spline_Positions_d49da7f6_83ec66cc_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0054_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0055_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0057_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0058_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0060_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0061_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0063_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0064_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0066_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0067_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0069_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0290_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0291_RunInstructions;
	RunBlock_0054_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0290_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0055_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Count, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Index);
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Element, Literals::Add_Null_Above_GetTransform_1_Space, Literals::LocalVariableDefault__Find_first_in_Hierarchy_bad_name, Work.Compute_Spline_Positions_GetTransform_2_4_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Compute_Spline_Positions_GetTransform_2_4_CachedIndex));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Compute_Spline_Positions_GetTransform_2_4_Transform), Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_5_Element);
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_266(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_266 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_266);
			if (!ensureMsgf(DispatchFn_266 && DispatchFn_266->Factory && DispatchFn_266->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_266_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_266_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_266_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_266;
			MemoryHandles_266.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_266_Prop, nullptr));
			MemoryHandles_266.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_266_Prop, nullptr));
			MemoryHandles_266.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_5_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_266_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_266;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_266(ExtendedExecuteContext.Factory, DispatchFn_266->Factory);
			(*DispatchFn_266->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_266, Predicates_266);
		}
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0057_True = [&]() -> ERigVMExecuteResult { 
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_275(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_275 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_275);
			if (!ensureMsgf(DispatchFn_275 && DispatchFn_275->Factory && DispatchFn_275->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_275_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_275_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_275_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_275;
			MemoryHandles_275.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_275_Prop, nullptr));
			MemoryHandles_275.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_275_Prop, nullptr));
			MemoryHandles_275.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_275_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_275;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_275(ExtendedExecuteContext.Factory, DispatchFn_275->Factory);
			(*DispatchFn_275->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_275, Predicates_275);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_276(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_276 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_276);
			if (!ensureMsgf(DispatchFn_276 && DispatchFn_276->Factory && DispatchFn_276->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_276_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_276_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_276_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_276;
			MemoryHandles_276.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_276_Prop, nullptr));
			MemoryHandles_276.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_276_Prop, nullptr));
			MemoryHandles_276.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_276_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_276;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_276(ExtendedExecuteContext.Factory, DispatchFn_276->Factory);
			(*DispatchFn_276->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_276, Predicates_276);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_277(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_277 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_277);
			if (!ensureMsgf(DispatchFn_277 && DispatchFn_277->Factory && DispatchFn_277->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_277_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_277_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_277_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_277;
			MemoryHandles_277.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_277_Prop, nullptr));
			MemoryHandles_277.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_277_Prop, nullptr));
			MemoryHandles_277.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_277_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_277;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_277(ExtendedExecuteContext.Factory, DispatchFn_277->Factory);
			(*DispatchFn_277->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_277, Predicates_277);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_278(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_278 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_278);
			if (!ensureMsgf(DispatchFn_278 && DispatchFn_278->Factory && DispatchFn_278->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_278_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_278_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_278_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_278;
			MemoryHandles_278.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_278_Prop, nullptr));
			MemoryHandles_278.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_278_Prop, nullptr));
			MemoryHandles_278.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_278_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_278;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_278(ExtendedExecuteContext.Factory, DispatchFn_278->Factory);
			(*DispatchFn_278->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_278, Predicates_278);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_279(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_279 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_279);
			if (!ensureMsgf(DispatchFn_279 && DispatchFn_279->Factory && DispatchFn_279->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_279_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_279_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_279_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_279;
			MemoryHandles_279.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_279_Prop, nullptr));
			MemoryHandles_279.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_279_Prop, nullptr));
			MemoryHandles_279.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_279_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_279;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_279(ExtendedExecuteContext.Factory, DispatchFn_279->Factory);
			(*DispatchFn_279->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_279, Predicates_279);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_280(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_280 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_280);
			if (!ensureMsgf(DispatchFn_280 && DispatchFn_280->Factory && DispatchFn_280->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_280_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_280_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_280_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_280;
			MemoryHandles_280.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_280_Prop, nullptr));
			MemoryHandles_280.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_280_Prop, nullptr));
			MemoryHandles_280.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_280_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_280;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_280(ExtendedExecuteContext.Factory, DispatchFn_280->Factory);
			(*DispatchFn_280->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_280, Predicates_280);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_281(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_281 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_281);
			if (!ensureMsgf(DispatchFn_281 && DispatchFn_281->Factory && DispatchFn_281->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_281_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_281_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_281_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_281;
			MemoryHandles_281.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_281_Prop, nullptr));
			MemoryHandles_281.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_LessEqual_B), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_281_Prop, nullptr));
			MemoryHandles_281.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_281_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_281;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_281(ExtendedExecuteContext.Factory, DispatchFn_281->Factory);
			(*DispatchFn_281->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_281, Predicates_281);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_282(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_282 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_282);
			if (!ensureMsgf(DispatchFn_282 && DispatchFn_282->Factory && DispatchFn_282->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_282_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_282_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_282_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_282;
			MemoryHandles_282.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_282_Prop, nullptr));
			MemoryHandles_282.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_LessEqual_B), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_282_Prop, nullptr));
			MemoryHandles_282.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_282_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_282;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_282(ExtendedExecuteContext.Factory, DispatchFn_282->Factory);
			(*DispatchFn_282->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_282, Predicates_282);
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0058_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0060_True = [&]() -> ERigVMExecuteResult { 
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_290(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_290 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_290);
			if (!ensureMsgf(DispatchFn_290 && DispatchFn_290->Factory && DispatchFn_290->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_290_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_290_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_290_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_290;
			MemoryHandles_290.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_290_Prop, nullptr));
			MemoryHandles_290.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_290_Prop, nullptr));
			MemoryHandles_290.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_290_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_290;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_290(ExtendedExecuteContext.Factory, DispatchFn_290->Factory);
			(*DispatchFn_290->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_290, Predicates_290);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_291(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_291 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_291);
			if (!ensureMsgf(DispatchFn_291 && DispatchFn_291->Factory && DispatchFn_291->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_291_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_291_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_291_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_291;
			MemoryHandles_291.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_291_Prop, nullptr));
			MemoryHandles_291.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_291_Prop, nullptr));
			MemoryHandles_291.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_291_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_291;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_291(ExtendedExecuteContext.Factory, DispatchFn_291->Factory);
			(*DispatchFn_291->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_291, Predicates_291);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_292(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_292 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_292);
			if (!ensureMsgf(DispatchFn_292 && DispatchFn_292->Factory && DispatchFn_292->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_292_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_292_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_292_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_292;
			MemoryHandles_292.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_292_Prop, nullptr));
			MemoryHandles_292.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_292_Prop, nullptr));
			MemoryHandles_292.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_292_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_292;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_292(ExtendedExecuteContext.Factory, DispatchFn_292->Factory);
			(*DispatchFn_292->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_292, Predicates_292);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_293(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_293 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_293);
			if (!ensureMsgf(DispatchFn_293 && DispatchFn_293->Factory && DispatchFn_293->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_293_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_293_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_293_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_293;
			MemoryHandles_293.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_293_Prop, nullptr));
			MemoryHandles_293.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_293_Prop, nullptr));
			MemoryHandles_293.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_2_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_293_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_293;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_293(ExtendedExecuteContext.Factory, DispatchFn_293->Factory);
			(*DispatchFn_293->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_293, Predicates_293);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_294(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_294 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_294);
			if (!ensureMsgf(DispatchFn_294 && DispatchFn_294->Factory && DispatchFn_294->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_294_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_294_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_294_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_294;
			MemoryHandles_294.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_294_Prop, nullptr));
			MemoryHandles_294.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_294_Prop, nullptr));
			MemoryHandles_294.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_294_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_294;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_294(ExtendedExecuteContext.Factory, DispatchFn_294->Factory);
			(*DispatchFn_294->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_294, Predicates_294);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_295(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_295 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_295);
			if (!ensureMsgf(DispatchFn_295 && DispatchFn_295->Factory && DispatchFn_295->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_295_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_295_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_295_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_295;
			MemoryHandles_295.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_295_Prop, nullptr));
			MemoryHandles_295.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_295_Prop, nullptr));
			MemoryHandles_295.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_2_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_295_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_295;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_295(ExtendedExecuteContext.Factory, DispatchFn_295->Factory);
			(*DispatchFn_295->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_295, Predicates_295);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_296(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_296 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_296);
			if (!ensureMsgf(DispatchFn_296 && DispatchFn_296->Factory && DispatchFn_296->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_296_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_296_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_296_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_296;
			MemoryHandles_296.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_296_Prop, nullptr));
			MemoryHandles_296.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_296_Prop, nullptr));
			MemoryHandles_296.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_296_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_296;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_296(ExtendedExecuteContext.Factory, DispatchFn_296->Factory);
			(*DispatchFn_296->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_296, Predicates_296);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_297(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_297 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_297);
			if (!ensureMsgf(DispatchFn_297 && DispatchFn_297->Factory && DispatchFn_297->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_297_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_297_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_297_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_297;
			MemoryHandles_297.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_297_Prop, nullptr));
			MemoryHandles_297.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_LessEqual_B), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_297_Prop, nullptr));
			MemoryHandles_297.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_297_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_297;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_297(ExtendedExecuteContext.Factory, DispatchFn_297->Factory);
			(*DispatchFn_297->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_297, Predicates_297);
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0061_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0063_True = [&]() -> ERigVMExecuteResult { 
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_305(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_305 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_305);
			if (!ensureMsgf(DispatchFn_305 && DispatchFn_305->Factory && DispatchFn_305->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_305_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_305_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_305_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_305;
			MemoryHandles_305.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_305_Prop, nullptr));
			MemoryHandles_305.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_305_Prop, nullptr));
			MemoryHandles_305.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_305_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_305;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_305(ExtendedExecuteContext.Factory, DispatchFn_305->Factory);
			(*DispatchFn_305->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_305, Predicates_305);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_306(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_306 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_306);
			if (!ensureMsgf(DispatchFn_306 && DispatchFn_306->Factory && DispatchFn_306->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_306_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_306_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_306_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_306;
			MemoryHandles_306.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_306_Prop, nullptr));
			MemoryHandles_306.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_306_Prop, nullptr));
			MemoryHandles_306.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_306_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_306;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_306(ExtendedExecuteContext.Factory, DispatchFn_306->Factory);
			(*DispatchFn_306->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_306, Predicates_306);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_307(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_307 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_307);
			if (!ensureMsgf(DispatchFn_307 && DispatchFn_307->Factory && DispatchFn_307->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_307_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_307_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_307_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_307;
			MemoryHandles_307.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_307_Prop, nullptr));
			MemoryHandles_307.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_307_Prop, nullptr));
			MemoryHandles_307.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_2_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_307_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_307;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_307(ExtendedExecuteContext.Factory, DispatchFn_307->Factory);
			(*DispatchFn_307->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_307, Predicates_307);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_308(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_308 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_308);
			if (!ensureMsgf(DispatchFn_308 && DispatchFn_308->Factory && DispatchFn_308->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_308_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_308_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_308_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_308;
			MemoryHandles_308.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_308_Prop, nullptr));
			MemoryHandles_308.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_1_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_308_Prop, nullptr));
			MemoryHandles_308.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_2_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_308_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_308;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_308(ExtendedExecuteContext.Factory, DispatchFn_308->Factory);
			(*DispatchFn_308->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_308, Predicates_308);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_309(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_309 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_309);
			if (!ensureMsgf(DispatchFn_309 && DispatchFn_309->Factory && DispatchFn_309->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_309_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_309_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_309_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_309;
			MemoryHandles_309.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_309_Prop, nullptr));
			MemoryHandles_309.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_309_Prop, nullptr));
			MemoryHandles_309.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_2_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_309_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_309;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_309(ExtendedExecuteContext.Factory, DispatchFn_309->Factory);
			(*DispatchFn_309->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_309, Predicates_309);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_310(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_310 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_310);
			if (!ensureMsgf(DispatchFn_310 && DispatchFn_310->Factory && DispatchFn_310->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_310_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_310_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_310_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_310;
			MemoryHandles_310.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_310_Prop, nullptr));
			MemoryHandles_310.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_310_Prop, nullptr));
			MemoryHandles_310.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_2_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_310_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_310;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_310(ExtendedExecuteContext.Factory, DispatchFn_310->Factory);
			(*DispatchFn_310->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_310, Predicates_310);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_022
			static const FName DispatchName_311(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_311 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_311);
			if (!ensureMsgf(DispatchFn_311 && DispatchFn_311->Factory && DispatchFn_311->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_311_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_311_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_311_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_311;
			MemoryHandles_311.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Array_311_Prop, nullptr));
			MemoryHandles_311.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_1_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Index_311_Prop, nullptr));
			MemoryHandles_311.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_022_Element_311_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_311;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_311(ExtendedExecuteContext.Factory, DispatchFn_311->Factory);
			(*DispatchFn_311->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_311, Predicates_311);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArraySetAtIndex_016
			static const FName DispatchName_312(TEXT("DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector"));
			const FRigVMFunction* DispatchFn_312 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_312);
			if (!ensureMsgf(DispatchFn_312 && DispatchFn_312->Factory && DispatchFn_312->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetAtIndex::Array:TArray<FVector>,Index:int32,Element:FVector' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_312_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Array));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_312_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Index));
			static const FProperty* Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_312_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetAtIndex_016_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_312;
			MemoryHandles_312.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetAtIndex_016_Array_312_Prop, nullptr));
			MemoryHandles_312.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_LessEqual_B), Invoke_RigVMDispatch_ArraySetAtIndex_016_Index_312_Prop, nullptr));
			MemoryHandles_312.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetAtIndex_1_1_1_1_1_Element), Invoke_RigVMDispatch_ArraySetAtIndex_016_Element_312_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_312;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_312(ExtendedExecuteContext.Factory, DispatchFn_312->Factory);
			(*DispatchFn_312->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_312, Predicates_312);
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0064_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0066_True = [&]() -> ERigVMExecuteResult { 
		Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun = NAME_None;
		while(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_012
				static const FName DispatchName_319(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FVector>,Element:FVector,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_319 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_319);
				if (!ensureMsgf(DispatchFn_319 && DispatchFn_319->Factory && DispatchFn_319->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FVector>,Element:FVector,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_012_Array_319_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_012_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_012_Element_319_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_012_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_012_Index_319_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_012_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_012_Count_319_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_012_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_012_Ratio_319_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_012_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_012_BlockToRun_319_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_012_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_319;
				MemoryHandles_319.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArrayIterator_012_Array_319_Prop, nullptr));
				MemoryHandles_319.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Element), Invoke_RigVMDispatch_ArrayIterator_012_Element_319_Prop, nullptr));
				MemoryHandles_319.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Index), Invoke_RigVMDispatch_ArrayIterator_012_Index_319_Prop, nullptr));
				MemoryHandles_319.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Count), Invoke_RigVMDispatch_ArrayIterator_012_Count_319_Prop, nullptr));
				MemoryHandles_319.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Ratio), Invoke_RigVMDispatch_ArrayIterator_012_Ratio_319_Prop, nullptr));
				MemoryHandles_319.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_012_BlockToRun_319_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_319;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_319(ExtendedExecuteContext.Factory, DispatchFn_319->Factory);
				(*DispatchFn_319->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_319, Predicates_319);
			}
			if(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0069_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0067_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0069_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Count, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Index);
		URigVMNativized::Copy(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_1_Element, Resolve_PropertyPath_FTransform_Translation(Work.Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Transform__IO));
		FRigVMFunction_DebugTransformMutableNoSpace::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Transform__IO, Literals::Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Mode, Literals::Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Color, Literals::Control_Stack_at_Position_Set_Transform_1_Weight, Literals::Compute_Spline_Positions_RigVMFunction_DebugTransformMutableNoSpace_Scale, Literals::Control_Stack_at_Position_SpawnControl_1_OffsetTransform, Literals::Add_Null_Above_HierarchyGetParent_bDefaultParent, Literals::DrawTransforms_DebugTransformMutableItemSpace_DebugDrawSettings);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0290_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[290].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetNum_024
			static const FName DispatchName_329(TEXT("DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32"));
			const FRigVMFunction* DispatchFn_329 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_329);
			if (!ensureMsgf(DispatchFn_329 && DispatchFn_329->Factory && DispatchFn_329->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetNum_024_Array_329_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_024_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetNum_024_Num_329_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_024_Num));
			TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_329;
			MemoryHandles_329.Add(FRigVMMemoryHandle((uint8*)&(Array), Invoke_RigVMDispatch_ArrayGetNum_024_Array_329_Prop, nullptr));
			MemoryHandles_329.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_Num), Invoke_RigVMDispatch_ArrayGetNum_024_Num_329_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_329;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_329(ExtendedExecuteContext.Factory, DispatchFn_329->Factory);
			(*DispatchFn_329->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_329, Predicates_329);
		}
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0291_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[291].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetNum_024
			static const FName DispatchName_330(TEXT("DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32"));
			const FRigVMFunction* DispatchFn_330 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_330);
			if (!ensureMsgf(DispatchFn_330 && DispatchFn_330->Factory && DispatchFn_330->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetNum_024_Array_330_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_024_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetNum_024_Num_330_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_024_Num));
			TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_330;
			MemoryHandles_330.Add(FRigVMMemoryHandle((uint8*)&(Array), Invoke_RigVMDispatch_ArrayGetNum_024_Array_330_Prop, nullptr));
			MemoryHandles_330.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_2_Num), Invoke_RigVMDispatch_ArrayGetNum_024_Num_330_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_330;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_330(ExtendedExecuteContext.Factory, DispatchFn_330->Factory);
			(*DispatchFn_330->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_330, Predicates_330);
		}
		return ERigVMExecuteResult::Succeeded;
	};
	// {"BlockIndex":54,"LazyValueName":"False_258_2","NativeType":"int32","Operand":{"Direction":"Input","NativeType":"int32","Property":224,"Type":"Work"}}
	static const FProperty* Lazy_False_258_2_Property = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_LazyProperties, False_258_2));
	TRigVMNativizedLazyValue<int32> Lazy_False_258_2(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_Num, Lazy_False_258_2_Property, 54, [&]() -> ERigVMExecuteResult
	{
		return RunBlock_0054_False();
	});
	URigVMNativized::Copy(Literals::LocalVariableDefault__Compute_Spline_Positions_Positions, Value);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	if (RunBlock_0290_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigVMFunction_MathIntLessEqual::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_Num, Literals::Compute_Spline_Positions_LessEqual_B, Work.Compute_Spline_Positions_LessEqual_Result);
	URigVMNativized::Copy(Work.Compute_Spline_Positions_LessEqual_Result, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Condition);
	// Jump Forward: Nothing to do here
	{ // Dispatch: Invoke_RigVMDispatch_If_003
		static const FName DispatchName_258(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:int32,False:int32,Result:int32"));
		const FRigVMFunction* DispatchFn_258 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_258);
		if (!ensureMsgf(DispatchFn_258 && DispatchFn_258->Factory && DispatchFn_258->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:int32,False:int32,Result:int32' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_If_003_True_258_Property = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_If_003_True));
		static const FProperty* Invoke_RigVMDispatch_If_003_Condition_258_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_If_003_Condition));
		static const FProperty* Invoke_RigVMDispatch_If_003_Result_258_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_If_003_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_258;
		MemoryHandles_258.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Condition), Invoke_RigVMDispatch_If_003_Condition_258_Prop, nullptr));
		{
			TRigVMNativizedLazyValue<int32> LazyArg_258_1(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_True, Invoke_RigVMDispatch_If_003_True_258_Property);
			MemoryHandles_258.Add(LazyArg_258_1.GetMemoryHandle());
		}
		MemoryHandles_258.Add(Lazy_False_258_2.GetMemoryHandle());
		MemoryHandles_258.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Result), Invoke_RigVMDispatch_If_003_Result_258_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_258;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_258(ExtendedExecuteContext.Factory, DispatchFn_258->Factory);
		(*DispatchFn_258->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_258, Predicates_258);
	}
	{ // Dispatch: Invoke_RigVMDispatch_ArraySetNum_013
		static const FName DispatchName_259(TEXT("DISPATCH_RigVMDispatch_ArraySetNum::Array:TArray<FVector>,Num:int32"));
		const FRigVMFunction* DispatchFn_259 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_259);
		if (!ensureMsgf(DispatchFn_259 && DispatchFn_259->Factory && DispatchFn_259->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArraySetNum::Array:TArray<FVector>,Num:int32' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArraySetNum_013_Array_259_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetNum_013_Array));
		static const FProperty* Invoke_RigVMDispatch_ArraySetNum_013_Num_259_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArraySetNum_013_Num));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_259;
		MemoryHandles_259.Add(FRigVMMemoryHandle((uint8*)&(Value), Invoke_RigVMDispatch_ArraySetNum_013_Array_259_Prop, nullptr));
		MemoryHandles_259.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_Result), Invoke_RigVMDispatch_ArraySetNum_013_Num_259_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_259;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_259(ExtendedExecuteContext.Factory, DispatchFn_259->Factory);
		(*DispatchFn_259->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_259, Predicates_259);
	}
	Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun = NAME_None;
	while(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_010
		static const FName DispatchName_261(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_261 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_261);
		if (!ensureMsgf(DispatchFn_261 && DispatchFn_261->Factory && DispatchFn_261->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_010_Array_261_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_010_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_010_Element_261_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_010_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_010_Index_261_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_010_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_010_Count_261_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_010_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_010_Ratio_261_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_010_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_010_BlockToRun_261_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_010_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_261;
		MemoryHandles_261.Add(FRigVMMemoryHandle((uint8*)&(Array), Invoke_RigVMDispatch_ArrayIterator_010_Array_261_Prop, nullptr));
		MemoryHandles_261.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Element), Invoke_RigVMDispatch_ArrayIterator_010_Element_261_Prop, nullptr));
		MemoryHandles_261.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Index), Invoke_RigVMDispatch_ArrayIterator_010_Index_261_Prop, nullptr));
		MemoryHandles_261.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Count), Invoke_RigVMDispatch_ArrayIterator_010_Count_261_Prop, nullptr));
		MemoryHandles_261.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_Ratio), Invoke_RigVMDispatch_ArrayIterator_010_Ratio_261_Prop, nullptr));
		MemoryHandles_261.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_010_BlockToRun_261_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_261;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_261(ExtendedExecuteContext.Factory, DispatchFn_261->Factory);
		(*DispatchFn_261->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_261, Predicates_261);
	}
	if(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayIterator_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0055_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	if (RunBlock_0291_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	{ // Dispatch: Invoke_RigVMDispatch_CoreEquals_019
		static const FName DispatchName_271(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
		const FRigVMFunction* DispatchFn_271 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_271);
		if (!ensureMsgf(DispatchFn_271 && DispatchFn_271->Factory && DispatchFn_271->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_CoreEquals_019_A_271_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_019_A));
		static const FProperty* Invoke_RigVMDispatch_CoreEquals_019_B_271_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_019_B));
		static const FProperty* Invoke_RigVMDispatch_CoreEquals_019_Result_271_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_019_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_271;
		MemoryHandles_271.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_2_Num), Invoke_RigVMDispatch_CoreEquals_019_A_271_Prop, nullptr));
		MemoryHandles_271.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_LessEqual_B), Invoke_RigVMDispatch_CoreEquals_019_B_271_Prop, nullptr));
		MemoryHandles_271.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_Result), Invoke_RigVMDispatch_CoreEquals_019_Result_271_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_271;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_271(ExtendedExecuteContext.Factory, DispatchFn_271->Factory);
		(*DispatchFn_271->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_271, Predicates_271);
	}
	Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun = NAME_None;
	while(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_Result, Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun);
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0057_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0058_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	if (RunBlock_0291_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	{ // Dispatch: Invoke_RigVMDispatch_CoreEquals_019
		static const FName DispatchName_286(TEXT("DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool"));
		const FRigVMFunction* DispatchFn_286 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_286);
		if (!ensureMsgf(DispatchFn_286 && DispatchFn_286->Factory && DispatchFn_286->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_CoreEquals::A:int32,B:int32,Result:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_CoreEquals_019_A_286_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_019_A));
		static const FProperty* Invoke_RigVMDispatch_CoreEquals_019_B_286_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_019_B));
		static const FProperty* Invoke_RigVMDispatch_CoreEquals_019_Result_286_Prop = FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Compute_Spline_Positions_d49da7f6_83ec66cc_DispatchProperties, Invoke_RigVMDispatch_CoreEquals_019_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_286;
		MemoryHandles_286.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_2_Num), Invoke_RigVMDispatch_CoreEquals_019_A_286_Prop, nullptr));
		MemoryHandles_286.Add(FRigVMMemoryHandle((uint8*)&(Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArraySetAtIndex_2_Index), Invoke_RigVMDispatch_CoreEquals_019_B_286_Prop, nullptr));
		MemoryHandles_286.Add(FRigVMMemoryHandle((uint8*)&(Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_1_Result), Invoke_RigVMDispatch_CoreEquals_019_Result_286_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_286;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_286(ExtendedExecuteContext.Factory, DispatchFn_286->Factory);
		(*DispatchFn_286->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_286, Predicates_286);
	}
	Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	while(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_CoreEquals_1_Result, Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0060_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0061_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	if (RunBlock_0291_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	FRigVMFunction_MathIntGreater::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_DISPATCH_RigVMDispatch_ArrayGetNum_2_Num, Literals::Compute_Spline_Positions_DISPATCH_RigVMDispatch_If_True, Work.Compute_Spline_Positions_Greater_Result);
	Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun = NAME_None;
	while(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Work.Compute_Spline_Positions_Greater_Result, Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun);
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0063_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_1_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0064_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun = NAME_None;
	while(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Debug, Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun);
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0066_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.Compute_Spline_Positions_RigVMFunction_ControlFlowBranch_2_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0067_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	// Jump Forward: Nothing to do here
}

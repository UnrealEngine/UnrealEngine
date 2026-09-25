// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "Setup_Reverse_Foot_b3c5fedb_b85aad4f_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Setup_Reverse_Foot_b3c5fedb_b85aad4f_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for Setup_Reverse_Foot_b3c5fedb_b85aad4f. Safe to call multiple times.
void Setup_Reverse_Foot_b3c5fedb_b85aad4f_Literals::InitializeLiterals()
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

// Initializes work memory defaults for Setup_Reverse_Foot_b3c5fedb_b85aad4f. Safe to call multiple times.
void FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	Setup_Reverse_Foot_Get_Negative_Transform_1_Input__IO = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(0.000000,0.000000,0.000000));
	Setup_Reverse_Foot_If_Result = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(0.000000,0.000000,0.000000));
	Setup_Reverse_Foot_If_False__IO = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(0.000000,0.000000,0.000000));
	Setup_Reverse_Foot_Get_Negative_Transform_1_Output = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(0.000000,0.000000,0.000000));
	Setup_Reverse_Foot_SetTransform_1_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
	Setup_Reverse_Foot_ArrayGetAtIndex_2_Element.Name = TEXT("");
	Setup_Reverse_Foot_SetTransform_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_ArrayGetAtIndex_Element.Type = ERigElementType::None;
	Setup_Reverse_Foot_ArrayGetAtIndex_Element.Name = TEXT("");
	Setup_Reverse_Foot_SetTransform_2_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_ArrayGetAtIndex_1_Element.Type = ERigElementType::None;
	Setup_Reverse_Foot_ArrayGetAtIndex_1_Element.Name = TEXT("");
	Setup_Reverse_Foot_GetTransform_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_SetTransform_1_1_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_ArrayGetAtIndex_3_Element.Type = ERigElementType::None;
	Setup_Reverse_Foot_ArrayGetAtIndex_3_Element.Name = TEXT("");
	Setup_Reverse_Foot_GetTransform_2_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_GetTransform_1_CachedIndex.SetNum(1);
	Setup_Reverse_Foot_ArrayIterator_3_Element.Type = ERigElementType::None;
	Setup_Reverse_Foot_ArrayIterator_3_Element.Name = TEXT("");
	Setup_Reverse_Foot_ArrayIterator_3_BlockToRun = NAME_None;
	Setup_Reverse_Foot_If_Condition = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(176);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(6);
}

void FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_Get_Negative_Transform_1_Input__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_If_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_1_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_GetTransform_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_1_1_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_2_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_GetTransform_1_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_If_False__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_Get_Negative_Transform_1_Output);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_Value__IO);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_GetTransform_2_Transform);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_If_1_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayGetAtIndex_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayGetAtIndex_1_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_GetTransform_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_SetTransform_1_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayGetAtIndex_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_GetTransform_2_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_GetTransform_1_CachedIndex);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayIterator_3_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayIterator_3_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayIterator_3_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayIterator_3_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_MathIntSub_Result);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayGetNum_Num);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_ArrayIterator_3_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, Setup_Reverse_Foot_If_Condition);
	Get_Negative_Transform_e65ec51e_9c2f27c7_Work_390.GetUserDefinedDependencies(OutDependencies);
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRotator_Yaw(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Yaw(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRotator_Yaw(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Yaw;
	return Value_1;
}

const FQuat& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FName& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRotator_Pitch(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Pitch(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRotator_Pitch(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Pitch;
	return Value_1;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRotator_Roll(const FRotator& Value_0)
{ 
	return Resolve_PropertyPath_FRotator_Roll(*const_cast<FRotator*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRotator_Roll(FRotator& Value_0)
{ 
	double& Value_1 = Value_0.Roll;
	return Value_1;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FRigElementKey__2(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__2(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FRigElementKey__2(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[2];
	return Value_1;
}

const FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

// /ControlRigModules/Modules58/Foot.Foot_C:Setup Reverse Foot
FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_Execute()
{ 
	namespace Literals = Setup_Reverse_Foot_b3c5fedb_b85aad4f_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0052_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0054_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0055_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0174_RunInstructions;
	TFunction<ERigVMExecuteResult()> RunBlock_0175_RunInstructions;
	RunBlock_0052_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		// {"BlockIndex":54,"LazyValueName":"True_397_1","NativeType":"FTransform","Operand":{"Direction":"Input","NativeType":"FTransform","Property":303,"Type":"Work"}}
		static const FProperty* Lazy_True_397_1_Property = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_LazyProperties, True_397_1));
		TRigVMNativizedLazyValue<FTransform> Lazy_True_397_1(Work.Setup_Reverse_Foot_Get_Negative_Transform_1_Output, Lazy_True_397_1_Property, 54, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0054_True();
		});
		// {"BlockIndex":55,"LazyValueName":"False_397_2","NativeType":"FTransform","Operand":{"Direction":"Input","NativeType":"FTransform","Property":304,"Type":"Work"}}
		static const FProperty* Lazy_False_397_2_Property = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_LazyProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_LazyProperties, False_397_2));
		TRigVMNativizedLazyValue<FTransform> Lazy_False_397_2(Work.Setup_Reverse_Foot_If_False__IO, Lazy_False_397_2_Property, 55, [&]() -> ERigVMExecuteResult
		{ 
			return RunBlock_0055_False();
		});
		ExtendedExecuteContext.BeginLoopSlice(Work.Setup_Reverse_Foot_ArrayIterator_3_Count, Work.Setup_Reverse_Foot_ArrayIterator_3_Index);
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
			static const FName DispatchName_381(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_381 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_381);
			if (!ensureMsgf(DispatchFn_381 && DispatchFn_381->Factory && DispatchFn_381->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_381_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_381_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_381_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_381;
			MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(BK_Buffers), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_381_Prop, nullptr));
			MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_381_Prop, nullptr));
			MemoryHandles_381.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayGetAtIndex_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_381_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_381;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_381(ExtendedExecuteContext.Factory, DispatchFn_381->Factory);
			(*DispatchFn_381->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_381, Predicates_381);
		}
		if (const ERigVMExecuteResult BlockResult = RunBlock_0174_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_GetTransform_2_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_SetTransform_Value__IO));
		URigVMNativized::Copy(Negative_Side, Work.Setup_Reverse_Foot_If_Condition);
		// Jump Forward: Nothing to do here
		{ // Dispatch: Invoke_RigVMDispatch_If_006
			static const FName DispatchName_397(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FTransform,False:FTransform,Result:FTransform"));
			const FRigVMFunction* DispatchFn_397 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_397);
			if (!ensureMsgf(DispatchFn_397 && DispatchFn_397->Factory && DispatchFn_397->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FTransform,False:FTransform,Result:FTransform' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_If_006_Condition_397_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_If_006_Condition));
			static const FProperty* Invoke_RigVMDispatch_If_006_Result_397_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_If_006_Result));
			TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_397;
			MemoryHandles_397.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_If_Condition), Invoke_RigVMDispatch_If_006_Condition_397_Prop, nullptr));
			MemoryHandles_397.Add(Lazy_True_397_1.GetMemoryHandle());
			MemoryHandles_397.Add(Lazy_False_397_2.GetMemoryHandle());
			MemoryHandles_397.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_If_Result), Invoke_RigVMDispatch_If_006_Result_397_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_397;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_397(ExtendedExecuteContext.Factory, DispatchFn_397->Factory);
			(*DispatchFn_397->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_397, Predicates_397);
		}
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_If_Result), Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_SetTransform_Value__IO));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_If_Result), Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_SetTransform_Value__IO));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_ArrayGetAtIndex_2_Element, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Setup_Reverse_Foot_SetTransform_Value__IO, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_SetTransform_CachedIndex));
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
			static const FName DispatchName_401(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_401 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_401);
			if (!ensureMsgf(DispatchFn_401 && DispatchFn_401->Factory && DispatchFn_401->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_401_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_401_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_401_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_401;
			MemoryHandles_401.Add(FRigVMMemoryHandle((uint8*)&(BK_Controls), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_401_Prop, nullptr));
			MemoryHandles_401.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_401_Prop, nullptr));
			MemoryHandles_401.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayGetAtIndex_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_401_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_401;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_401(ExtendedExecuteContext.Factory, DispatchFn_401->Factory);
			(*DispatchFn_401->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_401, Predicates_401);
		}
		if (const ERigVMExecuteResult BlockResult = RunBlock_0174_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_GetTransform_2_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_SetTransform_2_Value__IO));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_If_Result), Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_SetTransform_2_Value__IO));
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_If_Result), Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_SetTransform_2_Value__IO));
		FRigUnit_SetTransform::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_ArrayGetAtIndex_Element, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Setup_Reverse_Foot_SetTransform_2_Value__IO, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_SetTransform_2_CachedIndex));
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0054_True = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0175_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_GetTransform_1_Transform), Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_Get_Negative_Transform_1_Input__IO));
		if (const ERigVMExecuteResult BlockResult = RunBlock_0175_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_GetTransform_1_Transform), Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_Get_Negative_Transform_1_Input__IO));
		FRigUnit_Get_Negative_Transform_e65ec51e_9c2f27c7::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_Get_Negative_Transform_1_Input__IO, Work.Setup_Reverse_Foot_Get_Negative_Transform_1_Output, Work.Get_Negative_Transform_e65ec51e_9c2f27c7_Work_390);
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0055_False = [&]() -> ERigVMExecuteResult { 
		if (const ERigVMExecuteResult BlockResult = RunBlock_0174_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_GetTransform_2_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_If_False__IO));
		if (const ERigVMExecuteResult BlockResult = RunBlock_0175_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_GetTransform_1_Transform), Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_If_False__IO));
		if (const ERigVMExecuteResult BlockResult = RunBlock_0175_RunInstructions(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
		URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_GetTransform_1_Transform), Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_If_False__IO));
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0174_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[174].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
			static const FName DispatchName_427(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_427 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_427);
			if (!ensureMsgf(DispatchFn_427 && DispatchFn_427->Factory && DispatchFn_427->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_427_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_427_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_427_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_427;
			MemoryHandles_427.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_427_Prop, nullptr));
			MemoryHandles_427.Add(FRigVMMemoryHandle((uint8*)&(Literals::Forward_Reverse_Foot_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_427_Prop, nullptr));
			MemoryHandles_427.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayGetAtIndex_3_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_427_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_427;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_427(ExtendedExecuteContext.Factory, DispatchFn_427->Factory);
			(*DispatchFn_427->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_427, Predicates_427);
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_ArrayGetAtIndex_3_Element, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Setup_Reverse_Foot_GetTransform_2_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_GetTransform_2_CachedIndex));
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0175_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[175].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_ArrayIterator_3_Element, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Setup_Reverse_Foot_GetTransform_1_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_GetTransform_1_CachedIndex));
		return ERigVMExecuteResult::Succeeded;
	};
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.Setup_Reverse_Foot_ArrayIterator_3_BlockToRun = NAME_None;
	while(Work.Setup_Reverse_Foot_ArrayIterator_3_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
		static const FName DispatchName_378(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_378 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_378);
		if (!ensureMsgf(DispatchFn_378 && DispatchFn_378->Factory && DispatchFn_378->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_378_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_378_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_378_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_378_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_378_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_378_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_378;
		MemoryHandles_378.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayIterator_000_Array_378_Prop, nullptr));
		MemoryHandles_378.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_378_Prop, nullptr));
		MemoryHandles_378.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_378_Prop, nullptr));
		MemoryHandles_378.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_378_Prop, nullptr));
		MemoryHandles_378.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_378_Prop, nullptr));
		MemoryHandles_378.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayIterator_3_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_378_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_378;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_378(ExtendedExecuteContext.Factory, DispatchFn_378->Factory);
		(*DispatchFn_378->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_378, Predicates_378);
	}
	if(Work.Setup_Reverse_Foot_ArrayIterator_3_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0052_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	if (RunBlock_0174_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_GetTransform_2_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_SetTransform_1_1_Value__IO));
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetNum_019
		static const FName DispatchName_412(TEXT("DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32"));
		const FRigVMFunction* DispatchFn_412 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_412);
		if (!ensureMsgf(DispatchFn_412 && DispatchFn_412->Factory && DispatchFn_412->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetNum::Array:TArray<FRigElementKey>,Num:int32' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetNum_019_Array_412_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_019_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetNum_019_Num_412_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetNum_019_Num));
		TArray<FRigVMMemoryHandle, TInlineAllocator<2>> MemoryHandles_412;
		MemoryHandles_412.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetNum_019_Array_412_Prop, nullptr));
		MemoryHandles_412.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayGetNum_Num), Invoke_RigVMDispatch_ArrayGetNum_019_Num_412_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_412;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_412(ExtendedExecuteContext.Factory, DispatchFn_412->Factory);
		(*DispatchFn_412->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_412, Predicates_412);
	}
	FRigVMFunction_MathIntSub::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_ArrayGetNum_Num, Literals::Forward_Reverse_Foot_MathIntSub_B, Work.Setup_Reverse_Foot_MathIntSub_Result);
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_002
		static const FName DispatchName_414(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_414 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_414);
		if (!ensureMsgf(DispatchFn_414 && DispatchFn_414->Factory && DispatchFn_414->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_414_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_414_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_414_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_414;
		MemoryHandles_414.Add(FRigVMMemoryHandle((uint8*)&(Bones), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Array_414_Prop, nullptr));
		MemoryHandles_414.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_MathIntSub_Result), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Index_414_Prop, nullptr));
		MemoryHandles_414.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_ArrayGetAtIndex_1_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_002_Element_414_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_414;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_414(ExtendedExecuteContext.Factory, DispatchFn_414->Factory);
		(*DispatchFn_414->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_414, Predicates_414);
	}
	FRigUnit_GetTransform::StaticExecute(ExecuteContext, Work.Setup_Reverse_Foot_ArrayGetAtIndex_1_Element, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::LocalVariableDefault__Is_Right_Side_v2_is_on_right, Work.Setup_Reverse_Foot_GetTransform_Transform, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_GetTransform_CachedIndex));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_GetTransform_Transform), Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_SetTransform_1_1_Value__IO));
	{ // Dispatch: Invoke_RigVMDispatch_If_007
		static const FName DispatchName_417(TEXT("DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector"));
		const FRigVMFunction* DispatchFn_417 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_417);
		if (!ensureMsgf(DispatchFn_417 && DispatchFn_417->Factory && DispatchFn_417->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_If::Condition:bool,True:FVector,False:FVector,Result:FVector' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_If_007_True_417_Property = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_If_007_True));
		static const FProperty* Invoke_RigVMDispatch_If_007_False_417_Property = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_If_007_False));
		static const FProperty* Invoke_RigVMDispatch_If_007_Condition_417_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_If_007_Condition));
		static const FProperty* Invoke_RigVMDispatch_If_007_Result_417_Prop = FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_Setup_Reverse_Foot_b3c5fedb_b85aad4f_DispatchProperties, Invoke_RigVMDispatch_If_007_Result));
		TArray<FRigVMMemoryHandle, TInlineAllocator<4>> MemoryHandles_417;
		MemoryHandles_417.Add(FRigVMMemoryHandle((uint8*)&(Negative_Side), Invoke_RigVMDispatch_If_007_Condition_417_Prop, nullptr));
		{
			TRigVMNativizedLazyValue<FVector> LazyArg_417_1(Literals::Setup_Reverse_Foot_If_1_True, Invoke_RigVMDispatch_If_007_True_417_Property);
			MemoryHandles_417.Add(LazyArg_417_1.GetMemoryHandle());
		}
		{
			TRigVMNativizedLazyValue<FVector> LazyArg_417_2(Literals::Setup_Reverse_Foot_If_1_False, Invoke_RigVMDispatch_If_007_False_417_Property);
			MemoryHandles_417.Add(LazyArg_417_2.GetMemoryHandle());
		}
		MemoryHandles_417.Add(FRigVMMemoryHandle((uint8*)&(Work.Setup_Reverse_Foot_If_1_Result), Invoke_RigVMDispatch_If_007_Result_417_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_417;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_417(ExtendedExecuteContext.Factory, DispatchFn_417->Factory);
		(*DispatchFn_417->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_417, Predicates_417);
	}
	URigVMNativized::Copy(Work.Setup_Reverse_Foot_If_1_Result, Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_SetTransform_1_1_Value__IO));
	FRigUnit_SetTransform::StaticExecute(ExecuteContext, Roll_Buffer, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Setup_Reverse_Foot_SetTransform_1_1_Value__IO, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_SetTransform_1_1_CachedIndex));
	if (RunBlock_0174_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_GetTransform_2_Transform), Resolve_PropertyPath_FTransform_Rotation(Work.Setup_Reverse_Foot_SetTransform_1_Value__IO));
	URigVMNativized::Copy(Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_GetTransform_Transform), Resolve_PropertyPath_FTransform_Translation(Work.Setup_Reverse_Foot_SetTransform_1_Value__IO));
	URigVMNativized::Copy(Work.Setup_Reverse_Foot_If_1_Result, Resolve_PropertyPath_FTransform_Scale3D(Work.Setup_Reverse_Foot_SetTransform_1_Value__IO));
	FRigUnit_SetTransform::StaticExecute(ExecuteContext, Roll_Control, Literals::Is_Right_Side_v2_GetTransform_1_Space, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, Work.Setup_Reverse_Foot_SetTransform_1_Value__IO, Literals::Forward_Reverse_Foot_RigUnit_SetTransform_Weight, Literals::Is_Right_Side_v2_GetTransform_1_bInitial, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.Setup_Reverse_Foot_SetTransform_1_CachedIndex));
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	// Jump Forward: Nothing to do here
}

// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "FWD_Finger_51798390_cdff8cbe_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FWD_Finger_51798390_cdff8cbe_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for FWD_Finger_51798390_cdff8cbe. Safe to call multiple times.
void FWD_Finger_51798390_cdff8cbe_Literals::InitializeLiterals()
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

// Initializes work memory defaults for FWD_Finger_51798390_cdff8cbe. Safe to call multiple times.
void FRigUnit_FWD_Finger_51798390_cdff8cbe_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	FWD_Finger_At_Element.Type = ERigElementType::None;
	FWD_Finger_At_Element.Name = TEXT("");
	FWD_Finger_For_Each_Element.Type = ERigElementType::None;
	FWD_Finger_For_Each_Element.Name = TEXT("");
	FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Type = ERigElementType::None;
	FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element.Name = TEXT("");
	FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Element.Type = ERigElementType::None;
	FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Element.Name = TEXT("");
	FWD_Finger_HierarchyGetParent_2_CachedChild.SetNum(1);
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Value.Type = ERigElementType::Bone;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Value.Name = TEXT("");
	FWD_Finger_HierarchyGetParent_2_CachedParent.SetNum(1);
	FWD_Finger_HierarchyGetParent_2_Parent.Type = ERigElementType::Bone;
	FWD_Finger_HierarchyGetParent_2_Parent.Name = TEXT("");
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Value.Type = ERigElementType::Bone;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Value.Name = TEXT("");
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Value.Type = ERigElementType::Bone;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Value.Name = TEXT("");
	FWD_Finger_For_Each_BlockToRun = NAME_None;
	FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	FWD_Finger_Get_Module_Metadata_3_Found = false;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Found = false;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Found = false;
	FWD_Finger_Get_Module_Metadata_3_1_Found = false;
	FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Found = false;
	Frame.LazyBranchExecuteState.SetNumZeroed(167);
	Frame.SliceOffsetsPerCallable.SetNumZeroed(1);
}

void FRigUnit_FWD_Finger_51798390_cdff8cbe_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_At_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_Get_Module_Metadata_3_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_For_Each_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Element);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_HierarchyGetParent_2_CachedChild);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_Get_Module_Metadata_3_1_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_HierarchyGetParent_2_CachedParent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_FindItemsWithMetadataTag_1_Items);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_HierarchyGetParent_2_Parent);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Value);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Cache);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_For_Each_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_For_Each_Index);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_For_Each_Count);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_For_Each_Ratio);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_Get_Module_Metadata_3_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_Get_Module_Metadata_3_1_Found);
	URigVMNativized::CollectObjectReference(OutDependencies, FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Found);
	Parent_ab59ad2c_487d523a_Work_9.GetUserDefinedDependencies(OutDependencies);
	Parent_ab59ad2c_487d523a_Work_17.GetUserDefinedDependencies(OutDependencies);
	Parent_ab59ad2c_487d523a_Work_29.GetUserDefinedDependencies(OutDependencies);
}

const FName& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FQuat& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.MirrorAxis_31_E98ECC694A393A4B61254D90307E93E4;
	return Value_1;
}

const double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const bool& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

bool& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	bool& Value_1 = Value_0.OverrideColor_48_B66DF4FA48702C6E2BA8819401DE84AD;
	return Value_1;
}

const FLinearColor& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_R(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_R(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_R(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.R;
	return Value_1;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_G(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_G(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_G(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.G;
	return Value_1;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_B(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_B(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_B(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.B;
	return Value_1;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_A(const FLinearColor& Value_0)
{ 
	return Resolve_PropertyPath_FLinearColor_A(*const_cast<FLinearColor*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FLinearColor_A(FLinearColor& Value_0)
{ 
	float& Value_1 = Value_0.A;
	return Value_1;
}

const FLinearColor& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	float& Value_2 = Value_1.A;
	return Value_2;
}

const FLinearColor& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_R(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.R;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_G(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.G;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_B(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.B;
	return Value_2;
}

const float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

float& FRigUnit_FWD_Finger_51798390_cdff8cbe::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A_A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	float& Value_2 = Value_1.A;
	return Value_2;
}

// /ControlRigModules/Modules58/Finger.Finger_C:FWD Finger
FRigUnit_FWD_Finger_51798390_cdff8cbe_Execute()
{ 
	namespace Literals = FWD_Finger_51798390_cdff8cbe_Literals;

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
	TFunction<ERigVMExecuteResult()> RunBlock_0000_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0002_True;
	TFunction<ERigVMExecuteResult()> RunBlock_0003_False;
	TFunction<ERigVMExecuteResult()> RunBlock_0005_ExecuteContext;
	TFunction<ERigVMExecuteResult()> RunBlock_0166_RunInstructions;
	RunBlock_0000_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Count, Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Index);
		{ // Dispatch: Invoke_RigDispatch_GetMetadata_002
			static const FName DispatchName_8(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
			const FRigVMFunction* DispatchFn_8 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_8);
			if (!ensureMsgf(DispatchFn_8 && DispatchFn_8->Factory && DispatchFn_8->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_Item_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Item));
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_Name_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Name));
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_NameSpace_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_Cache_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Cache));
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_Default_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Default));
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_Value_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Value));
			static const FProperty* Invoke_RigDispatch_GetMetadata_002_Found_8_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_8;
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Element), Invoke_RigDispatch_GetMetadata_002_Item_8_Prop, nullptr));
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Name), Invoke_RigDispatch_GetMetadata_002_Name_8_Prop, nullptr));
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetMetadata_002_NameSpace_8_Prop, nullptr));
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Cache), Invoke_RigDispatch_GetMetadata_002_Cache_8_Prop, nullptr));
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Default), Invoke_RigDispatch_GetMetadata_002_Default_8_Prop, nullptr));
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Value), Invoke_RigDispatch_GetMetadata_002_Value_8_Prop, nullptr));
			MemoryHandles_8.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Found), Invoke_RigDispatch_GetMetadata_002_Found_8_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_8;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_8(ExtendedExecuteContext.Factory, DispatchFn_8->Factory);
			(*DispatchFn_8->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_8, Predicates_8);
		}
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Value, Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Element, Work.Parent_ab59ad2c_487d523a_Work_9);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0002_True = [&]() -> ERigVMExecuteResult { 
		{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
			static const FName DispatchName_22(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
			const FRigVMFunction* DispatchFn_22 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_22);
			if (!ensureMsgf(DispatchFn_22 && DispatchFn_22->Factory && DispatchFn_22->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_22_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_22_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_22_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_22_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_22_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_22;
			MemoryHandles_22.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_22_Prop, nullptr));
			MemoryHandles_22.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_22_Prop, nullptr));
			MemoryHandles_22.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_22_Prop, nullptr));
			MemoryHandles_22.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_Get_Module_Metadata_3_1_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_22_Prop, nullptr));
			MemoryHandles_22.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_Get_Module_Metadata_3_1_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_22_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_22;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_22(ExtendedExecuteContext.Factory, DispatchFn_22->Factory);
			(*DispatchFn_22->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_22, Predicates_22);
		}
		Work.FWD_Finger_For_Each_BlockToRun = NAME_None;
		while(Work.FWD_Finger_For_Each_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
		{
			{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
				static const FName DispatchName_24(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
				const FRigVMFunction* DispatchFn_24 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_24);
				if (!ensureMsgf(DispatchFn_24 && DispatchFn_24->Factory && DispatchFn_24->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return ERigVMExecuteResult::Failed;
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_24_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_24_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_24_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_24_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_24_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
				static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_24_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
				TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_24;
				MemoryHandles_24.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_Get_Module_Metadata_3_1_Value), Invoke_RigVMDispatch_ArrayIterator_000_Array_24_Prop, nullptr));
				MemoryHandles_24.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_For_Each_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_24_Prop, nullptr));
				MemoryHandles_24.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_For_Each_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_24_Prop, nullptr));
				MemoryHandles_24.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_For_Each_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_24_Prop, nullptr));
				MemoryHandles_24.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_For_Each_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_24_Prop, nullptr));
				MemoryHandles_24.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_For_Each_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_24_Prop, nullptr));
				FRigVMPredicateBranchArray Predicates_24;
				TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_24(ExtendedExecuteContext.Factory, DispatchFn_24->Factory);
				(*DispatchFn_24->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_24, Predicates_24);
			}
			if(Work.FWD_Finger_For_Each_BlockToRun == FLazyName(TEXT("ExecuteContext")))
			{ 
				if (const ERigVMExecuteResult BlockResult = RunBlock_0005_ExecuteContext(); BlockResult != ERigVMExecuteResult::Succeeded) return BlockResult;
			}
		}
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0003_False = [&]() -> ERigVMExecuteResult { 
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0005_ExecuteContext = [&]() -> ERigVMExecuteResult { 
		ExtendedExecuteContext.BeginLoopSlice(Work.FWD_Finger_For_Each_Count, Work.FWD_Finger_For_Each_Index);
		{ // Dispatch: Invoke_RigDispatch_GetModuleMetadata_004
			static const FName DispatchName_27(TEXT("DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool"));
			const FRigVMFunction* DispatchFn_27 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_27);
			if (!ensureMsgf(DispatchFn_27 && DispatchFn_27->Factory && DispatchFn_27->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetModuleMetadata::Name:FName,NameSpace:ERigMetaDataNameSpace,Default:TArray<FRigElementKey>,Value:TArray<FRigElementKey>,Found:bool' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Name_27_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Name));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_27_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_NameSpace));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Default_27_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Default));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Value_27_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Value));
			static const FProperty* Invoke_RigDispatch_GetModuleMetadata_004_Found_27_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetModuleMetadata_004_Found));
			TArray<FRigVMMemoryHandle, TInlineAllocator<5>> MemoryHandles_27;
			MemoryHandles_27.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_Name), Invoke_RigDispatch_GetModuleMetadata_004_Name_27_Prop, nullptr));
			MemoryHandles_27.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetModuleMetadata_004_NameSpace_27_Prop, nullptr));
			MemoryHandles_27.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_Get_Module_Metadata_3_1_Default), Invoke_RigDispatch_GetModuleMetadata_004_Default_27_Prop, nullptr));
			MemoryHandles_27.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_Get_Module_Metadata_3_Value), Invoke_RigDispatch_GetModuleMetadata_004_Value_27_Prop, nullptr));
			MemoryHandles_27.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_Get_Module_Metadata_3_Found), Invoke_RigDispatch_GetModuleMetadata_004_Found_27_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_27;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_27(ExtendedExecuteContext.Factory, DispatchFn_27->Factory);
			(*DispatchFn_27->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_27, Predicates_27);
		}
		{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_003
			static const FName DispatchName_28(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
			const FRigVMFunction* DispatchFn_28 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_28);
			if (!ensureMsgf(DispatchFn_28 && DispatchFn_28->Factory && DispatchFn_28->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return ERigVMExecuteResult::Failed;
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_28_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_28_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index));
			static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_28_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element));
			TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_28;
			MemoryHandles_28.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_Get_Module_Metadata_3_Value), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_28_Prop, nullptr));
			MemoryHandles_28.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_For_Each_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_28_Prop, nullptr));
			MemoryHandles_28.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_At_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_28_Prop, nullptr));
			FRigVMPredicateBranchArray Predicates_28;
			TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_28(ExtendedExecuteContext.Factory, DispatchFn_28->Factory);
			(*DispatchFn_28->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_28, Predicates_28);
		}
		FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.FWD_Finger_For_Each_Element, Work.FWD_Finger_At_Element, Work.Parent_ab59ad2c_487d523a_Work_29);
		ExtendedExecuteContext.EndLoopSlice();
		// Jump Backward: Nothing to do here
		return ERigVMExecuteResult::Succeeded;
	};
	RunBlock_0166_RunInstructions = [&]() -> ERigVMExecuteResult { 
		if (!Work.Frame.LazyBranchExecuteState[166].RequiresExecute(ExtendedExecuteContext.GetSliceHash(), ExtendedExecuteContext.GetHashForLazyBranch()))
		{ 
			return ERigVMExecuteResult::Succeeded;
		}
		FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::FWD_Finger_FindItemsWithMetadataTag_1_Tag, Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace, Work.FWD_Finger_FindItemsWithMetadataTag_1_Items);
		return ERigVMExecuteResult::Succeeded;
	};
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	if (RunBlock_0166_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun = NAME_None;
	while(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	{ // Dispatch: Invoke_RigVMDispatch_ArrayIterator_000
		static const FName DispatchName_5(TEXT("DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName"));
		const FRigVMFunction* DispatchFn_5 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_5);
		if (!ensureMsgf(DispatchFn_5 && DispatchFn_5->Factory && DispatchFn_5->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayIterator::Array:TArray<FRigElementKey>,Element:FRigElementKey,Index:int32,Count:int32,Ratio:float,BlockToRun:FName' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Array_5_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Element_5_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Element));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Index_5_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Count_5_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Count));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_Ratio_5_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_Ratio));
		static const FProperty* Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_5_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun));
		TArray<FRigVMMemoryHandle, TInlineAllocator<6>> MemoryHandles_5;
		MemoryHandles_5.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_FindItemsWithMetadataTag_1_Items), Invoke_RigVMDispatch_ArrayIterator_000_Array_5_Prop, nullptr));
		MemoryHandles_5.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Element), Invoke_RigVMDispatch_ArrayIterator_000_Element_5_Prop, nullptr));
		MemoryHandles_5.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Index), Invoke_RigVMDispatch_ArrayIterator_000_Index_5_Prop, nullptr));
		MemoryHandles_5.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Count), Invoke_RigVMDispatch_ArrayIterator_000_Count_5_Prop, nullptr));
		MemoryHandles_5.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_Ratio), Invoke_RigVMDispatch_ArrayIterator_000_Ratio_5_Prop, nullptr));
		MemoryHandles_5.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun), Invoke_RigVMDispatch_ArrayIterator_000_BlockToRun_5_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_5;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_5(ExtendedExecuteContext.Factory, DispatchFn_5->Factory);
		(*DispatchFn_5->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_5, Predicates_5);
	}
	if(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayIterator_2_BlockToRun == FLazyName(TEXT("ExecuteContext")))
	{
		if (RunBlock_0000_ExecuteContext() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	if (RunBlock_0166_RunInstructions() != ERigVMExecuteResult::Succeeded) return;
	{ // Dispatch: Invoke_RigVMDispatch_ArrayGetAtIndex_003
		static const FName DispatchName_13(TEXT("DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey"));
		const FRigVMFunction* DispatchFn_13 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_13);
		if (!ensureMsgf(DispatchFn_13 && DispatchFn_13->Factory && DispatchFn_13->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigVMDispatch_ArrayGetAtIndex::Array:TArray<FRigElementKey>,Index:int32,Element:FRigElementKey' not found or invalid"))) return;
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_13_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_13_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index));
		static const FProperty* Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_13_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element));
		TArray<FRigVMMemoryHandle, TInlineAllocator<3>> MemoryHandles_13;
		MemoryHandles_13.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_FindItemsWithMetadataTag_1_Items), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Array_13_Prop, nullptr));
		MemoryHandles_13.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Index), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Index_13_Prop, nullptr));
		MemoryHandles_13.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element), Invoke_RigVMDispatch_ArrayGetAtIndex_003_Element_13_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_13;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_13(ExtendedExecuteContext.Factory, DispatchFn_13->Factory);
		(*DispatchFn_13->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_13, Predicates_13);
	}
	{ // Dispatch: Invoke_RigDispatch_GetMetadata_002
		static const FName DispatchName_14(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* DispatchFn_14 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_14);
		if (!ensureMsgf(DispatchFn_14 && DispatchFn_14->Factory && DispatchFn_14->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Item_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Item));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Name_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Name));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_NameSpace_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Cache_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Cache));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Default_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Default));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Value_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Value));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Found_14_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_14;
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element), Invoke_RigDispatch_GetMetadata_002_Item_14_Prop, nullptr));
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Name), Invoke_RigDispatch_GetMetadata_002_Name_14_Prop, nullptr));
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetMetadata_002_NameSpace_14_Prop, nullptr));
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Cache), Invoke_RigDispatch_GetMetadata_002_Cache_14_Prop, nullptr));
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Default), Invoke_RigDispatch_GetMetadata_002_Default_14_Prop, nullptr));
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Value), Invoke_RigDispatch_GetMetadata_002_Value_14_Prop, nullptr));
		MemoryHandles_14.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Found), Invoke_RigDispatch_GetMetadata_002_Found_14_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_14;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_14(ExtendedExecuteContext.Factory, DispatchFn_14->Factory);
		(*DispatchFn_14->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_14, Predicates_14);
	}
	{ // Dispatch: Invoke_RigDispatch_GetMetadata_002
		static const FName DispatchName_15(TEXT("DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool"));
		const FRigVMFunction* DispatchFn_15 = ExtendedExecuteContext.FindDispatchFunction(DispatchName_15);
		if (!ensureMsgf(DispatchFn_15 && DispatchFn_15->Factory && DispatchFn_15->FunctionPtr, TEXT("Dispatch function 'DISPATCH_RigDispatch_GetMetadata::Item:FRigElementKey,Name:FName,NameSpace:ERigMetaDataNameSpace,Cache:FCachedRigElement,Default:FRigElementKey,Value:FRigElementKey,Found:bool' not found or invalid"))) return;
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Item_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Item));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Name_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Name));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_NameSpace_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_NameSpace));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Cache_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Cache));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Default_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Default));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Value_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Value));
		static const FProperty* Invoke_RigDispatch_GetMetadata_002_Found_15_Prop = FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FRigUnit_FWD_Finger_51798390_cdff8cbe_DispatchProperties, Invoke_RigDispatch_GetMetadata_002_Found));
		TArray<FRigVMMemoryHandle, TInlineAllocator<7>> MemoryHandles_15;
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigVMDispatch_ArrayGetAtIndex_2_Element), Invoke_RigDispatch_GetMetadata_002_Item_15_Prop, nullptr));
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Name), Invoke_RigDispatch_GetMetadata_002_Name_15_Prop, nullptr));
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_FindItemsWithMetadataTag_1_NameSpace), Invoke_RigDispatch_GetMetadata_002_NameSpace_15_Prop, nullptr));
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Cache), Invoke_RigDispatch_GetMetadata_002_Cache_15_Prop, nullptr));
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Literals::FWD_Finger_DISPATCH_RigDispatch_GetMetadata_Default), Invoke_RigDispatch_GetMetadata_002_Default_15_Prop, nullptr));
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Value), Invoke_RigDispatch_GetMetadata_002_Value_15_Prop, nullptr));
		MemoryHandles_15.Add(FRigVMMemoryHandle((uint8*)&(Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Found), Invoke_RigDispatch_GetMetadata_002_Found_15_Prop, nullptr));
		FRigVMPredicateBranchArray Predicates_15;
		TGuardValue<const FRigVMDispatchFactory*> FactoryGuard_15(ExtendedExecuteContext.Factory, DispatchFn_15->Factory);
		(*DispatchFn_15->FunctionPtr)(ExtendedExecuteContext, MemoryHandles_15, Predicates_15);
	}
	FRigUnit_HierarchyGetParent::StaticExecute(ExecuteContext, Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_1_Value, Literals::Parent_ProjectTransformToNewParent_bChildInitial, Work.FWD_Finger_HierarchyGetParent_2_Parent, URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_Finger_HierarchyGetParent_2_CachedChild), URigVMNativized::GetOperandSlice(ExtendedExecuteContext, Work.FWD_Finger_HierarchyGetParent_2_CachedParent));
	FRigUnit_Parent_ab59ad2c_487d523a::StaticExecute(ExecuteContext, Work.FWD_Finger_DISPATCH_RigDispatch_GetMetadata_2_Value, Work.FWD_Finger_HierarchyGetParent_2_Parent, Work.Parent_ab59ad2c_487d523a_Work_17);
	FRigVMFunction_Sequence::StaticExecute(ExecuteContext);
	Work.FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun = NAME_None;
	while(Work.FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun != FRigVMStruct::ControlFlowCompletedName)
	{
	FRigVMFunction_ControlFlowBranch::StaticExecute(ExecuteContext, Attach_Skeleton, Work.FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun);
	if(Work.FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("True")))
	{
		if (RunBlock_0002_True() != ERigVMExecuteResult::Succeeded) return;
	}
	if(Work.FWD_Finger_RigVMFunction_ControlFlowBranch_1_BlockToRun == FLazyName(TEXT("False")))
	{
		if (RunBlock_0003_False() != ERigVMExecuteResult::Succeeded) return;
	}
	}
	// Jump Forward: Nothing to do here
}

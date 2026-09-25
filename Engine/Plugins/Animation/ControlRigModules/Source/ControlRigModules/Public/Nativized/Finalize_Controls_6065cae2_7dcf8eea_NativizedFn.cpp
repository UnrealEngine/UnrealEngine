// Copyright Epic Games, Inc. All Rights Reserved.

// THIS FILE HAS BEEN AUTO-GENERATED. PLEASE DO NOT MANUALLY EDIT THIS FILE FURTHER.


#include "Finalize_Controls_6065cae2_7dcf8eea_NativizedFn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Finalize_Controls_6065cae2_7dcf8eea_NativizedFn)

#include "Templates/Function.h"

// Initializes literal values for Finalize_Controls_6065cae2_7dcf8eea. Safe to call multiple times.
void Finalize_Controls_6065cae2_7dcf8eea_Literals::InitializeLiterals()
{
	if (bLiteralsInitialized) return;
	bLiteralsInitialized = true;

	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.InitialSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.bUsePreferredRotationOrder = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.PreferredRotationOrder = EEulerRotationOrder::YZX;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationX.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationX.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationY.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationY.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationZ.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitTranslationZ.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitPitch.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitPitch.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitYaw.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitYaw.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitRoll.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitRoll.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleX.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleX.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleY.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleY.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleZ.bMinimum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.LimitScaleZ.bMaximum = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.MinValue.Location = FVector(-100.000000,-100.000000,-100.000000);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.MinValue.Rotation = FRotator(-180.000000,-180.000000,-180.000000);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.MinValue.Scale = FVector(0.000000,0.000000,0.000000);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.MaxValue.Location = FVector(100.000000,100.000000,100.000000);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.MaxValue.Rotation = FRotator(180.000000,180.000000,180.000000);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.MaxValue.Scale = FVector(10.000000,10.000000,10.000000);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Limits.bDrawLimits = true;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Shape.bVisible = true;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Shape.Name = TEXT("Default");
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Shape.Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Shape.Transform = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Proxy.bIsProxy = false;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Proxy.DrivenControls.Reset();
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.Proxy.ShapeVisibility = ERigControlVisibility::BasedOnSelection;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.FilteredChannels.Reset();
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.DisplayName = TEXT("");
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.bSelectable = true;
	CONSTR_Shoulder_Control_Stack_at_Item_1_Secondary_Settings.LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AdvancedSettings.DebugSettings.bEnabled = false;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AdvancedSettings.DebugSettings.Scale = 10.000000f;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AdvancedSettings.DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AdvancedSettings.RotationOrderForFilter = EEulerRotationOrder::XZY;
	Orient_Bones_AimBoneMath_DebugSettings.bEnabled = false;
	Orient_Bones_AimBoneMath_DebugSettings.Scale = 10.000000f;
	Orient_Bones_AimBoneMath_DebugSettings.WorldOffset = FTransform(FQuat(0.000000,0.000000,0.000000,1.000000), FVector(0.000000,0.000000,0.000000), FVector(1.000000,1.000000,1.000000));
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_WorldUp.Target = FVector(0.000000,0.000000,1.000000);
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_WorldUp.Kind = EControlRigVectorKind::Direction;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_WorldUp.Space.Type = ERigElementType::None;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_WorldUp.Space.Name = TEXT("");
	CONSTR_Shoulder_If_True = FVector(-1.000000,-1.000000,-1.000000);
	CONSTR_Shoulder_If_False = FVector(1.000000,1.000000,1.000000);
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_AimAxis = FVector(1.000000,0.000000,0.000000);
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_UpAxis = FVector(0.000000,0.000000,1.000000);
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_Connector.Type = ERigElementType::Connector;
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_Connector.Name = TEXT("Chest Bone");
	FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_Default.Type = ERigElementType::Bone;
	FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_Default.Name = TEXT("");
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_Parents.SetNum(1);
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Color = FLinearColor(1.000000f,0.000000f,0.000000f,1.000000f);
	LocalVariableDefault__Control_Stack_at_Position_the_control.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_control.Name = TEXT("");
	LocalVariableDefault__Control_Stack_at_Position_the_null.Type = ERigElementType::None;
	LocalVariableDefault__Control_Stack_at_Position_the_null.Name = TEXT("");
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Color = FLinearColor(1.000000f,1.000000f,1.000000f,1.000000f);
	Create_Arm_Sockets_HierarchyAddSocket_1_Parent.Type = ERigElementType::Bone;
	Create_Arm_Sockets_HierarchyAddSocket_1_Parent.Name = TEXT("hand_l");
	LocalVariableDefault__CONSTR_Shoulder_Clavicle_Ctrl.Type = ERigElementType::None;
	LocalVariableDefault__CONSTR_Shoulder_Clavicle_Ctrl.Name = TEXT("");
	Create_Arm_Sockets_Create_Socket_at_Metadata_2_Description = TEXT("Place the arm module here . . .");
	LocalVariableDefault__Find_first_in_Hierarchy_found_item.Type = ERigElementType::None;
	LocalVariableDefault__Find_first_in_Hierarchy_found_item.Name = TEXT("");
	CONSTR_Shoulder_GetTransformItemArray_Items.SetNum(2);
	Create_Arm_Sockets_Find_first_in_Hierarchy_0_Search_for.SetNum(1);
	Create_Arm_Sockets_Find_first_in_Hierarchy_0_Search_for[0] = TEXT("hand");
	ConstructionGraph___ResolveConnector_5_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___ResolveConnector_5_Connector.Name = TEXT("Parent Control");
	LocalVariableDefault__CONSTR_Shoulder_Clavicle_Rig_Bone.Type = ERigElementType::None;
	LocalVariableDefault__CONSTR_Shoulder_Clavicle_Rig_Bone.Name = TEXT("");
	ConstructionGraph___ResolveConnector_1_Connector.Type = ERigElementType::Connector;
	ConstructionGraph___ResolveConnector_1_Connector.Name = TEXT("Shoulder Primary");
	FWD_Shoulder_RigUnit_GetBoolAnimationChannel_Channel = TEXT("Shoulder Control");
	CONSTR_Shoulder_Control_Stack_at_Item_1_Control_Suffix = TEXT("_ctrl");
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_Module_Metadata_Name = TEXT("Chest Space Null");
	Create_Arm_Sockets_Create_Socket_at_Metadata_2_Name = TEXT("hand_l_socket");
	FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_Name = TEXT("Null");
	Orient_Bones_DISPATCH_RigDispatch_SetMetadata_Name = TEXT("Orig Parent");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_2_Name = TEXT("Bottom Null");
	Color_Module_Controls_Get_Module_Metadata_4_1_Name = TEXT("Mirror Axis");
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_3_2_Name = TEXT("FK Parent");
	Control_Stack_at_Position_Concat_2_B = TEXT("_sec");
	Create_Arm_Sockets_Concat_1_B = TEXT("_socket");
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_1_Name = TEXT("Clavicle Bone");
	Control_Stack_at_Position_DISPATCH_RigDispatch_SetMetadata_1_Name = TEXT("Secondary");
	Add_Null_Above_Replace_New = NAME_None;
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_Name = TEXT("Shoulder Bone");
	Create_Bone_Chain_Concat_Concat_B = TEXT("_");
	Create_Bone_Chain_Concat_1_Concat_3_B = NAME_None;
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_2_Name = TEXT("Shoulder Rig Bone");
	Control_Stack_at_Position_SetMetadataTag_Tag = TEXT("Controls");
	Create_Arm_Sockets_Create_Socket_at_Metadata_2_1_Metadata_Name = TEXT("hand_r");
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_3_2_1_Name = TEXT("Shoulder Translation Control");
	Create_Arm_Sockets_Create_Socket_at_Metadata_2_1_Name = TEXT("hand_r_socket");
	CONSTR_Shoulder_Control_Stack_at_Item_1_Null_Suffix = TEXT("_null");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_Name = TEXT("Color Center");
	Create_Arm_Sockets_Create_Socket_at_Metadata_2_Metadata_Name = TEXT("hand_l");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_1_Name = TEXT("Color left");
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_2_Name = TEXT("Color Right");
	CONSTR_Shoulder_Set_Metadata_1_Name = TEXT("Clavicle RigBone");
	Control_Stack_at_Item_DISPATCH_RigDispatch_SetMetadata_1_1_1_Name = TEXT("Item");
	Control_Stack_at_Position_Concat_1_1_B = TEXT("_ctrl_null");
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_3_2_2_Name = TEXT("Shoulder Rotation Control");
	ConstructionGraph___DISPATCH_RigDispatch_SetModuleMetadata_1_1_Name = TEXT("Clavicle Rig Bone");
	RigVMModel_Connector_Event_Graph___Connect_to_Module_Metadata_1_1_Module_Metadata_Name = TEXT("Chest Bone");
	CONSTR_Shoulder_Set_Metadata_Name = TEXT("Shoulder RigBone");
	CONSTR_Shoulder_Create_Bone_Chain_Optional_Suffix = TEXT("rig");
	ConstructionGraph___DISPATCH_RigDispatch_GetModuleMetadata_2_3_Name = TEXT("Control Size");
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_DebugDrawSettings.DepthPriority = SDPG_Foreground;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_DebugDrawSettings.Lifetime = -1.000000f;
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Scale = 15.000000f;
	Orient_Bones_Interpolate_T = 0.500000f;
	Parent_Set_Transform_Weight = 1.000000f;
	LocalVariable__FunctionLibrary___ColorizeControls_VariableNode_1_Value = -1.000000f;
	ColorizeControls_MathFloatIsNearlyZero_Tolerance = 0.001000f;
	Orient_Bones_DISPATCH_RigVMDispatch_CoreEquals_1_B = 3;
	Orient_Bones_DISPATCH_RigVMDispatch_ArrayGetAtIndex_3_1_Index = -1;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Scale = 10.000000f;
	Orient_Bones_Subtract_B = 1;
	Create_Bone_Chain_RigVMFunction_StringPadInteger_Digits = 2;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_Filter.bX = true;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_Filter.bY = true;
	FWD_Shoulder_AimConstraintLocalSpaceOffset_1_Filter.bZ = true;
	Orient_Bones_RigVMFunction_DebugTransformMutableNoSpace_Mode = ERigUnitDebugTransformMode::Point;
	Color_Module_Controls_DISPATCH_RigDispatch_GetModuleMetadata_NameSpace = ERigMetaDataNameSpace::Root;
	LocalVariableDefault__Is_Right_Side_v2_is_on_right = false;
	Axis_to_Bool_If_2_False = false;
	Create_Arm_Sockets_CollectionChildrenArray_TypeToSearch = ERigElementType::Bone;
	CONSTR_Shoulder_SpawnAnimationChannel_LayeredCombineMode = ERigControlLayeredCombineMode::Default;
	Control_Stack_at_Position_SpawnControl_OffsetSpace = ERigVMTransformSpace::LocalSpace;
	CONSTR_Shoulder_Create_Bone_Chain_Kind = EControlRigVectorKind::Direction;
	FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_NameSpace = ERigMetaDataNameSpace::Self;
	Orient_Bones_RigVMFunction_DebugTransformArrayMutableNoSpace_Mode = ERigUnitDebugTransformMode::Axes;
	Parent_Set_Transform_Space = ERigVMTransformSpace::GlobalSpace;
	Parent_Set_Transform_bInitial = false;
}

// Initializes work memory defaults for Finalize_Controls_6065cae2_7dcf8eea. Safe to call multiple times.
void FRigUnit_Finalize_Controls_6065cae2_7dcf8eea_Work::Initialize()
{
	if (bInitialized) return;
	bInitialized = true;

	Frame.SliceOffsetsPerCallable.SetNumZeroed(12);
}

void FRigUnit_Finalize_Controls_6065cae2_7dcf8eea_Work::GetUserDefinedDependencies(TArray<const UObject*>& OutDependencies) const
{
	URigVMNativized::CollectObjectReference(OutDependencies, Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	Scale_Module_Controls_08834c22_8d4cb142_Work_435.GetUserDefinedDependencies(OutDependencies);
	Color_Module_Controls_d3c16e96_6ff05409_Work_436.GetUserDefinedDependencies(OutDependencies);
}

const FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(const TArray<FConstraintParent>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FConstraintParent__0_Item(*const_cast<TArray<FConstraintParent>*>(&Value_0));
}

FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_TArray_FConstraintParent__0_Item(TArray<FConstraintParent>& Value_0)
{ 
	FConstraintParent& Value_1 = Value_0[0];
	FRigElementKey& Value_2 = Value_1.Item;
	return Value_2;
}

const FName& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigElementKey_Name(const FRigElementKey& Value_0)
{ 
	return Resolve_PropertyPath_FRigElementKey_Name(*const_cast<FRigElementKey*>(&Value_0));
}

FName& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigElementKey_Name(FRigElementKey& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D(*const_cast<FTransform*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	return Value_1;
}

const FQuat& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Rotation(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Rotation(*const_cast<FTransform*>(&Value_0));
}

FQuat& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Rotation(FTransform& Value_0)
{ 
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_1 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_0);
	return Value_1;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_AimItem_Target_Axis(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Axis;
	return Value_1;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_AimItem_Target_Target(FRigUnit_AimItem_Target& Value_0)
{ 
	FVector& Value_1 = Value_0.Target;
	return Value_1;
}

const EControlRigVectorKind& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(const FRigUnit_AimItem_Target& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(*const_cast<FRigUnit_AimItem_Target*>(&Value_0));
}

EControlRigVectorKind& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_AimItem_Target_Kind(FRigUnit_AimItem_Target& Value_0)
{ 
	EControlRigVectorKind& Value_1 = Value_0.Kind;
	return Value_1;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FVector_X(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_X(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FVector_X(FVector& Value_0)
{ 
	double& Value_1 = Value_0.X;
	return Value_1;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation_X(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FVector_Y(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Y(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FVector_Y(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Y;
	return Value_1;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FVector_Z(const FVector& Value_0)
{ 
	return Resolve_PropertyPath_FVector_Z(*const_cast<FVector*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FVector_Z(FVector& Value_0)
{ 
	double& Value_1 = Value_0.Z;
	return Value_1;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Translation_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Translation_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_1 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D_X(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_X(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D_X(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.X;
	return Value_2;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D_Y(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Y(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D_Y(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Y;
	return Value_2;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D_Z(const FTransform& Value_0)
{ 
	return Resolve_PropertyPath_FTransform_Scale3D_Z(*const_cast<FTransform*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FTransform_Scale3D_Z(FTransform& Value_0)
{ 
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_1 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_0);
	double& Value_2 = Value_1.Z;
	return Value_2;
}

const FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_TArray_FRigElementKey__0(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__0(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_TArray_FRigElementKey__0(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[0];
	return Value_1;
}

const FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_TArray_FRigElementKey__1(const TArray<FRigElementKey>& Value_0)
{ 
	return Resolve_PropertyPath_TArray_FRigElementKey__1(*const_cast<TArray<FRigElementKey>*>(&Value_0));
}

FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_TArray_FRigElementKey__1(TArray<FRigElementKey>& Value_0)
{ 
	FRigElementKey& Value_1 = Value_0[1];
	return Value_1;
}

const bool& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_bVisible(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_bVisible(*const_cast<FRigUnit_HierarchyAddControl_ShapeSettings*>(&Value_0));
}

bool& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_bVisible(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	bool& Value_1 = Value_0.bVisible;
	return Value_1;
}

const FName& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Name(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Name(*const_cast<FRigUnit_HierarchyAddControl_ShapeSettings*>(&Value_0));
}

FName& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Name(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	FName& Value_1 = Value_0.Name;
	return Value_1;
}

const FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Color(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Color(*const_cast<FRigUnit_HierarchyAddControl_ShapeSettings*>(&Value_0));
}

FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Color(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.Color;
	return Value_1;
}

const FQuat& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Rotation(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Rotation(*const_cast<FRigUnit_HierarchyAddControl_ShapeSettings*>(&Value_0));
}

FQuat& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Rotation(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	FTransform& Value_1 = Value_0.Transform;
	static const FProperty* TransformRotationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Rotation"));
	check(TransformRotationProperty);
	FQuat& Value_2 = *TransformRotationProperty->ContainerPtrToValuePtr<FQuat>(&Value_1);
	return Value_2;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Translation(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Translation(*const_cast<FRigUnit_HierarchyAddControl_ShapeSettings*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Translation(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	FTransform& Value_1 = Value_0.Transform;
	static const FProperty* TransformTranslationProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Translation"));
	check(TransformTranslationProperty);
	FVector& Value_2 = *TransformTranslationProperty->ContainerPtrToValuePtr<FVector>(&Value_1);
	return Value_2;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Scale3D(const FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Scale3D(*const_cast<FRigUnit_HierarchyAddControl_ShapeSettings*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControl_ShapeSettings_Transform_Scale3D(FRigUnit_HierarchyAddControl_ShapeSettings& Value_0)
{ 
	FTransform& Value_1 = Value_0.Transform;
	static const FProperty* TransformScaleProperty = TBaseStructure<FTransform>::Get()->FindPropertyByName(TEXT("Scale3D"));
	check(TransformScaleProperty);
	FVector& Value_2 = *TransformScaleProperty->ContainerPtrToValuePtr<FVector>(&Value_1);
	return Value_2;
}

const FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControlTransform_Settings_Proxy_DrivenControls_0(const FRigUnit_HierarchyAddControlTransform_Settings& Value_0)
{ 
	return Resolve_PropertyPath_FRigUnit_HierarchyAddControlTransform_Settings_Proxy_DrivenControls_0(*const_cast<FRigUnit_HierarchyAddControlTransform_Settings*>(&Value_0));
}

FRigElementKey& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FRigUnit_HierarchyAddControlTransform_Settings_Proxy_DrivenControls_0(FRigUnit_HierarchyAddControlTransform_Settings& Value_0)
{ 
	FRigUnit_HierarchyAddControl_ProxySettings& Value_1 = Value_0.Proxy;
	TArray<FRigElementKey>& Value_2 = Value_1.DrivenControls;
	FRigElementKey& Value_3 = Value_2[0];
	return Value_3;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.PrimaryBoneAxis_32_A8D183D54C3B1A8D026751905747D0A4;
	return Value_1;
}

const FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FVector& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FVector& Value_1 = Value_0.SecondaryAxis_51_19DF11944DF1AA369F1E73A6EBCEB38D;
	return Value_1;
}

const double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

double& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	double& Value_1 = Value_0.ControlSize_12_1266EFC440EAC0A0D120DC82EC6819EA;
	return Value_1;
}

const FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_LeftColor_3_60E0FC7C4964D6B4715715982DE2A283(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.LeftColor_3_60E0FC7C4964D6B4715715982DE2A283;
	return Value_1;
}

const FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.RightColor_5_67D706DE4B2A6BE69062AC809AB67FC7;
	return Value_1;
}

const FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(const FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	return Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(*const_cast<FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized*>(&Value_0));
}

FLinearColor& FRigUnit_Finalize_Controls_6065cae2_7dcf8eea::Resolve_PropertyPath_FModuleSettings_CenterColor_9_451815E74D067531F58F1481A1F1093A(FControlRigModules_ModuleSettings_667239A04102EC4466C71BB1ABE583FC_Nativized& Value_0)
{ 
	FLinearColor& Value_1 = Value_0.CenterColor_9_451815E74D067531F58F1481A1F1093A;
	return Value_1;
}

// /ControlRigModules/Modules58/Shoulder.Shoulder_C:Finalize Controls
FRigUnit_Finalize_Controls_6065cae2_7dcf8eea_Execute()
{ 
	namespace Literals = Finalize_Controls_6065cae2_7dcf8eea_Literals;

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
	FRigUnit_FindItemsWithMetadataTag::StaticExecute(ExecuteContext, Literals::Control_Stack_at_Position_SetMetadataTag_Tag, Literals::FWD_Shoulder_DISPATCH_RigDispatch_GetMetadata_NameSpace, Work.Finalize_Controls_FindItemsWithMetadataTag_3_Items);
	FRigUnit_Scale_Module_Controls_08834c22_8d4cb142::StaticExecute(ExecuteContext, Work.Finalize_Controls_FindItemsWithMetadataTag_3_Items, Local_Scale, Global_Scale, Work.Scale_Module_Controls_08834c22_8d4cb142_Work_435);
	FRigUnit_Color_Module_Controls_d3c16e96_6ff05409::StaticExecute(ExecuteContext, Work.Finalize_Controls_FindItemsWithMetadataTag_3_Items, Literals::Parent_Set_Transform_bInitial, LeftColor, RightColor, CenterColor, Work.Color_Module_Controls_d3c16e96_6ff05409_Work_436);
}

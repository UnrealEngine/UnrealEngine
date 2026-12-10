// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/ReplicationSystem/PushModel/PushModelTestTypes.h"
#include "Iris/ReplicationSystem/ReplicationFragmentUtil.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"

//////////////////////////////////////////////////////////////////////////
// UTestPushModelObject
//////////////////////////////////////////////////////////////////////////
void UTestPushModelObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	FDoRepLifetimeParams Params{ .bIsPushBased = true };
	DOREPLIFETIME_WITH_PARAMS(ThisClass, IntA, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, IntB, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, FloatA, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, ColorA, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, StructA, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, IntArray, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, StaticArray, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, RawObjectRef, Params);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, WeakObjectRef, Params);
}

void UTestPushModelObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	ReplicationFragments.Reset();
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags, &ReplicationFragments);
}

void UTestPushModelObject::SetIntA(int32 Value)
{
	IntA = Value;
	MarkIntADirty();
}

void UTestPushModelObject::MarkIntADirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, IntA, this);
}

void UTestPushModelObject::SetIntB(int32 Value)
{
	IntB = Value;
	MarkIntBDirty();
}

void UTestPushModelObject::MarkIntBDirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, IntB, this);
}

void UTestPushModelObject::SetFloatA(float Value)
{
	FloatA = Value;
	MarkFloatADirty();
}

void UTestPushModelObject::MarkFloatADirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, FloatA, this);
}

void UTestPushModelObject::SetColorA(const FLinearColor& Value)
{
	ColorA = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, ColorA, this);
}

void UTestPushModelObject::SetStructA(const FTestPushModelStruct& Value)
{
	StructA = Value;
	MarkStructADirty();
}

void UTestPushModelObject::MarkStructADirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, StructA, this);
}

void UTestPushModelObject::SetIntArray(const TArray<int32>& Value)
{
	IntArray = Value;
	MarkIntArrayDirty();
}

void UTestPushModelObject::MarkIntArrayDirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, IntArray, this);
}

void UTestPushModelObject::SetStaticArrayElement(int32 Index, int8 Value)
{
	StaticArray[Index] = Value;
	MarkStaticArrayElementDirty(Index);
}

void UTestPushModelObject::MarkStaticArrayElementDirty(int32 Index)
{
	MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY_INDEX(ThisClass, StaticArray, Index, this);
}

void UTestPushModelObject::MarkStaticArrayDirty()
{
	// The macro takes different arguments when push model is disabled.
#if WITH_PUSH_MODEL
	MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY(ThisClass, StaticArray, this);
#endif
}

void UTestPushModelObject::SetRawObjectRef(UObject* Value)
{
	RawObjectRef = Value;
	MarkRawObjectRefDirty();
}

void UTestPushModelObject::MarkRawObjectRefDirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, RawObjectRef, this);
}

void UTestPushModelObject::SetWeakObjectRef(UObject* Value)
{
	WeakObjectRef = Value;
	MarkWeakObjectRefDirty();
}

void UTestPushModelObject::MarkWeakObjectRefDirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, WeakObjectRef, this);
}

//////////////////////////////////////////////////////////////////////////
// UTestPushModelMixedObject
//////////////////////////////////////////////////////////////////////////
void UTestPushModelMixedObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	const FDoRepLifetimeParams PushParams{ .bIsPushBased = true };
	const FDoRepLifetimeParams NonPushParams{ .bIsPushBased = false };
	DOREPLIFETIME_WITH_PARAMS(ThisClass, PushInt, PushParams);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, NonPushInt, NonPushParams);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, PushObjectRef, PushParams);
	DOREPLIFETIME_WITH_PARAMS(ThisClass, NonPushObjectRef, NonPushParams);
}

void UTestPushModelMixedObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	ReplicationFragments.Reset();
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags, &ReplicationFragments);
}

void UTestPushModelMixedObject::SetPushInt(int32 Value)
{
	PushInt = Value;
	MarkPushIntDirty();
}

void UTestPushModelMixedObject::MarkPushIntDirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, PushInt, this);
}

void UTestPushModelMixedObject::SetPushObjectRef(UObject* Value)
{
	PushObjectRef = Value;
	MarkPushObjectRefDirty();
}

void UTestPushModelMixedObject::MarkPushObjectRefDirty()
{
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, PushObjectRef, this);
}

//////////////////////////////////////////////////////////////////////////
// UTestPushModelConditionalsObject
//////////////////////////////////////////////////////////////////////////
void UTestPushModelConditionalsObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	FDoRepLifetimeParams Params{ .bIsPushBased = true };
	DOREPLIFETIME_WITH_PARAMS(ThisClass, NoneInt, Params);

	Params.Condition = COND_OwnerOnly;
	DOREPLIFETIME_WITH_PARAMS(ThisClass, OwnerOnlyInt, Params);

	Params.Condition = COND_SkipOwner;
	DOREPLIFETIME_WITH_PARAMS(ThisClass, SkipOwnerInt, Params);

	Params.Condition = COND_Custom;
	DOREPLIFETIME_WITH_PARAMS(ThisClass, CustomInt, Params);

	Params.Condition = COND_InitialOnly;
	DOREPLIFETIME_WITH_PARAMS(ThisClass, InitialOnlyInt, Params);

	Params.Condition = COND_InitialOrOwner;
	DOREPLIFETIME_WITH_PARAMS(ThisClass, InitialOrOwnerInt, Params);
}

void UTestPushModelConditionalsObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	ReplicationFragments.Reset();
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags, &ReplicationFragments);
}

void UTestPushModelConditionalsObject::SetNoneInt(int32 Value)
{
	NoneInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, NoneInt, this);
}

void UTestPushModelConditionalsObject::SetOwnerOnlyInt(int32 Value)
{
	OwnerOnlyInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, OwnerOnlyInt, this);
}

void UTestPushModelConditionalsObject::SetSkipOwnerInt(int32 Value)
{
	SkipOwnerInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, SkipOwnerInt, this);
}

void UTestPushModelConditionalsObject::SetCustomInt(int32 Value)
{
	CustomInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, CustomInt, this);
}

void UTestPushModelConditionalsObject::SetInitialOnlyInt(int32 Value)
{
	InitialOnlyInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, InitialOnlyInt, this);
}

void UTestPushModelConditionalsObject::SetCustomIntConditionActive(bool bActive)
{
	DOREPCUSTOMCONDITION_SETACTIVE_FAST(ThisClass, CustomInt, bActive);
}

//////////////////////////////////////////////////////////////////////////
// FTestPushModelNativeFastArray
//////////////////////////////////////////////////////////////////////////
void FTestPushModelNativeFastArray::AddItem(int32 Value, UObject* ObjectRef)
{
	FTestPushModelFastArrayItem& Item = Items.AddDefaulted_GetRef();
	Item.Value = Value;
	Item.ObjectRef = ObjectRef;
	MarkItemDirty(Item);
}

void FTestPushModelNativeFastArray::AddItemThroughBaseSerializer(int32 Value)
{
	FTestPushModelFastArrayItem& Item = Items.AddDefaulted_GetRef();
	Item.Value = Value;
	FFastArraySerializer::MarkItemDirty(Item);
}

//////////////////////////////////////////////////////////////////////////
// UTestPushModelNativeFastArrayObject
//////////////////////////////////////////////////////////////////////////
void UTestPushModelNativeFastArrayObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	FDoRepLifetimeParams Params{ .bIsPushBased = true };
	DOREPLIFETIME_WITH_PARAMS(ThisClass, FastArray, Params);

	Params.Condition = COND_SkipOwner;
	DOREPLIFETIME_WITH_PARAMS(ThisClass, ConditionalFastArray, Params);
}

void UTestPushModelNativeFastArrayObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags);
}

//////////////////////////////////////////////////////////////////////////
// FTestPushModelFastArray
//////////////////////////////////////////////////////////////////////////
void FTestPushModelFastArray::AddItem(int32 Value, UObject* ObjectRef)
{
	FTestPushModelFastArrayItem& Item = Items.AddDefaulted_GetRef();
	Item.Value = Value;
	Item.ObjectRef = ObjectRef;
	MarkItemDirty(Item);
}

//////////////////////////////////////////////////////////////////////////
// UTestPushModelFastArrayObject
//////////////////////////////////////////////////////////////////////////
void UTestPushModelFastArrayObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	FDoRepLifetimeParams Params{ .bIsPushBased = true };
	DOREPLIFETIME_WITH_PARAMS(ThisClass, FastArray, Params);
}

void UTestPushModelFastArrayObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags);
}

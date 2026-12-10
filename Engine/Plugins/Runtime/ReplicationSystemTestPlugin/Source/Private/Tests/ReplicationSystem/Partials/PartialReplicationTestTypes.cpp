// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/ReplicationSystem/Partials/PartialReplicationTestTypes.h"
#include "Tests/ReplicationSystem/Partials/PartialReplicationTestPartials.h"
#include "Iris/ReplicationSystem/ReplicationFragmentUtil.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"

//////////////////////////////////////////////////////////////////////////
// UTestPartialReplicationObject
//////////////////////////////////////////////////////////////////////////
void UTestPartialReplicationObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	// Registers the replicated properties of partials
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params{ .bIsPushBased = true };
	DOREPLIFETIME_WITH_PARAMS_FAST(ThisClass, OwnerInt, Params);

	// The owner can disable the properties of its own partials since they are registered first
	DISABLE_REPLICATED_PROPERTY_FAST(ThisClass, DisabledInt);
}

void UTestPartialReplicationObject::RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags)
{
	ReplicationFragments.Reset();
	UE::Net::FReplicationFragmentUtil::CreateAndRegisterFragmentsForObject(this, Context, RegistrationFlags, &ReplicationFragments);
}

int32 UTestPartialReplicationObject::GetFunctionCallspace(UFunction* Function, FFrame* Stack)
{
	check(!(Function->FunctionFlags & FUNC_Static));

	// RepNotifies are native functions called through ProcessEvent as well
	if (!(Function->FunctionFlags & FUNC_Net))
	{
		return FunctionCallspace::Local;
	}

	while (Function->GetSuperFunction() != nullptr)
	{
		Function = Function->GetSuperFunction();
	}

	if (Function->FunctionFlags & FUNC_NetMulticast)
	{
		return bIsServerObject ? (FunctionCallspace::Local | FunctionCallspace::Remote) : FunctionCallspace::Local;
	}

	if (bIsServerObject)
	{
		return (Function->FunctionFlags & FUNC_NetClient) ? FunctionCallspace::Remote : FunctionCallspace::Local;
	}
	else
	{
		return (Function->FunctionFlags & FUNC_NetServer) ? FunctionCallspace::Remote : FunctionCallspace::Local;
	}
}

bool UTestPartialReplicationObject::CallRemoteFunction(UFunction* Function, void* Parameters, FOutParmRec* OutParms, FFrame* Stack)
{
	return ReplicationSystem->SendRPC(this, nullptr, Function, Parameters);
}

void UTestPartialReplicationObject::SetOwnerInt(int32 Value)
{
	OwnerInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(ThisClass, OwnerInt, this);
}

//////////////////////////////////////////////////////////////////////////
// UTestPartialReplicationDerivedObject
//////////////////////////////////////////////////////////////////////////
void UTestPartialReplicationDerivedObject::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params{ .bIsPushBased = true };
	DOREPLIFETIME_WITH_PARAMS_FAST(ThisClass, DerivedInt, Params);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialReplicatedState
//////////////////////////////////////////////////////////////////////////
void FTestPartialReplicatedState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	using FOwner = UTestPartialReplicationObject;
	using FThis = FTestPartialReplicatedState;

	const FDoRepLifetimeParams PushParams{ .bIsPushBased = true };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, PushInt, PushParams);
	DOREPLIFETIME_PARTIAL(FOwner, FThis, PolledInt);
	DOREPLIFETIME_PARTIAL(FOwner, FThis, DisabledInt);
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST_STATIC_ARRAY(FOwner, FThis, PartialStaticArray, PushParams);
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, NotifiedInt, PushParams);
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, SharedNotifyIntA, PushParams);
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, SharedNotifyIntB, PushParams);

	const FDoRepLifetimeParams OwnerOnlyParams{ .Condition = COND_OwnerOnly, .bIsPushBased = true };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, OwnerOnlyInt, OwnerOnlyParams);

	const FDoRepLifetimeParams CustomParams{ .Condition = COND_Custom, .bIsPushBased = true };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, CustomInt, CustomParams);

	// Polled so that changing the condition alone is what makes the value replicate
	const FDoRepLifetimeParams DynamicParams{ .Condition = COND_Dynamic };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, DynamicInt, DynamicParams);
}

void FTestPartialReplicatedState::OnRep_NotifiedInt(int32 OldValue)
{
	++NotifiedIntRepCount;
	NotifiedIntOldValue = OldValue;
}

void FTestPartialReplicatedState::HandleSharedRep()
{
	++SharedRepCount;
}

void FTestPartialReplicatedState::SetPushInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	PushInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, PushInt, Owner);
}

void FTestPartialReplicatedState::CompareAssignPushInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	COMPARE_ASSIGN_AND_MARK_PROPERTY_DIRTY(UTestPartialReplicationObject, PushInt, Value, Owner);
}

void FTestPartialReplicatedState::SetOwnerOnlyInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	OwnerOnlyInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, OwnerOnlyInt, Owner);
}

void FTestPartialReplicatedState::SetCustomInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	CustomInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, CustomInt, Owner);
}

void FTestPartialReplicatedState::SetStaticArrayElement(int32 Index, int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	PartialStaticArray[Index] = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY_INDEX(UTestPartialReplicationObject, PartialStaticArray, Index, Owner);
}

void FTestPartialReplicatedState::SetNotifiedInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	NotifiedInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, NotifiedInt, Owner);
}

void FTestPartialReplicatedState::SetSharedNotifyInts(int32 ValueA, int32 ValueB)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	SharedNotifyIntA = ValueA;
	SharedNotifyIntB = ValueB;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, SharedNotifyIntA, Owner);
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, SharedNotifyIntB, Owner);
}

void FTestPartialReplicatedState::SetCustomIntConditionActive(bool bActive)
{
	DOREPCUSTOMCONDITION_SETACTIVE_PARTIAL_FAST(UTestPartialReplicationObject, CustomInt, bActive);
}

void FTestPartialReplicatedState::SetDynamicIntCondition(ELifetimeCondition Condition)
{
	DOREPDYNAMICCONDITION_SETCONDITION_PARTIAL_FAST(UTestPartialReplicationObject, DynamicInt, Condition);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialReplicatedReferences
//////////////////////////////////////////////////////////////////////////
void FTestPartialReplicatedReferences::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	using FOwner = UTestPartialReplicationObject;
	using FThis = FTestPartialReplicatedReferences;

	const FDoRepLifetimeParams PushParams{ .bIsPushBased = true };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(FOwner, FThis, FastArray, PushParams);
	DOREPLIFETIME_PARTIAL(FOwner, FThis, InterfaceObject);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialRPCs
//////////////////////////////////////////////////////////////////////////
void FTestPartialRPCs::ClientRPCWithParam_Implementation(int32 IntParam)
{
	ClientRPCWithParamValue = IntParam;
}

void FTestPartialRPCs::ServerRPCWithValidation_Implementation(int32 IntParam)
{
	ServerRPCWithValidationValue = IntParam;
	++ServerRPCWithValidationCallCount;
}

bool FTestPartialRPCs::ServerRPCWithValidation_Validate(int32 IntParam)
{
	return IntParam >= 0;
}

void FTestPartialRPCs::MulticastUnreliableRPC_Implementation(int32 IntParam)
{
	MulticastUnreliableRPCValue = IntParam;
	++MulticastUnreliableRPCCallCount;
}

void FTestPartialRPCs::ClientConstRPC_Implementation(int32 IntParam) const
{
	ClientConstRPCValue = IntParam;
}

void FTestPartialRPCs::ServerRPCWithNetSerializeParam_Implementation(const FVector_NetQuantize& Location)
{
	ServerRPCWithNetSerializeParamValue = Location;
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialDerivedReplicatedState
//////////////////////////////////////////////////////////////////////////
void FTestPartialDerivedReplicatedState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	const FDoRepLifetimeParams PushParams{ .bIsPushBased = true };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(UTestPartialReplicationDerivedObject, FTestPartialDerivedReplicatedState, DerivedPartialInt, PushParams);

	// Partials of the base class register their properties before the partials of derived classes
	DISABLE_REPLICATED_PROPERTY_PARTIAL_FAST(UTestPartialReplicationObject, PolledInt);
}

void FTestPartialDerivedReplicatedState::SetDerivedPartialInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationDerivedObject* Owner = &GetOwner();
	DerivedPartialInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationDerivedObject, DerivedPartialInt, Owner);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialVirtualRep
//////////////////////////////////////////////////////////////////////////
void FTestPartialVirtualRep::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	const FDoRepLifetimeParams PushParams{ .bIsPushBased = true };
	DOREPLIFETIME_PARTIAL_WITH_PARAMS_FAST(UTestPartialReplicationObject, FTestPartialVirtualRep, VirtualInt, PushParams);
}

void FTestPartialVirtualRep::OnRep_VirtualInt()
{
	++VirtualIntRepCount;
	LastRepKind = 1;
}

void FTestPartialVirtualRep::SetVirtualInt(int32 Value)
{
	[[maybe_unused]] UTestPartialReplicationObject* Owner = &GetOwner();
	VirtualInt = Value;
	MARK_PROPERTY_DIRTY_FROM_NAME(UTestPartialReplicationObject, VirtualInt, Owner);
}

//////////////////////////////////////////////////////////////////////////
// FTestPartialOverridingVirtualRep
//////////////////////////////////////////////////////////////////////////
void FTestPartialOverridingVirtualRep::OnRep_VirtualInt()
{
	FTestPartialVirtualRep::OnRep_VirtualInt();
	LastRepKind = 2;
}

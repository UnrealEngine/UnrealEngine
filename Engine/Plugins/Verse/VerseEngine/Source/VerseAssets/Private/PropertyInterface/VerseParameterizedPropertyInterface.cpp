// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyInterface/VerseParameterizedPropertyInterface.h"

#include "EdGraph/EdGraphPin.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "IVerseModule.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "Localization/VerseMessage.h"
#include "Net/NetPushModelHelpers.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/UnrealNetwork.h"
#include "PropertyInterface/PropertyInterface.h"
#include "PropertyConversion.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "UObject/ObjectInstancingGraph.h"
#include "Assets.property_interface_UE5_definition.gen.ipp"
#include "Assets.parameterized_property_interface_base.gen.ipp"
#include "Assets.parameterized_property_interface.gen.ipp"
#include "Replication/VersePerPlayerDataReplicationSubsystem.h"
#include "Replication/VersePropertyInterfaceClientRegistrySubsystem.h"
#include "TimerManager.h"
#include "UObject/PropertyOptional.h"
#include "VerseAssetsModule.h"
#include "VerseRuntimeType.h"
#include "VerseValue.h"
#include "VerseVM/VBPVMDynamicProperty.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseParameterizedPropertyInterface)

TAutoConsoleVariable<bool> CVarVerseClientAsyncLoadPropertyInterfaces(
	TEXT("verse.ClientAsyncLoadPropertyInterfaces"), true,
	TEXT("Whether or not to async load parameter collections on clients"),
	ECVF_Default);

TAutoConsoleVariable<float> CVarVerseClientAsyncLoadPropertyInterfacesDelay(
	TEXT("verse.ClientAsyncLoadPropertyInterfacesDelay"), 0.f,
	TEXT("How long to artificially extend the async load time"),
	ECVF_Default);

TAutoConsoleVariable<float> CVarVerseTimeBetweenPropertyInterfaceCleanUp(
	TEXT("verse.TimeBetweenPropertyInterfaceCleanUp"), 10.f,
	TEXT("How long to wait before cleaning up unreferenced property interfaces. It is valid to reuse unreferenced property interfaces before they are cleaned up."),
	ECVF_Default);

// ReferenceRepairs isolates genuine healing work - AddInheritedReference's own dedup check makes the common,
// already-correct case cheap, so this counter should stay near zero outside of an actual erosion event.
TRACE_DECLARE_INT_COUNTER(COUNTER_VersePropertyInterface_ReferenceRepairs, TEXT("Verse/PropertyInterface/ReferenceRepairs"));

FPropertyInterfaceMessageReplicatorItem::FPropertyInterfaceMessageReplicatorItem(FName InPropertyName, int32 InArrayIndex, FLocalizableMessage& InMessage)
	: PropertyName(InPropertyName)
	, ArrayIndex(InArrayIndex)
	, Message(InMessage)
{ }

void FPropertyInterfaceMessageReplicatorArray::PostReplicatedAdd(const TArrayView<int32> AddedIndices, int32 FinalSize)
{
	for (int32 Index : AddedIndices)
	{
		if (ensure(Items.IsValidIndex(Index)))
		{
			if (OwningPropertyInterface.IsValid())
			{
				OwningPropertyInterface->OnMessageReplicated(Items[Index].PropertyName, Items[Index].ArrayIndex, Items[Index].Message);
			}
		}
	}
}

void FPropertyInterfaceMessageReplicatorArray::PostReplicatedChange(const TArrayView<int32>& ChangedIndices, int32 FinalSize)
{
	for (int32 Index : ChangedIndices)
	{
		if (ensure(Items.IsValidIndex(Index)))
		{
			if (OwningPropertyInterface.IsValid())
			{
				OwningPropertyInterface->OnMessageReplicated(Items[Index].PropertyName, Items[Index].ArrayIndex, Items[Index].Message);
			}
		}
	}
}

void FPropertyInterfaceMessageReplicatorArray::AddOrReplace(FName PropertyName, FLocalizableMessage Message, int32 ArrayIndex)
{
	if (FPropertyInterfaceMessageReplicatorItem* Item = Items.FindByPredicate([PropertyName, ArrayIndex](const FPropertyInterfaceMessageReplicatorItem& Other) { return (Other.PropertyName == PropertyName) && (Other.ArrayIndex == ArrayIndex); }))
	{
		Item->Message = Message;
		MarkItemDirty(*Item);
	}
	else
	{
		Items.Emplace(PropertyName, ArrayIndex, Message);
		MarkArrayDirty();
	}
}

bool FPropertyInterfaceMessageReplicatorArray::NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
{
	return FFastArraySerializer::FastArrayDeltaSerialize<FPropertyInterfaceMessageReplicatorItem, FPropertyInterfaceMessageReplicatorArray>(Items, DeltaParms, *this);
}

void UPropertyInterfaceValueBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceValueBase, PropertyName, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceValueBase, ClientID, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceValueBase, ServerID, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceValueBase, Owner, Params);
}

const TArray<TSubclassOf<UPropertyInterfaceValueBase>>& UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes()
{
	static const TArray<TSubclassOf<UPropertyInterfaceValueBase>> PropertyInterfaceValueTypes = []()
	{
		TArray<UClass*> Classes;
		GetDerivedClasses(UPropertyInterfaceValueBase::StaticClass(), Classes);

		TArray<TSubclassOf<UPropertyInterfaceValueBase>> Result;
		for (UClass* Class : Classes)
		{
			if (Class != nullptr && !Class->HasAnyClassFlags(CLASS_Abstract|CLASS_Deprecated))
			{
				Result.Add(Class);
			}
		}

		return Result;
	}();

	return PropertyInterfaceValueTypes;
}

void UPropertyInterfaceValueBase::UpdateProperty()
{
	if (verse::parameterized_property_interface* PropertyInterface = CastChecked<verse::parameterized_property_interface>(Owner, ECastCheckedType::NullAllowed))
	{
		PropertyInterface->OnTwoWayPropertyReplicated(this);
	}
}

void UPropertyInterfaceBoolValue::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceBoolValue, Value, Params);
}

bool UPropertyInterfaceBoolValue::IsTypeSubscribable(const FEdGraphPinType& Type) const
{
	return Type.PinCategory == TEXT("bool");
}

bool UPropertyInterfaceBoolValue::CheckHandleSubscribablePropertyValueChanged(verse::parameterized_property_interface* AuthoritativeCopy, verse::parameterized_property_interface* ReplicationCopy, const FProperty* ValueProperty) const
{
	if (const FBoolProperty* VerseBoolProperty = CastField<FBoolProperty>(ValueProperty))
	{
		AuthoritativeCopy->SubscribablePropertyChanged<UPropertyInterfaceBoolValue>(ReplicationCopy, VerseBoolProperty);
		return true;
	}

	return false;
}

UPropertyInterfaceValueBase* UPropertyInterfaceBoolValue::ConstructValue(verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(ValueProperty))
	{
		UPropertyInterfaceBoolValue* PropertyInterfaceBoolValue = NewObject<UPropertyInterfaceBoolValue>(Collection);
		PropertyInterfaceBoolValue->Value = BoolProperty->GetPropertyValue_InContainer(Collection);
		return PropertyInterfaceBoolValue;
	}

	return nullptr;
}

FString UPropertyInterfaceBoolValue::GetVerseValueTypeNameString(const FProperty* ValueProperty) const
{
	if (ValueProperty)
	{
		if (ValueProperty->IsA<FBoolProperty>())
		{
			return TEXT("logic");
		}
	}

	return TEXT("");
}

bool UPropertyInterfaceBoolValue::CopyValueToCollection(verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	check(!IsTemplate());
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(ValueProperty))
	{
		BoolProperty->SetPropertyValue_InContainer(Collection, Value);
		return true;
	}

	return false;
}

bool UPropertyInterfaceBoolValue::SendLocalValueToServer(const FPropertyInterfaceKey& Key, const FName& FieldId, verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(ValueProperty))
	{
		if (AVersePerPlayerDataReplication* ClientRepData = Cast<AVersePerPlayerDataReplication>(Collection->GetOuter()))
		{
			ClientRepData->ServerPropertyInterfaceValueChangedBool(Key, FieldId, BoolProperty->GetPropertyValue_InContainer(Collection));
			return true;
		}
	}

	return false;
}

void UPropertyInterfaceDoubleValue::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceDoubleValue, Value, Params);
}

bool UPropertyInterfaceDoubleValue::IsTypeSubscribable(const FEdGraphPinType& Type) const
{
	return Type.PinCategory == TEXT("real");
}

bool UPropertyInterfaceDoubleValue::CheckHandleSubscribablePropertyValueChanged(verse::parameterized_property_interface* AuthoritativeCopy, verse::parameterized_property_interface* ReplicationCopy, const FProperty* ValueProperty) const
{
	if (const FDoubleProperty* VerseFloatProperty = CastField<FDoubleProperty>(ValueProperty))
	{
		AuthoritativeCopy->SubscribablePropertyChanged<UPropertyInterfaceDoubleValue>(ReplicationCopy, VerseFloatProperty);
		return true;
	}

	return false;
}

UPropertyInterfaceValueBase* UPropertyInterfaceDoubleValue::ConstructValue(verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(ValueProperty))
	{
		UPropertyInterfaceDoubleValue* PropertyInterfaceDoubleValue = NewObject<UPropertyInterfaceDoubleValue>(Collection);
		PropertyInterfaceDoubleValue->Value = DoubleProperty->GetPropertyValue_InContainer(Collection);
		return PropertyInterfaceDoubleValue;
	}

	return nullptr;
}

FString UPropertyInterfaceDoubleValue::GetVerseValueTypeNameString(const FProperty* ValueProperty) const
{
	if (ValueProperty && ValueProperty->IsA<FDoubleProperty>())
	{
		return TEXT("float");
	}

	return TEXT("");
}

bool UPropertyInterfaceDoubleValue::CopyValueToCollection(verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	check(!IsTemplate());
	if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(ValueProperty))
	{
		DoubleProperty->SetPropertyValue_InContainer(Collection, Value);
		return true;
	}

	return false;		
}

bool UPropertyInterfaceDoubleValue::SendLocalValueToServer(const FPropertyInterfaceKey& Key, const FName& FieldId, verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	if (const FDoubleProperty* DoubleProperty = CastField<FDoubleProperty>(ValueProperty))
	{
		if (AVersePerPlayerDataReplication* ClientRepData = Cast<AVersePerPlayerDataReplication>(Collection->GetOuter()))
		{
			ClientRepData->ServerPropertyInterfaceValueChangedDouble(Key, FieldId, DoubleProperty->GetPropertyValue_InContainer(Collection));
			return true;
		}
	}

	return false;
}

void UPropertyInterfaceInt64Value::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UPropertyInterfaceInt64Value, Value, Params);
}

bool UPropertyInterfaceInt64Value::IsTypeSubscribable(const FEdGraphPinType& Type) const
{
	return Type.PinCategory == TEXT("int64");
}

bool UPropertyInterfaceInt64Value::CheckHandleSubscribablePropertyValueChanged(verse::parameterized_property_interface* AuthoritativeCopy, verse::parameterized_property_interface* ReplicationCopy, const FProperty* ValueProperty) const
{
	if (const FInt64Property* VerseIntProperty = CastField<FInt64Property>(ValueProperty))
	{
		AuthoritativeCopy->SubscribablePropertyChanged<UPropertyInterfaceInt64Value>(ReplicationCopy, VerseIntProperty);
		return true;
	}

	return false;
}

UPropertyInterfaceValueBase* UPropertyInterfaceInt64Value::ConstructValue(verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	if (const FInt64Property* Int64Property = CastField<FInt64Property>(ValueProperty))
	{
		UPropertyInterfaceInt64Value* PropertyInterfaceInt64Value = NewObject<UPropertyInterfaceInt64Value>(Collection);
		PropertyInterfaceInt64Value->Value = Int64Property->GetPropertyValue_InContainer(Collection);
		return PropertyInterfaceInt64Value;
	}

	return nullptr;
}

FString UPropertyInterfaceInt64Value::GetVerseValueTypeNameString(const FProperty* ValueProperty) const
{
	if (ValueProperty && ValueProperty->IsA<FInt64Property>())
	{
		return TEXT("int");
	}

	return TEXT("");
}

bool UPropertyInterfaceInt64Value::CopyValueToCollection(verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	check(!IsTemplate());
	if (const FInt64Property* Int64Property = CastField<FInt64Property>(ValueProperty))
	{
		Int64Property->SetPropertyValue_InContainer(Collection, Value);
		return true;
	}

	return false;
}

bool UPropertyInterfaceInt64Value::SendLocalValueToServer(const FPropertyInterfaceKey& Key, const FName& FieldId, verse::parameterized_property_interface* Collection, const FProperty* ValueProperty) const
{
	if (const FInt64Property* Int64Property = CastField<FInt64Property>(ValueProperty))
	{
		if (AVersePerPlayerDataReplication* ClientRepData = Cast<AVersePerPlayerDataReplication>(Collection->GetOuter()))
		{
			ClientRepData->ServerPropertyInterfaceValueChangedInt(Key, FieldId, Int64Property->GetPropertyValue_InContainer(Collection));
			return true;
		}
	}

	return false;
}

void UParameterizePropertyInterfaceBase::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams Params;
	Params.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UParameterizePropertyInterfaceBase, MessageReplicatorArray, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UParameterizePropertyInterfaceBase, Key, Params);
	DOREPLIFETIME_WITH_PARAMS_FAST(UParameterizePropertyInterfaceBase, AuthoritativeKey, Params);
}

FPropertyInterfaceKey FPropertyInterfaceKey::MakeKey()
{
	static int64 GeneratedKey = 0;
	++GeneratedKey;
	check(GeneratedKey != 0);

	FPropertyInterfaceKey Value;
	Value.Id = GeneratedKey;
	return Value;
}

namespace
{
TSharedPtr<const FUniqueNetId> GetControllerUniqueNetId(APlayerController* InPlayerController)
{
	if (!IsValid(InPlayerController))
	{
		return nullptr;
	}

	if (InPlayerController->IsLocalPlayerController())
	{
		ULocalPlayer* LocalPlayer = InPlayerController->GetLocalPlayer();
		if (IsValid(LocalPlayer))
		{
			return LocalPlayer->GetPreferredUniqueNetId().GetUniqueNetId();
		}
	}

	UNetConnection* RemoteNetConnection = Cast<UNetConnection>(InPlayerController->Player);
	if (IsValid(RemoteNetConnection))
	{
		return RemoteNetConnection->PlayerId.GetUniqueNetId();
	}

	return nullptr;
}

FString GetControllerUniqueNetIdDebugString(APlayerController* InPlayerController)
{
	TSharedPtr<const FUniqueNetId> UniqueNetIdSPtr = GetControllerUniqueNetId(InPlayerController);
	if (const FUniqueNetId* UniqueNetId = UniqueNetIdSPtr.Get())
	{
		return UniqueNetId->ToDebugString();
	}

	return FString();
}
}

namespace verse
{

//////////////////////////////////////////////////////////////////////////

UClass* property_interface_UE5_definition::GetAssetStaticClass() const
{
	// Handled by instanced reflection override
	return nullptr;
}

//////////////////////////////////////////////////////////////////////////

void parameterized_property_interface::FClientEntry::ForEachChild(TFunctionRef<void(const FChildPropertyInterface&)> Predicate) const
{
	for (const TPair<FName, FChildPropertyInterface>& ChildPropertyInterface : PropertyInterfaceChildrenByPropertyName)
	{
		Predicate(ChildPropertyInterface.Value);
	}

	for (const TPair<FName, TArray<FChildPropertyInterface>>& PropertyInterfaceArrayEntry : PropertyInterfaceArraysByPropertyName)
	{
		const TArray<FChildPropertyInterface>& PropertyInterfaceArray = PropertyInterfaceArrayEntry.Value;
		for (const FChildPropertyInterface& ElementPropertyInterface : PropertyInterfaceArray)
		{
			Predicate(ElementPropertyInterface);
		}
	}
}

void parameterized_property_interface::FClientEntry::ForEachReferenceHandle(TFunctionRef<void(const FDirectReferenceHandle&)> Predicate) const
{
	TSet<FDirectReferenceHandle> References;
	References.Reserve(DirectReferences.Num() + InheritedReferences.Num());
	InheritedReferences.GetKeys(References);

	TArray<FDirectReferenceHandle> DirectReferenceHandles;
	DirectReferences.GenerateValueArray(DirectReferenceHandles);
	
	References.Append(DirectReferenceHandles);

	for (const FDirectReferenceHandle& Handle : References)
	{
		Predicate(Handle);
	}
}

void parameterized_property_interface::FClientEntry::AddDirectReference(APlayerController* Client, parameterized_property_interface* PropertyInterface, FObjectKey Referencer)
{	
	if (!DirectReferences.Contains(Referencer))
	{
		const bool bWasReferenced = IsReferenced();
		const FDirectReferenceHandle& ReferenceHandle = DirectReferences.Add(Referencer, FDirectReferenceHandle::MakeHandle());

		UE_LOGF(LogVerseAssets, Verbose, "Added Direct Reference from [%ls] direct reference count is [%d] for [%ls] client [%ls]", *GetNameSafe(Referencer.ResolveObjectPtr()), DirectReferences.Num(), *Verse::Names::UEPropToVerseName(PropertyInterface->GetName()), *GetControllerUniqueNetIdDebugString(ReplicationOwner->GetPlayerController()));

		ForEachChild([&](const FChildPropertyInterface& ChildPropertyInterface)
		{
			if (parameterized_property_interface* Child = ChildPropertyInterface.PropertyInterface.Get())
			{
				Child->AuthorityAddInheritedReference(Client, PropertyInterface, ReferenceHandle, {});
			}
		});

		if (!bWasReferenced)
		{
			PropertyInterface->RepairChildReplicatedPointers(*this);
		}
	}
}

void parameterized_property_interface::FClientEntry::RemoveDirectReference(parameterized_property_interface* PropertyInterface, FObjectKey Referencer)
{
	FDirectReferenceHandle ReferenceHandle;
	if (DirectReferences.RemoveAndCopyValue(Referencer, ReferenceHandle))
	{
		UE_LOGF(LogVerseAssets, Verbose, "Removed Direct Reference from [%ls] direct reference count is [%d] for [%ls] client [%ls]", *GetNameSafe(Referencer.ResolveObjectPtr()), DirectReferences.Num(), *Verse::Names::UEPropToVerseName(PropertyInterface->GetName()), ReplicationOwner.IsValid() ? *GetControllerUniqueNetIdDebugString(ReplicationOwner->GetPlayerController()) : TEXT("invalid"));
		
		ForEachChild([&](const FChildPropertyInterface& ChildPropertyInterface)
		{
			if (parameterized_property_interface* Child = ChildPropertyInterface.PropertyInterface.Get())
			{
				Child->AuthorityRemoveInheritedReference(ChildPropertyInterface.Key, PropertyInterface, ReferenceHandle, {});
			}
		});
	}
}

void parameterized_property_interface::FClientEntry::AddInheritedReference(APlayerController* Client, parameterized_property_interface* PropertyInterface, FObjectKey Referencer, FDirectReferenceHandle ReferenceHandle, TSet<parameterized_property_interface*> RecursiveCallers)
{
	if (!InheritedReferences.Contains(ReferenceHandle) || InheritedReferences.FindPair(ReferenceHandle, Referencer) == nullptr)
	{
		const bool bWasReferenced = IsReferenced();
		InheritedReferences.Add(ReferenceHandle, Referencer);

		UE_LOGF(LogVerseAssets, Verbose, "Added inherited reference [%ls] inherited reference count is [%d] for [%ls] client [%ls]", *GetNameSafe(Referencer.ResolveObjectPtr()), InheritedReferences.Num(), *Verse::Names::UEPropToVerseName(PropertyInterface->GetName()), *GetControllerUniqueNetIdDebugString(ReplicationOwner->GetPlayerController()));

		ForEachChild([&](const FChildPropertyInterface& ChildPropertyInterface)
		{
			if (parameterized_property_interface* Child = ChildPropertyInterface.PropertyInterface.Get())
			{
				Child->AuthorityAddInheritedReference(Client, PropertyInterface, ReferenceHandle, RecursiveCallers);
			}
		});

		if (!bWasReferenced)
		{
			PropertyInterface->RepairChildReplicatedPointers(*this);
		}
	}
}

void parameterized_property_interface::FClientEntry::RemoveInheritedReference(parameterized_property_interface* PropertyInterface, FObjectKey Referencer, FDirectReferenceHandle ReferenceHandle, TSet<parameterized_property_interface*> RecursiveCallers)
{
	if (InheritedReferences.Contains(ReferenceHandle) && InheritedReferences.RemoveSingle(ReferenceHandle, Referencer) > 0)
	{
		UE_LOGF(LogVerseAssets, Verbose, "Removed inherited reference [%ls] inherited reference count is [%d] for [%ls] client [%ls]", *GetNameSafe(Referencer.ResolveObjectPtr()), InheritedReferences.Num(), *Verse::Names::UEPropToVerseName(PropertyInterface->GetName()), ReplicationOwner.IsValid() ? *GetControllerUniqueNetIdDebugString(ReplicationOwner->GetPlayerController()) : TEXT("invalid"));
		
		ForEachChild([&](const FChildPropertyInterface& ChildPropertyInterface)
		{
			if (parameterized_property_interface* Child = ChildPropertyInterface.PropertyInterface.Get())
			{
				Child->AuthorityRemoveInheritedReference(ChildPropertyInterface.Key, PropertyInterface, ReferenceHandle, RecursiveCallers);
			}
		});
	}
}

void parameterized_property_interface::FClientEntry::RemoveAllReferences(parameterized_property_interface* PropertyInterface)
{
	TArray<FObjectKey> Referencers;
	DirectReferences.GenerateKeyArray(Referencers);
	for (const FObjectKey& Referencer : Referencers)
	{
		RemoveDirectReference(PropertyInterface, Referencer);
	}

	TMultiMap<FDirectReferenceHandle, FObjectKey> InheritedReferencesCopy = InheritedReferences;
	for (const TPair<FDirectReferenceHandle, FObjectKey>& Pair : InheritedReferencesCopy)
	{
		RemoveInheritedReference(PropertyInterface, Pair.Value, Pair.Key, {});
	}
}

void parameterized_property_interface::FClientEntry::CleanUpSubObjects()
{
	if (ReplicationOwner.IsValid() && ReplicationCopy)
	{
		ReplicationOwner->RemoveReplicatedSubObject(ReplicationCopy);
		ReplicationOwner->UnregisterPropertyInterface(Key);

		for (UPropertyInterfaceValueBase* PropertyInterfaceValueBase : ReplicationCopy->TwoWayProperties)
		{
			ReplicationOwner->RemoveReplicatedSubObject(PropertyInterfaceValueBase);
		}
		ReplicationCopy->TwoWayProperties.Empty();
	}
}

//////////////////////////////////////////////////////////////////////////

parameterized_property_interface::FClientInstanceCreatedDelegate parameterized_property_interface::LocalOnClientInstanceCreated;

FPropertyInterfaceKey parameterized_property_interface::AuthorityAddUser(APlayerController* Client, FObjectKey Referencer)
{
	check(Client);

	auto AddDirectReference = [this, Client, Referencer](FClientEntry& ClientEntry)
	{
		ClientEntry.AddDirectReference(Client, this, Referencer);
	};

	FClientEntry* FoundEntry = AuthorityEntries.FindByPredicate([Client](const FClientEntry& Other)
	{
		return Other.ReplicationOwner.IsValid() && Other.ReplicationOwner->GetPlayerController() == Client;
	});
	
	FPropertyInterfaceKey ResultKey;
	if (FoundEntry)
	{
		AddDirectReference(*FoundEntry);
		ResultKey = FoundEntry->Key;
	}
	else
	{
		const FClientEntry& ClientEntry = AddClientEntry(Client, AddDirectReference);
		ResultKey = ClientEntry.Key;
	}

	return ResultKey;
}

void parameterized_property_interface::AuthorityRemoveUser(FPropertyInterfaceKey InKey, FObjectKey Referencer)
{	
	for (FClientEntry& ClientEntry : AuthorityEntries)
	{
		if (ClientEntry.Key != InKey)
		{
			continue;
		}
		
		ClientEntry.RemoveDirectReference(this, Referencer);

		if (!ClientEntry.IsReferenced())
		{
			RegisterCleanUpTimer();
		}
	}
}

void parameterized_property_interface::AuthorityAddInheritedReference(APlayerController* Client, FObjectKey Referencer, FDirectReferenceHandle ReferenceHandle, TSet<parameterized_property_interface*> RecursiveCallers)
{
	// A null client means the caller's entry replicates through a parked actor: its player left and may come back, and the
	// actor has no player controller meanwhile. There is nobody to propagate the reference to, and looking an entry up by a
	// null controller would pick some other parked entry, so the parked entry is left alone until a player is attached again.
	if (Client == nullptr)
	{
		return;
	}

	if (RecursiveCallers.Contains(this))
	{
		return;
	}

	RecursiveCallers.Add(this);

	auto AddInheritedReference = [this, Client, Referencer, ReferenceHandle, &RecursiveCallers](FClientEntry& ClientEntry)
	{
		ClientEntry.AddInheritedReference(Client, this, Referencer, ReferenceHandle, RecursiveCallers);
	};

	FClientEntry* ClientEntry = AuthorityEntries.FindByPredicate([Client](const FClientEntry& Other)
	{
		return Other.ReplicationOwner.IsValid() && Other.ReplicationOwner->GetPlayerController() == Client;
	});

	if (ClientEntry)
	{
		AddInheritedReference(*ClientEntry);
	}
	else
	{
		AddClientEntry(Client, AddInheritedReference);
	}
}

void parameterized_property_interface::AuthorityRemoveInheritedReference(FPropertyInterfaceKey InKey, FObjectKey Referencer, FDirectReferenceHandle ReferenceHandle, TSet<parameterized_property_interface*> RecursiveCallers)
{
	if (RecursiveCallers.Contains(this))
	{
		return;
	}

	RecursiveCallers.Add(this);

	for (FClientEntry& ClientEntry : AuthorityEntries)
	{
		if (ClientEntry.Key != InKey)
		{
			continue;
		}
		
		ClientEntry.RemoveInheritedReference(this, Referencer, ReferenceHandle, RecursiveCallers);

		if (!ClientEntry.IsReferenced())
		{
			RegisterCleanUpTimer();
		}
	}
}

parameterized_property_interface* parameterized_property_interface::GetReplicationCopy(FPropertyInterfaceKey InKey) const
{
	const FClientEntry* FoundEntry = AuthorityEntries.FindByPredicate([InKey](const FClientEntry& Other) { return Other.Key == InKey; });
	return FoundEntry ? FoundEntry->ReplicationCopy : nullptr;
}

bool parameterized_property_interface::AuthorityHasDirectReference(FPropertyInterfaceKey InKey) const
{
	const FClientEntry* FoundEntry = AuthorityEntries.FindByPredicate([InKey](const FClientEntry& Other) { return Other.Key == InKey; });
	return FoundEntry != nullptr && !FoundEntry->DirectReferences.IsEmpty();
}

void parameterized_property_interface::AuthorityForEachChildKey(FPropertyInterfaceKey InKey, TFunctionRef<void(FPropertyInterfaceKey)> Predicate)
{
	// Called once per reachable node per RebuildReachablePropertyInterfaces walk.
	TRACE_CPUPROFILER_EVENT_SCOPE(parameterized_property_interface::AuthorityForEachChildKey);

	FClientEntry* FoundEntry = AuthorityEntries.FindByPredicate([InKey](const FClientEntry& Other) { return Other.Key == InKey; });
	if (FoundEntry == nullptr || !FoundEntry->ReplicationOwner.IsValid())
	{
		return;
	}

	APlayerController* Client = FoundEntry->ReplicationOwner->GetPlayerController();

	// A parked entry (no player controller) is left as it is; its children are reported as recorded without any repair.
	if (Client == nullptr)
	{
		FoundEntry->ForEachChild([&Predicate](const FChildPropertyInterface& ChildPropertyInterface)
		{
			if (ChildPropertyInterface.Key.IsValid())
			{
				Predicate(ChildPropertyInterface.Key);
			}
		});
		return;
	}

	FoundEntry->ForEachChild([this, &Predicate, FoundEntry, Client](const FChildPropertyInterface& ChildPropertyInterface)
	{
		if (parameterized_property_interface* Child = ChildPropertyInterface.PropertyInterface.Get())
		{
			// This edge is live - the mark-sweep walk just reached it. Re-issue the propagation
			// CreateChild/AddDirectReference/AddInheritedReference would have made across it, in case the
			// incremental inherited-reference bookkeeping eroded the pair away. If Child was fully
			// unreferenced, AuthorityAddInheritedReference's own AddInheritedReference recurses into Child's
			// children and repairs Child's deferred replicated pointers, so one healed edge cascades down the
			// rest of the reachable subtree instead of only clearing the destroy decision.
			FoundEntry->ForEachReferenceHandle([this, Child, Client](const FDirectReferenceHandle& ReferenceHandle)
			{
				Child->AuthorityAddInheritedReference(Client, this, ReferenceHandle, {});
			});

			// A key recorded while the child had no entry is stale. Resolving it live matters because treating
			// the child as absent here would report it unreachable and destroy a replica still pointed at.
			// Re-check after the repair above: a child with no entry a moment ago may have one now.
			const FPropertyInterfaceKey ChildKey = ChildPropertyInterface.Key.IsValid() ? ChildPropertyInterface.Key : Child->GetClientKey(Client);
			if (ChildKey.IsValid())
			{
				Predicate(ChildKey);
			}
		}
	});
}

bool parameterized_property_interface::HasCompletedLoading() const
{
	return LocalClientInstance != nullptr;
}

bool parameterized_property_interface::HasAnyReplicationCopies() const
{
	return !AuthorityEntries.IsEmpty();
}

FPropertyInterfaceKey parameterized_property_interface::GetOrCreateAuthoritativeKey()
{
	// A client-minted key would come from this process's counter and could collide with a
	// genuine server key in the client registry.
	if (!ensureMsgf(!IsClientReplicationCopy(), TEXT("GetOrCreateAuthoritativeKey is server-only; returning the replicated key unchanged")))
	{
		return AuthoritativeKey;
	}

	if (!AuthoritativeKey.IsValid())
	{
		AuthoritativeKey = FPropertyInterfaceKey::MakeKey();
		MARK_PROPERTY_DIRTY_FROM_NAME(parameterized_property_interface, AuthoritativeKey, this);
	}
	return AuthoritativeKey;
}

void parameterized_property_interface::OnPropertyChangedFromVerse(verse::string const& PropertyName)
{
	if (const FProperty* Property = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName))))
	{
		MARK_PROPERTY_DIRTY(this, Property);

		OnPropertyChanged(Property);
	}
}

void parameterized_property_interface::SetPredicts(verse::string const& PropertyName, FVerseValue const& NewValue)
{
#if WITH_VERSE_BPVM
	FProperty* Property = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(FString(PropertyName)));
	if (!ensureMsgf(Property != nullptr, TEXT("SetPredicts: property [%s] on [%s] is missing; call ignored."),
		*FString(PropertyName), *GetName()))
	{
		return;
	}

	// A Verse `any` property stores an FDynamicallyTypedValue, not raw value data, so the direct
	// copy below would write the wrong representation.
	if (!ensureMsgf(!CastField<FVerseDynamicProperty>(Property),
			TEXT("SetPredicts: property [%s] on [%s] is dynamically typed, which is not supported; call ignored."), *FString(PropertyName), *GetName()))
	{
		return;
	}

	// FVerseValue and the property share a layout for every supported property kind (this is the
	// inverse of FVerseValue::MakeFromProperty); a mismatched value type would copy the wrong layout.
	if (!ensureMsgf(&NewValue.GetType() == &UE::Verse::GetRuntimeTypeFromProperty(Property),
			TEXT("SetPredicts: value type does not match property [%s] on [%s]; call ignored."), *FString(PropertyName), *GetName()))
	{
		return;
	}

	void* Dest = Property->ContainerPtrToValuePtr<void>(this);

	// skip if value is unchanged so repeated calls during resimulation are no-ops
	if (Property->Identical(Dest, NewValue.GetDataPointer()))
	{
		return;
	}

	Property->CopySingleValue(Dest, NewValue.GetDataPointer());
	MARK_PROPERTY_DIRTY(this, Property);
	OnPropertyChanged(Property);
#else
	unimplemented();
#endif
}

void parameterized_property_interface::OnPropertyChanged(const FProperty* VerseProperty)
{
	for (FClientEntry& ClientEntry : AuthorityEntries)
	{
		UE_LOGF(LogVerseAssets, VeryVerbose, "Server: Parameter Collection with Id [%ls], named [%ls]. Value [%ls] change at [%ls] for PlayerController [%ls]", *ClientEntry.Key.ToString(), *Verse::Names::UEPropToVerseName(GetName()), *Verse::Names::UEPropToVerseName(VerseProperty->GetName()), *FDateTime::UtcNow().ToIso8601(), *GetControllerUniqueNetIdDebugString(ClientEntry.ReplicationOwner->GetPlayerController()));
	}

	// Additional help to deal with optional properties
	const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(VerseProperty);
	const void* OptionalValuePtr = nullptr;
	if (OptionalProperty)
	{
		const uint8* OptionalDataPtr = OptionalProperty->ContainerPtrToValuePtr<uint8>(this);
		OptionalValuePtr = OptionalProperty->GetValuePointerForReadIfSet(OptionalDataPtr);
	}
	const bool bIsOptionalValueUnset = OptionalProperty && (OptionalValuePtr == nullptr);

	if (LocalClientInstance)
	{
		CSV_SCOPED_TIMING_STAT_EXCLUSIVE(UI);
		AVersePerPlayerDataReplication* ClientRepData = Cast<AVersePerPlayerDataReplication>(GetOuter());
		check(ClientRepData);
		UE_LOGF(LogVerseAssets, VeryVerbose, "Client: Parameter Collection with Id [%ls] of type [%ls]. Value [%ls] changed by server, received at [%ls] for PlayerController [%ls]", *Key.ToString(), *LocalClientInstance->GetClass()->GetName(), *Verse::Names::UEPropToVerseName(VerseProperty->GetName()), *FDateTime::UtcNow().ToIso8601(), *GetControllerUniqueNetIdDebugString(ClientRepData->GetPlayerController()));

		// translate from verse to ue5 type and set the property to ClientInstance
		FUE5PropertyEntry* PropertyEntry = LocalPropertyMapping.Find(VerseProperty->GetFName());
		if (ensureMsgf(PropertyEntry, TEXT("We've received a property changed event for a property [%s] that we're not tracking"), *VerseProperty->GetFName().ToString()))
		{
			// If the changed property is a child parameter collection, we must wait for it to initialize before passing it to LocalClientInstance
			auto CheckChildNeedsInitialize = [this, VerseProperty](const FObjectProperty* ObjectProperty, const void* ValuePtr)
			{
				UObject* PropertyValue = ObjectProperty->GetObjectPropertyValue(ValuePtr);
				if (parameterized_property_interface* Child = Cast<parameterized_property_interface>(PropertyValue))
				{
					if (!Child->HasCompletedLoading())
					{
						Child->OnInitialized.AddUObject(this, &parameterized_property_interface::OnChangedPropertyWeak, MakeWeakFieldPtr(VerseProperty));
						return true;
					}
				}

				return false;
			};
			if (const FObjectProperty* ObjectProperty = CastField<const FObjectProperty>(VerseProperty))
			{
				if (ObjectProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
				{
					const void* ValuePtr = ObjectProperty->ContainerPtrToValuePtr<void>(this);
					if (CheckChildNeedsInitialize(ObjectProperty, ValuePtr))
					{
						return;
					}
				}
				//TODO: The following code was added to fix FORT-1052539. It could eventually be removed in the future.
				//Note: GetOnAssetPathNameReplicated in verse asset should probably removed at the same time.
				else if (ObjectProperty->PropertyClass->IsChildOf(UVerseAssetPtr::StaticClass()))
				{
					void const* SourceAddress = ObjectProperty->ContainerPtrToValuePtr<void>(this);
					UObject* ObjectInstance = ObjectProperty->GetObjectPropertyValue(SourceAddress);
					if (UVerseAssetPtr* VerseAssetPtr = Cast<UVerseAssetPtr>(ObjectInstance))
					{
						VerseAssetPtr->GetOnAssetPathNameReplicated().RemoveAll(this);
						VerseAssetPtr->GetOnAssetPathNameReplicated().AddUObject(this, &parameterized_property_interface::OnChangedPropertyWeak, MakeWeakFieldPtr(VerseProperty));
					}
				}
			}
			else if (const FArrayProperty* ArrayProperty = CastField<const FArrayProperty>(VerseProperty))
			{
				const FObjectProperty* InnerObjectProperty = CastField<const FObjectProperty>(ArrayProperty->Inner);
				if (InnerObjectProperty && InnerObjectProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
				{
					void* ArrayValuePtr = ArrayProperty->ContainerPtrToValuePtr<void>(this);
					FScriptArrayHelper ArrayHelper = FScriptArrayHelper(ArrayProperty, ArrayValuePtr);
					for (int32 i = 0; i < ArrayHelper.Num(); ++i)
					{
						const void* ValuePtr = ArrayHelper.GetElementPtr(i);
						if (CheckChildNeedsInitialize(InnerObjectProperty, ValuePtr))
						{
							return;
						}
					}
				}
			}
			else if (OptionalProperty && !bIsOptionalValueUnset)
			{
				if (const FObjectProperty* OptionalObjectProperty = CastField<FObjectProperty>(OptionalProperty->GetValueProperty()))
				{
					if (OptionalObjectProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
					{
						if (CheckChildNeedsInitialize(OptionalObjectProperty, OptionalValuePtr))
						{
							return;
						}
					}
				}
				else if (const FArrayProperty* OptionalArrayProperty = CastField<const FArrayProperty>(OptionalProperty->GetValueProperty()))
				{
					const FObjectProperty* InnerObjectProperty = CastField<const FObjectProperty>(OptionalArrayProperty->Inner);
					if (InnerObjectProperty)
					{
						ensureMsgf(!InnerObjectProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()), TEXT("Optional array properties are not currently supported by parameterized_property_interface"));
					}
				}
			}

			if (Private::FPropertyConversion::CopyCompleteValue_InContainer_VerseToUnreal(GetWorld(), this, LocalClientInstance, VerseProperty, PropertyEntry->Property))
			{
				TGuardValue<UE::FieldNotification::FFieldId> Guard(FieldModifiedFromServer, PropertyEntry->FieldId);
				LocalClientInstance->BroadcastFieldValueChanged(PropertyEntry->FieldId);
			}
		}
	}

	bool bDefaultCopy = true;
	// A child PropertyInterface value changed? need to remove an old child and add a new child.
	const FObjectProperty* VerseObjectProperty = OptionalProperty ? CastField<const FObjectProperty>(OptionalProperty->GetValueProperty()) : CastField<FObjectProperty>(VerseProperty);
	if (VerseObjectProperty)
	{
		if (VerseObjectProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
		{
			bDefaultCopy = false;
			for (FClientEntry& ClientEntry : AuthorityEntries)
			{
				bool bMarkAsRepDirty = false;
				if (FChildPropertyInterface* PropertyInterfaceChild = ClientEntry.PropertyInterfaceChildrenByPropertyName.Find(VerseProperty->GetFName()))
				{
					if (parameterized_property_interface* Child = PropertyInterfaceChild->PropertyInterface.Get())
					{
						ClientEntry.ForEachReferenceHandle([this, Child, &bMarkAsRepDirty, InKey = PropertyInterfaceChild->Key](const FDirectReferenceHandle& ReferenceHandle)
						{
							Child->AuthorityRemoveInheritedReference(InKey, this, ReferenceHandle, {});
							bMarkAsRepDirty = true;
						});
					}
					ClientEntry.PropertyInterfaceChildrenByPropertyName.Remove(VerseProperty->GetFName());
				}

				if (ensure(ClientEntry.ReplicationOwner.IsValid()) && !bIsOptionalValueUnset)
				{
					// NB. they are TNonNullPtr. Null value will not be set
					if (parameterized_property_interface* Child = Cast<parameterized_property_interface>(VerseObjectProperty->GetObjectPropertyValue_InContainer(OptionalValuePtr ? OptionalValuePtr : this)))
					{
						CreateChild(ClientEntry, Child, VerseProperty);
						bMarkAsRepDirty = true;
					}
				}

				if (bMarkAsRepDirty)
				{
					UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(ClientEntry.ReplicationCopy.Get(), VerseProperty->RepIndex, VerseProperty->GetFName());

					if (ClientEntry.ReplicationOwner.IsValid())
					{
						ClientEntry.ReplicationOwner->ForceNetUpdate();
					}
				}
			}
		}
		else if (VerseObjectProperty->PropertyClass->IsChildOf(message::StaticClass()))
		{
			if (message* VerseMessage = Cast<message>(VerseObjectProperty->GetObjectPropertyValue_InContainer(OptionalValuePtr ? OptionalValuePtr : this)))
			{
				FLocalizableMessage LocalizableMessage = IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(VerseMessage, this);

				for (FClientEntry& ClientEntry : AuthorityEntries)
				{
					check(ClientEntry.ReplicationCopy);
					ClientEntry.ReplicationCopy->MessageReplicatorArray.AddOrReplace(VerseProperty->GetFName(), LocalizableMessage);

					if (ClientEntry.ReplicationOwner.IsValid())
					{
						ClientEntry.ReplicationOwner->ForceNetUpdate();
					}
				}
			}

			bDefaultCopy = false;
		}
	}

	// An array of PropertyInterfaces changed? need to remove old elements and add new elements.
	const FArrayProperty* VerseArrayProperty = OptionalProperty ? CastField<const FArrayProperty>(OptionalProperty->GetValueProperty()) : CastField<FArrayProperty>(VerseProperty);
	if (VerseArrayProperty)
	{
		if (const FObjectProperty* ElementProperty = CastField<const FObjectProperty>(VerseArrayProperty->Inner))
		{
			if (ElementProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
			{
				ensureMsgf(!OptionalProperty, TEXT("Optional child arrays of property_interfaces are not currently supported in parameterized_property_interface"));

				bDefaultCopy = false;

				for (FClientEntry& ClientEntry : AuthorityEntries)
				{
					// copy the array property itself
					check(ClientEntry.ReplicationCopy);
					VerseProperty->CopyCompleteValue_InContainer(ClientEntry.ReplicationCopy.Get(), this);

					// replicate each property interface element
					void* SourceAddressReplicated = VerseArrayProperty->ContainerPtrToValuePtr<void>(ClientEntry.ReplicationCopy.Get());
					FScriptArrayHelper VerseArrayReplicated = FScriptArrayHelper(VerseArrayProperty, SourceAddressReplicated);

					// Convert the replicated script array to TArray for ease of use
					TArray<parameterized_property_interface*> NewReplicatedArray;
					NewReplicatedArray.Reserve(VerseArrayReplicated.Num());
					for (int32 ArrayIndex = 0; ArrayIndex < VerseArrayReplicated.Num(); ++ArrayIndex)
					{
						void* ValuePtr = VerseArrayReplicated.GetElementPtr(ArrayIndex);
						parameterized_property_interface* ReplicatedElement = Cast<parameterized_property_interface>(ElementProperty->GetObjectPropertyValue(ValuePtr));

						// We add elements here even if they're null to maintain the original index.
						NewReplicatedArray.Add(ReplicatedElement);
					}
					
					// Elements to keep from the previous array and their reference count.
					TMap<parameterized_property_interface*, int32> ElementsToKeep;

					if (TArray<FChildPropertyInterface>* ExistingArray = ClientEntry.PropertyInterfaceArraysByPropertyName.Find(VerseArrayProperty->GetFName()))
					{
						// Step 1. detect all elements that are the same between old and new array and their reference counts in the new array.
						for (const parameterized_property_interface* ReplicatedElement : NewReplicatedArray)
						{
							if (ReplicatedElement)
							{
								FChildPropertyInterface* FoundElement = ExistingArray->FindByPredicate([ReplicatedElement](const FChildPropertyInterface& Other) { return Other.PropertyInterface.Get() == ReplicatedElement; });
								if (FoundElement)
								{
									if (parameterized_property_interface* FoundPropertyInterface = FoundElement->PropertyInterface.Get())
									{
										int32* Count = ElementsToKeep.Find(FoundPropertyInterface);
										if (Count == nullptr)
										{
											ElementsToKeep.Add(TTuple<parameterized_property_interface*, int32>(FoundPropertyInterface, 1));
										}
										else
										{
											*Count += 1;
										}
									}
								}
							}
						}

						// Step 2. remove the references to elements in the old array that we know we won't be using and then clear out the array.
						for (int32 ArrayIndex = ExistingArray->Num() - 1; ArrayIndex >= 0; --ArrayIndex)
						{
							const FChildPropertyInterface& ExistingElement = (*ExistingArray)[ArrayIndex];

							if (parameterized_property_interface* ExistingPropertyInterface = ExistingElement.PropertyInterface.Get())
							{
								int32* Count = ElementsToKeep.Find(ExistingPropertyInterface);
								if (Count == nullptr || *Count < 1)
								{
									ClientEntry.ForEachReferenceHandle([this, ExistingPropertyInterface, InKey = ExistingElement.Key](const FDirectReferenceHandle& ReferenceHandle)
									{
										ExistingPropertyInterface->AuthorityRemoveInheritedReference(InKey, this, ReferenceHandle, {});
									});
								}
								if (Count)
								{
									*Count -= 1;
								}
							}
							ExistingArray->RemoveAt(ArrayIndex);
						}
						ensure(ExistingArray->Num() == 0);

					}

					// Step 3. Create the new replicated elements
					if (ensure(ClientEntry.ReplicationOwner.IsValid()))
					{
						for (int32 Index = 0; Index < NewReplicatedArray.Num(); ++Index)
						{
							// NB. they are TNonNullPtr. Null value will not be set
							if (parameterized_property_interface* ReplicatedElement = NewReplicatedArray[Index])
							{
								CreateArrayElement(ClientEntry, ReplicatedElement, ElementProperty, VerseArrayReplicated.GetElementPtr(Index), VerseArrayProperty->GetFName(), Index);
							}
						}
					}
					UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(ClientEntry.ReplicationCopy.Get(), VerseProperty->RepIndex, VerseProperty->GetFName());

					if (ClientEntry.ReplicationOwner.IsValid())
					{
						ClientEntry.ReplicationOwner->ForceNetUpdate();
					}
				}
			}
			else if (ElementProperty->PropertyClass->IsChildOf(message::StaticClass()))
			{
				void* SourceAddressReplicated = VerseArrayProperty->ContainerPtrToValuePtr<void>(this);
				FScriptArrayHelper VerseArrayReplicated = FScriptArrayHelper(VerseArrayProperty, SourceAddressReplicated);

				for (int32 Index = 0; Index < VerseArrayReplicated.Num(); ++Index)
				{
					void* ValuePtr = VerseArrayReplicated.GetElementPtr(Index);
					if (message* VerseMessage = Cast<message>(ElementProperty->GetObjectPropertyValue(ValuePtr)))
					{
						FLocalizableMessage LocalizableMessage = IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(VerseMessage, this);

						for (FClientEntry& ClientEntry : AuthorityEntries)
						{
							check(ClientEntry.ReplicationCopy);
							ClientEntry.ReplicationCopy->MessageReplicatorArray.AddOrReplace(VerseArrayProperty->GetFName(), LocalizableMessage, Index);

							if (ClientEntry.ReplicationOwner.IsValid())
							{
								ClientEntry.ReplicationOwner->ForceNetUpdate();
							}
						}
					}
				}

				bDefaultCopy = false;
			}
		}
	}
	else if (!AuthorityEntries.IsEmpty() && IsSubscribable(VerseProperty))
	{
		for (FClientEntry& ClientEntry : AuthorityEntries)
		{
			bool bDidHandlePropertyChange = false;
			for (const TSubclassOf<UPropertyInterfaceValueBase>& PropertyInterfaceValueType : UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes())
			{
				if (PropertyInterfaceValueType.GetDefaultObject()->CheckHandleSubscribablePropertyValueChanged(this, ClientEntry.ReplicationCopy, VerseProperty))
				{
					bDidHandlePropertyChange = true;
					break;
				}
			}

			if (!bDidHandlePropertyChange)
			{
				//If you are there, it means that an unsupported type was used. Investigate why we are here, or add support for this new type everywhere if desired.
				checkNoEntry();
			}

			if (ClientEntry.ReplicationOwner.IsValid())
			{
				ClientEntry.ReplicationOwner->ForceNetUpdate();
			}
		}
	}

	// (If not PropertyInterface, then) Copy the value of each entry to the child that will be replicated.
	if (bDefaultCopy)
	{
		for (FClientEntry& ClientEntry : AuthorityEntries)
		{
			check(ClientEntry.ReplicationCopy);
			VerseProperty->CopyCompleteValue_InContainer(ClientEntry.ReplicationCopy.Get(), this);
			UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(ClientEntry.ReplicationCopy.Get(), VerseProperty->RepIndex, VerseProperty->GetFName());

			if (ClientEntry.ReplicationOwner.IsValid())
			{
				ClientEntry.ReplicationOwner->ForceNetUpdate();
			}
		}
	}
}

void parameterized_property_interface::PostLoadSubobjects(FObjectInstancingGraph* OuterInstanceGraph)
{
	FObjectInstancingGraph InstanceGraph;

	bool bEnablePostLoadHack = true;
	if (UVerseClass* VerseClass = Cast<UVerseClass>(GetClass()))
	{
		bEnablePostLoadHack &= VerseClass->HasInstancedSemantics();
	}

	// Note: Do not remove this code - it is required for backwards compatibility.
	if (bEnablePostLoadHack)
	{
		if (OuterInstanceGraph == nullptr)
		{
			// Same as graph init in UObject::PostLoadSubobjects
			InstanceGraph.SetDestinationRoot(this);
			InstanceGraph.SetLoadingObject(true);
			OuterInstanceGraph = &InstanceGraph;
		}

		for (FProperty* Property = GetClass()->PropertyLink; Property; Property = Property->PropertyLinkNext)
		{
			FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
			if (ObjectProperty && ObjectProperty->PropertyClass && ObjectProperty->HasAnyPropertyFlags(CPF_InstancedReference) && (
				ObjectProperty->PropertyClass->IsChildOf(verse::message::StaticClass()) ||
				ObjectProperty->PropertyClass->IsChildOf(UVerseAssetPtr::StaticClass())))
			{
				const UObject* Object = ObjectProperty->GetObjectPropertyValue_InContainer(this);
				const UObject* Outer = Object ? Object->GetOuter() : nullptr;
				const UObject* Archetype = GetArchetype();
				if (Object && (Outer != this) && (Outer != Archetype))
				{
					OuterInstanceGraph->AddPropertyToSubobjectExclusionList(ObjectProperty);
				}
			}
		}
	}

	Super::PostLoadSubobjects(OuterInstanceGraph);
}

void parameterized_property_interface::BeginDestroy()
{
	Super::BeginDestroy();

	if (bPostNetReceived && AuthoritativeKey.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			if (UVersePropertyInterfaceClientRegistrySubsystem* Registry = World->GetSubsystem<UVersePropertyInterfaceClientRegistrySubsystem>())
			{
				Registry->UnregisterReplicationCopy(AuthoritativeKey, this);
			}
		}
	}

	MessageReplicatorArray.Items.Empty();

	if (CleanUpHandle.IsValid())
	{
		FTSTicker::RemoveTicker(CleanUpHandle);
		CleanUpHandle.Reset();
	}

	for (FClientEntry& ClientEntry : AuthorityEntries)
	{
		if (ClientEntry.ReplicationOwner.IsValid())
		{
			ClientEntry.ReplicationOwner->OnPerPlayerDataReplicationDestroyed.RemoveAll(this);
		}
		ClientEntry.RemoveAllReferences(this);
		ClientEntry.CleanUpSubObjects();
	}
}

#if WITH_VERSE_BPVM
FName parameterized_property_interface::GetSubscribableFunctionName(const FProperty* Property)
{
	//TODO: implement a better way to get the verse path than stealing it from the Replication notification function!
	FString PackageVersePath = Verse::Names::UEFuncToVerseName(Property->RepNotifyFunc.ToString());
	const int32 EndOfPath = PackageVersePath.Find(")");
	if (EndOfPath == INDEX_NONE || EndOfPath == PackageVersePath.Len())
	{
		return FName();
	}

	PackageVersePath = PackageVersePath.Left(EndOfPath + 1);

	const FString VariableName = Verse::Names::UEPropToVerseName(Property->GetName());
	const FString VariableType = [Property]() -> FString
	{
		for (const TSubclassOf<UPropertyInterfaceValueBase>& PropertyInterfaceValueType : UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes())
		{
			const FString Result = PropertyInterfaceValueType.GetDefaultObject()->GetVerseValueTypeNameString(Property);
			if (!Result.IsEmpty())
			{
				return Result;
			}
		}

		//If you are there, it means that an unsupported type was used. Investigate why we are here, or add support for this new type everywhere if desired.
		checkNoEntry();
		return TEXT("");
	}
	();

	TStringBuilder<1024> FunctionName;
	FunctionName.Append(PackageVersePath);
	FunctionName.Append("Set");
	FunctionName.Append(VariableName);
	FunctionName.Append("(:");
	FunctionName.Append(VariableType);
	FunctionName.Append(")");

	return Verse::Names::VerseFuncToUEFName(FunctionName);
}
#else
FUtf8String parameterized_property_interface::GetDecoratedFunctionName(const FProperty* Property)
{
	//TODO: implement a better way to get the verse path than stealing it from the Replication notification function!
	FString PackageVersePath = Verse::Names::UEFuncToVerseName(Property->RepNotifyFunc.ToString());
	const int32 EndOfPath = PackageVersePath.Find(")");
	if (EndOfPath == INDEX_NONE || EndOfPath == PackageVersePath.Len())
	{
		return FUtf8String();
	}

	PackageVersePath = PackageVersePath.Left(EndOfPath + 1);

	const FString VariableName = Verse::Names::UEPropToVerseName(Property->GetName());
	const FString VariableType = [Property]() -> FString
	{
		for (const TSubclassOf<UPropertyInterfaceValueBase>& PropertyInterfaceValueType : UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes())
		{
			const FString Result = PropertyInterfaceValueType.GetDefaultObject()->GetVerseValueTypeNameString(Property);
			if (!Result.IsEmpty())
			{
				return Result;
			}
		}

		checkNoEntry(); //Unsupported type!
		return TEXT("");
	}
	();

	TUtf8StringBuilder<1024> FunctionName;
	FunctionName.Append(PackageVersePath);
	FunctionName.Append("Set");
	FunctionName.Append(VariableName);
	FunctionName.Append("(:");
	FunctionName.Append(VariableType);
	FunctionName.Append(")");

	return FUtf8String(FunctionName.ToView());
}
#endif

bool parameterized_property_interface::IsSubscribable(const FProperty* Property) const
{
	property_interface_UE5_definition* DefinitionPtr = UE5Class.Get().Get();
	if (UPropertyInterfaceGeneratedClass* DefinitionClass = CastChecked<UPropertyInterfaceGeneratedClass>(DefinitionPtr->Get(), ECastCheckedType::NullAllowed))
	{
		FName VerseName = Verse::Names::UEPropToVerseFName(Property->GetFName());
		FProperty* UE5Property = DefinitionClass->FindPropertyByName(VerseName);
		if (UE5Property)
		{
			if (!UE5Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
			{
				return true;
			}
		}
	}
	return false;
}

void parameterized_property_interface::PostNetReceive()
{
	Super::PostNetReceive();

	if (!bPostNetReceived)
	{
		bPostNetReceived = true;

		// Index this copy by AuthoritativeKey so other systems can find it (see
		// UVersePropertyInterfaceClientRegistrySubsystem::FindReplicationCopy). The key is
		// part of the initial replication payload, so it is set before this point.
		if (AuthoritativeKey.IsValid())
		{
			if (UWorld* World = GetWorld())
			{
				if (UVersePropertyInterfaceClientRegistrySubsystem* Registry = World->GetSubsystem<UVersePropertyInterfaceClientRegistrySubsystem>())
				{
					Registry->RegisterReplicationCopy(AuthoritativeKey, this);
				}
			}
		}

		OnPropertyInterfaceJustReplicated();
	}
}

void parameterized_property_interface::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	UVerseClass* CurrentClass = Cast<UVerseClass>(GetClass());
	while (CurrentClass != nullptr && !CurrentClass->IsNativeBound())
	{
		for (TFieldIterator<FProperty> It(CurrentClass, EFieldIteratorFlags::ExcludeSuper); It; ++It)
		{
			FProperty* Prop = *It;
			if (Prop != NULL && Prop->GetPropertyFlags() & CPF_Net)
			{
#if WITH_EDITOR
				if ((GWorld && GWorld->GetNetMode() == NM_Client) || !IsSubscribable(Prop))
#elif WITH_SERVER_CODE // Server only so that client doesn't sync load the parameter collection in IsSubscribable()
				if (!IsSubscribable(Prop)) // Subscribable properties use their own replication mechanism.
#endif
				{
					OutLifetimeProps.AddUnique(FLifetimeProperty(Prop->RepIndex, COND_None, REPNOTIFY_OnChanged, true));
				}
			}
		}

		CurrentClass = Cast<UVerseClass>(CurrentClass->GetSuperClass());
	}
}

void parameterized_property_interface::OnPropertyInterfaceJustReplicated()
{
	check(LocalClientInstance == nullptr);
	check(AuthorityEntries.IsEmpty());
	LocalPropertyMapping.Reset();
	if (LoadHandle)
	{
		LoadHandle->CancelHandle();
		LoadHandle.Reset();
	}

	UE_LOGF(LogVerseAssets, VeryVerbose, "A property interface asset just replicated.");

	if (CVarVerseClientAsyncLoadPropertyInterfaces.GetValueOnGameThread())
	{
		if (CVarVerseClientAsyncLoadPropertyInterfacesDelay.GetValueOnGameThread() > 0.f)
		{
			FTimerHandle TimerHandle;
			GetWorld()->GetTimerManager().SetTimer(TimerHandle, FTimerDelegate::CreateWeakLambda(this, [this]()
			{
				property_interface_UE5_definition* DefinitionPtr = UE5Class.Get().Get();
				LoadHandle = DefinitionPtr->AsyncLoad(FStreamableDelegate::CreateUObject(this, &parameterized_property_interface::OnPropertyInterfaceObjectLoaded));
			}), CVarVerseClientAsyncLoadPropertyInterfacesDelay.GetValueOnGameThread(), false);
		}
		else
		{
			property_interface_UE5_definition* DefinitionPtr = UE5Class.Get().Get();
			LoadHandle = DefinitionPtr->AsyncLoad(FStreamableDelegate::CreateUObject(this, &parameterized_property_interface::OnPropertyInterfaceObjectLoaded));
		}
	}
	else
	{
		OnPropertyInterfaceObjectLoaded();
	}
}
	
void parameterized_property_interface::OnPropertyInterfaceObjectLoaded()
{
	LoadHandle.Reset();
	property_interface_UE5_definition* DefinitionPtr = UE5Class.Get().Get();
	UPropertyInterfaceGeneratedClass* DefinitionClass = CastChecked<UPropertyInterfaceGeneratedClass>(DefinitionPtr->Get(), ECastCheckedType::NullAllowed);
	ensureMsgf(DefinitionClass, TEXT("Failed to load property interface class [%s]"), *DefinitionPtr->GetSoftObjectPath().ToString());
	if (DefinitionClass == nullptr)
	{
		UE_LOGF(LogVerseAssets, Error, "Failed to load property interface class [%ls]", *DefinitionPtr->GetSoftObjectPath().ToString());
		return;
	}
	LocalClientInstance = NewObject<UPropertyInterface>(this, DefinitionClass);
	UE_LOGF(LogVerseAssets, VeryVerbose, "Local Instance created for property interface %ls]", *LocalClientInstance->GetName());

	// Initialize the property mapping and copy the default values
	for (TFieldIterator<FProperty> VersePropertyIt(GetClass()); VersePropertyIt; ++VersePropertyIt)
	{
		FName VerseName = Verse::Names::UEPropToVerseFName(VersePropertyIt->GetFName());
		FProperty* UE5Property = DefinitionClass->FindPropertyByName(VerseName);
		UE::FieldNotification::FFieldId FieldId = LocalClientInstance->GetFieldNotificationDescriptor().GetField(DefinitionClass, VerseName);
		if (UE5Property)
		{
			LocalPropertyMapping.Add(VersePropertyIt->GetFName(), {FieldId, UE5Property});
			OnPropertyChanged(*VersePropertyIt);

			if (IsSubscribable(*VersePropertyIt))
			{
				//Only add the delegate on the properties that are 2 way / subscribable.
				LocalClientInstance->AddFieldValueChangedDelegate(FieldId, INotifyFieldValueChanged::FFieldValueChangedDelegate::CreateUObject(this, &parameterized_property_interface::OnLocalClientPropertyChanged));
			}
		}
	}

	MessageReplicatorArray.OwningPropertyInterface = this;
	for (const FPropertyInterfaceMessageReplicatorItem& Item : MessageReplicatorArray.Items)
	{
		OnMessageReplicated(Item.PropertyName, Item.ArrayIndex, Item.Message);
	}

	OnInitialized.Broadcast();
	OnInitialized.Clear();
	LocalOnClientInstanceCreated.Broadcast(this);
}

void parameterized_property_interface::OnChangedPropertyWeak(TWeakFieldPtr<const FProperty> Property)
{
	if (const FProperty* ChangedProperty = Property.Get())
	{
		OnPropertyChanged(ChangedProperty);
	}
}

void parameterized_property_interface::OnReplicationOwnerDestroyed(FPropertyInterfaceKey InKey)
{
	const int32 EntryIndex = AuthorityEntries.IndexOfByPredicate([InKey](const FClientEntry& Other) { return Other.Key == InKey; });
	if (EntryIndex != INDEX_NONE)
	{
		FClientEntry& FoundEntry = AuthorityEntries[EntryIndex];
		FoundEntry.CleanUpSubObjects();
		AuthorityEntries.RemoveAtSwap(EntryIndex);
	}
}

//TODO FORT-800693: ensure we handle properly arrays, vector,...
void parameterized_property_interface::OnLocalClientPropertyChanged(UObject* InSourceObject, UE::FieldNotification::FFieldId InFieldId)
{
	if (FieldModifiedFromServer == InFieldId)
	{
		return; //The current modification come from the server, we must not notify the server in return.
	}

	check(AuthorityEntries.IsEmpty()); //Validate we are not called on the server.

	property_interface_UE5_definition* DefinitionPtr = UE5Class.Get().Get();
	UPropertyInterfaceGeneratedClass* DefinitionClass = CastChecked<UPropertyInterfaceGeneratedClass>(DefinitionPtr->Get(), ECastCheckedType::NullAllowed);
	if (DefinitionClass == nullptr)
	{
		UE_LOGF(LogVerseAssets, Error, "Failed to load property interface class [%ls]", *DefinitionPtr->GetSoftObjectPath().ToString());
		return;
	}

	FProperty* UE5Property = DefinitionClass->FindPropertyByName(InFieldId.GetName());
	FProperty* VerseProperty = GetClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(*InFieldId.GetName().ToString()));

	if (UE5Property != nullptr && VerseProperty != nullptr)
	{
		if (!UE5Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
		{
			if (Private::FPropertyConversion::CopyCompleteValue_InContainer_UnrealToVerse(GetWorld(), LocalClientInstance, this, UE5Property, VerseProperty))
			{
				AVersePerPlayerDataReplication* ClientRepData = Cast<AVersePerPlayerDataReplication>(GetOuter());
				if (ClientRepData)
				{
					UE_LOGF(LogVerseAssets, VeryVerbose, "Client: Sending to server Parameter Collection [%ls - %ls]'s Value [%ls] change at [%ls] for PlayerController [%ls]", *Key.ToString(), *Verse::Names::UEPropToVerseName(GetName()), *InFieldId.GetName().ToString(), *FDateTime::UtcNow().ToIso8601(), *GetControllerUniqueNetIdDebugString(ClientRepData->GetPlayerController()));

					bool bDidSendValueToServer = false;
					for (const TSubclassOf<UPropertyInterfaceValueBase>& PropertyInterfaceValueType : UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes())
					{
						if (PropertyInterfaceValueType.GetDefaultObject()->SendLocalValueToServer(Key, InFieldId.GetName(), this, VerseProperty))
						{
							bDidSendValueToServer = true;
							break;
						}
					}

					if (!bDidSendValueToServer)
					{
						//If you are there, it means that an unsupported type was used. Investigate why we are here, or add support for this new type everywhere if desired.
						checkNoEntry();
					}
				}
			}
		}
	}
}

void parameterized_property_interface::CreateChild(FClientEntry& ClientEntry, parameterized_property_interface* Child, const FProperty* Property)
{
	if (ensure(ClientEntry.ReplicationOwner.IsValid()))
	{
		APlayerController* Client = ClientEntry.ReplicationOwner->GetPlayerController();

		// No player controller means the entry's replication actor is parked: its player left and may come back. Nothing is
		// recorded or propagated for the child until a player is attached again; the island records and replicates it when it
		// next sets this property for the returning player.
		if (Client == nullptr)
		{
			return;
		}
		FChildPropertyInterface& NewChildPropertyInterface = ClientEntry.PropertyInterfaceChildrenByPropertyName.FindOrAdd(Property->GetFName());
		NewChildPropertyInterface.PropertyInterface = Child;

		ClientEntry.ForEachReferenceHandle([this, Child, Client](const FDirectReferenceHandle& ReferenceHandle)
		{
			Child->AuthorityAddInheritedReference(Client, this, ReferenceHandle, {});
			return true;
		});

		if (!SetChildReplicatedPointer(ClientEntry, NewChildPropertyInterface, Child, Property))
		{
			UE_LOGF(LogVerseAssets, Verbose, "Deferring replicated pointer for child [%ls] of [%ls] client [%ls]: entry holds no reference handles", *Verse::Names::UEPropToVerseName(Child->GetName()), *Verse::Names::UEPropToVerseName(GetName()), *GetControllerUniqueNetIdDebugString(Client));
		}
	}
}

bool parameterized_property_interface::SetChildReplicatedPointer(FClientEntry& ClientEntry, FChildPropertyInterface& ChildEntry, parameterized_property_interface* Child, const FProperty* Property)
{
	if (!ClientEntry.ReplicationOwner.IsValid() || !ClientEntry.ReplicationCopy)
	{
		return false;
	}

	// Refresh the key rather than trusting the recorded one: a key captured while the child had no entry is
	// invalid, and an invalid key silently no-ops the matching AuthorityRemoveInheritedReference later.
	// A parked entry (no player controller) keeps its deferred pointer until a player is attached again.
	if (ClientEntry.ReplicationOwner->GetPlayerController() == nullptr)
	{
		return false;
	}

	ChildEntry.Key = Child->GetClientKey(ClientEntry.ReplicationOwner->GetPlayerController());

	// The child has no replication copy until it holds at least one reference. When this entry is
	// unreferenced the caller added none, so there is nothing to point at yet. Writing the null through
	// would strand the client on it permanently, because only a later property set rewrites the pointer.
	UObject* NewReplicatedValue = Child->GetReplicationCopy(ChildEntry.Key);
	if (NewReplicatedValue == nullptr)
	{
		return false;
	}

	if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		uint8* OptionalValuePtr = OptionalProperty->ContainerPtrToValuePtr<uint8>(ClientEntry.ReplicationCopy.Get());
		void* ValuePtr = OptionalProperty->MarkSetAndGetInitializedValuePointerToReplace(OptionalValuePtr);
		if (!ensure(ValuePtr))
		{
			return false;
		}

		const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(OptionalProperty->GetValueProperty());
		ObjectProperty->SetObjectPropertyValue_InContainer(ValuePtr, NewReplicatedValue, 0);
	}
	else
	{
		const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
		ObjectProperty->SetObjectPropertyValue_InContainer(ClientEntry.ReplicationCopy.Get(), NewReplicatedValue, 0);
	}

	return true;
}

bool parameterized_property_interface::SetArrayElementReplicatedPointer(FClientEntry& ClientEntry, FChildPropertyInterface& ChildEntry, parameterized_property_interface* Child, const FObjectProperty* ArrayElementProperty, void* ElementSourceAddress)
{
	if (!ClientEntry.ReplicationOwner.IsValid())
	{
		return false;
	}

	// A parked entry (no player controller) keeps its deferred pointer until a player is attached again.
	if (ClientEntry.ReplicationOwner->GetPlayerController() == nullptr)
	{
		return false;
	}

	ChildEntry.Key = Child->GetClientKey(ClientEntry.ReplicationOwner->GetPlayerController());

	UObject* NewReplicatedValue = Child->GetReplicationCopy(ChildEntry.Key);
	if (NewReplicatedValue == nullptr)
	{
		return false;
	}

	ArrayElementProperty->SetObjectPropertyValue(ElementSourceAddress, NewReplicatedValue);
	return true;
}

UObject* parameterized_property_interface::GetChildReplicatedPointer(const FClientEntry& ClientEntry, const FProperty* Property) const
{
	if (!ClientEntry.ReplicationCopy)
	{
		return nullptr;
	}

	if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(OptionalProperty->GetValueProperty());
		const uint8* OptionalValuePtr = OptionalProperty->ContainerPtrToValuePtr<uint8>(ClientEntry.ReplicationCopy.Get());
		const void* ValuePtr = OptionalProperty->GetValuePointerForReadIfSet(OptionalValuePtr);

		return (ObjectProperty != nullptr && ValuePtr != nullptr) ? ObjectProperty->GetObjectPropertyValue_InContainer(ValuePtr) : nullptr;
	}

	if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
	{
		return ObjectProperty->GetObjectPropertyValue_InContainer(ClientEntry.ReplicationCopy.Get());
	}

	return nullptr;
}

void parameterized_property_interface::RepairChildReplicatedPointers(FClientEntry& ClientEntry)
{
	// This is the genuine-healing-work half of the fix; AuthorityForEachChildKey's dedup check filters out the
	// already-correct case before it gets here, so this scope's Count should track actual erosion events, not
	// rebuild frequency. ReferenceRepairs (below) counts individual repaired children/elements, which is finer
	// grained than this scope's call count when one entry has several deferred pointers at once.
	TRACE_CPUPROFILER_EVENT_SCOPE(parameterized_property_interface::RepairChildReplicatedPointers);

	// AddClientEntry runs its initializer, and therefore the reference adds that call this, before the
	// replication copy exists. Its own CreateChild pass populates the children afterwards.
	if (!ClientEntry.ReplicationOwner.IsValid() || !ClientEntry.ReplicationCopy)
	{
		return;
	}

	bool bMarkAsRepDirty = false;

	for (TPair<FName, FChildPropertyInterface>& ChildPair : ClientEntry.PropertyInterfaceChildrenByPropertyName)
	{
		parameterized_property_interface* Child = ChildPair.Value.PropertyInterface.Get();
		if (Child == nullptr)
		{
			continue;
		}

		const FProperty* Property = GetClass()->FindPropertyByName(ChildPair.Key);
		if (Property == nullptr)
		{
			continue;
		}

		// Compare against the value the child should have rather than testing for null. A property set that
		// landed while this entry was unreferenced leaves the pointer on the previous child's replica, which
		// breaks the same way as a null once that replica is swept. An unset optional reads as null here,
		// which is also the deferred state, since SetChildReplicatedPointer bails before marking it set.
		const UObject* PreviousValue = GetChildReplicatedPointer(ClientEntry, Property);
		if (SetChildReplicatedPointer(ClientEntry, ChildPair.Value, Child, Property) && GetChildReplicatedPointer(ClientEntry, Property) != PreviousValue)
		{
			UE_LOGF(LogVerseAssets, Verbose, "Repaired deferred replicated pointer for child [%ls] of [%ls] client [%ls]", *Verse::Names::UEPropToVerseName(Child->GetName()), *Verse::Names::UEPropToVerseName(GetName()), *GetControllerUniqueNetIdDebugString(ClientEntry.ReplicationOwner->GetPlayerController()));
			UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(ClientEntry.ReplicationCopy.Get(), Property->RepIndex, ChildPair.Key);
			bMarkAsRepDirty = true;
			TRACE_COUNTER_INCREMENT(COUNTER_VersePropertyInterface_ReferenceRepairs);
		}
	}

	for (TPair<FName, TArray<FChildPropertyInterface>>& ArrayPair : ClientEntry.PropertyInterfaceArraysByPropertyName)
	{
		const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(GetClass()->FindPropertyByName(ArrayPair.Key));
		const FObjectProperty* ElementProperty = ArrayProperty ? CastField<FObjectProperty>(ArrayProperty->Inner) : nullptr;
		if (ElementProperty == nullptr)
		{
			continue;
		}

		void* ArrayAddress = ArrayProperty->ContainerPtrToValuePtr<void>(ClientEntry.ReplicationCopy.Get());
		FScriptArrayHelper ArrayHelper(ArrayProperty, ArrayAddress);

		for (FChildPropertyInterface& ChildEntry : ArrayPair.Value)
		{
			parameterized_property_interface* Child = ChildEntry.PropertyInterface.Get();
			if (Child == nullptr || !ArrayHelper.IsValidIndex(ChildEntry.SourceArrayIndex))
			{
				continue;
			}

			void* ElementAddress = ArrayHelper.GetElementPtr(ChildEntry.SourceArrayIndex);

			const UObject* PreviousValue = ElementProperty->GetObjectPropertyValue(ElementAddress);
			if (SetArrayElementReplicatedPointer(ClientEntry, ChildEntry, Child, ElementProperty, ElementAddress) && ElementProperty->GetObjectPropertyValue(ElementAddress) != PreviousValue)
			{
				UE_LOGF(LogVerseAssets, Verbose, "Repaired deferred replicated pointer for element [%d] of [%ls] on [%ls] client [%ls]", ChildEntry.SourceArrayIndex, *Verse::Names::UEPropToVerseName(ArrayPair.Key.ToString()), *Verse::Names::UEPropToVerseName(GetName()), *GetControllerUniqueNetIdDebugString(ClientEntry.ReplicationOwner->GetPlayerController()));
				UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(ClientEntry.ReplicationCopy.Get(), ArrayProperty->RepIndex, ArrayPair.Key);
				bMarkAsRepDirty = true;
				TRACE_COUNTER_INCREMENT(COUNTER_VersePropertyInterface_ReferenceRepairs);
			}
		}
	}

	if (bMarkAsRepDirty)
	{
		ClientEntry.ReplicationOwner->ForceNetUpdate();
	}
}

void parameterized_property_interface::CreateArrayElement(FClientEntry& ClientEntry, parameterized_property_interface* Child, const FObjectProperty* ArrayElementProperty, void* ElementSourceAddress, const FName& ArrayPropertyName, int32 SourceArrayIndex)
{
	if (ensure(ClientEntry.ReplicationOwner.IsValid()))
	{
		APlayerController* Client = ClientEntry.ReplicationOwner->GetPlayerController();

		// No player controller means the entry's replication actor is parked: its player left and may come back. Nothing is
		// recorded or propagated for the child until a player is attached again; the island records and replicates it when it
		// next sets this property for the returning player.
		if (Client == nullptr)
		{
			return;
		}
		TArray<FChildPropertyInterface>& Array = ClientEntry.PropertyInterfaceArraysByPropertyName.FindOrAdd(ArrayPropertyName);
		FChildPropertyInterface& NewChildPropertyInterface = Array.AddDefaulted_GetRef();
		NewChildPropertyInterface.PropertyInterface = Child;
		NewChildPropertyInterface.SourceArrayIndex = SourceArrayIndex;

		ClientEntry.ForEachReferenceHandle([this, Child, Client](const FDirectReferenceHandle& ReferenceHandle)
		{
			Child->AuthorityAddInheritedReference(Client, this, ReferenceHandle, {});
			return true;
		});

		if (!SetArrayElementReplicatedPointer(ClientEntry, NewChildPropertyInterface, Child, ArrayElementProperty, ElementSourceAddress))
		{
			UE_LOGF(LogVerseAssets, Verbose, "Deferring replicated pointer for element [%d] of [%ls] on [%ls] client [%ls]: entry holds no reference handles", SourceArrayIndex, *Verse::Names::UEPropToVerseName(ArrayPropertyName.ToString()), *Verse::Names::UEPropToVerseName(GetName()), *GetControllerUniqueNetIdDebugString(Client));
		}
	}
}

void parameterized_property_interface::OnMessageReplicated(FName PropertyName, int32 ArrayIndex, const FLocalizableMessage& Message)
{
	if (const FProperty* Property = GetClass()->FindPropertyByName(PropertyName))
	{
		if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
		{
			if (ObjectProperty->PropertyClass->IsChildOf(message::StaticClass()))
			{
				TNonNullPtr<message> VerseMessage = IVerseModule::Get().GetLocalizationProcessor().ToMessage(Message, this);
				ObjectProperty->SetObjectPropertyValue_InContainer(this, VerseMessage.Get());
				
			}
		}
		else if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			if (const FObjectProperty* ElementProperty = CastField<const FObjectProperty>(ArrayProperty->Inner))
			{
				if (ElementProperty->PropertyClass->IsChildOf(message::StaticClass()))
				{
					FScriptArrayHelper ArrayHelper = FScriptArrayHelper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(this));
					ArrayHelper.ExpandForIndex(ArrayIndex);

					TNonNullPtr<message> VerseMessage = IVerseModule::Get().GetLocalizationProcessor().ToMessage(Message, this);
					ElementProperty->SetObjectPropertyValue(ArrayHelper.GetElementPtr(ArrayIndex), VerseMessage.Get());
				}
			}
		}

		OnPropertyChanged(Property);
	}
}

void parameterized_property_interface::OnTwoWayPropertyReplicated(UPropertyInterfaceValueBase* PropertyInterfaceValueBase)
{
	//TODO: for server/client replication delay handing, compare ids here to not replicate a value from server that would be too old (because the client changed the value in the meantime)
	if (const FProperty* Property = GetClass()->FindPropertyByName(PropertyInterfaceValueBase->PropertyName))
	{
		const bool bDidCopySuccessfully = PropertyInterfaceValueBase->CopyValueToCollection(this, Property);
		if (!bDidCopySuccessfully)
		{	//If you are there, it means that an unsupported type was used. Investigate why we are here, or add support for this new type everywhere if desired.
			checkNoEntry();
		}

		OnPropertyChanged(Property);
	}
}

void parameterized_property_interface::RegisterCleanUpTimer()
{
	// Delay destruction of unreferenced client property interfaces at least 1 frame to support the case of circular references
	if (!CleanUpHandle.IsValid())
	{
		UE_LOGF(LogVerseAssets, Verbose, "Started Property Interface Clean Up Timer of %f seconds", CVarVerseTimeBetweenPropertyInterfaceCleanUp.GetValueOnGameThread());
		CleanUpHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float DeltaTime)
		{
			// Keep rescheduling at the same delay while entries are being kept alive as unreferenced-but-
			// still-reachable, so they get re-checked against the live graph instead of relying on remove
			// propagation - which can never reach them once a parent's own reference bookkeeping has eroded.
			if (CleanUpUnreferencedClientEntries())
			{
				return true;
			}
			CleanUpHandle.Reset();
			return false;
		}), CVarVerseTimeBetweenPropertyInterfaceCleanUp.GetValueOnGameThread());
	}
}

void parameterized_property_interface::CleanUpClientEntries()
{
	for (int32 i = AuthorityEntries.Num() - 1; i >= 0; --i)
	{
		FClientEntry& ClientEntry = AuthorityEntries[i];

		if (ClientEntry.ReplicationOwner.IsValid())
		{
			ClientEntry.ReplicationOwner->OnPerPlayerDataReplicationDestroyed.RemoveAll(this);
		}

		ClientEntry.CleanUpSubObjects();
	}

	AuthorityEntries.Empty();
}

bool parameterized_property_interface::CleanUpUnreferencedClientEntries()
{
	// The ticker callback that indirectly drives RebuildReachablePropertyInterfaces (via
	// IsPropertyInterfaceEntryReachable below) - fires once per RegisterCleanUpTimer arm, at
	// verse.TimeBetweenPropertyInterfaceCleanUp cadence. Useful as the outer bound when reading the nested
	// AVersePerPlayerDataReplication::RebuildReachablePropertyInterfaces scope in the same trace.
	TRACE_CPUPROFILER_EVENT_SCOPE(parameterized_property_interface::CleanUpUnreferencedClientEntries);

	bool bHasKeptEntries = false;

	// Uses two passes so every IsPropertyInterfaceEntryReachable() read below (pass 1) happens before any
	// destroy-triggered UnregisterPropertyInterface() write (pass 2). UnregisterPropertyInterface resets the
	// per-ReplicationOwner reachability cache's frame stamp, so interleaving reads and destroys - as a single
	// combined pass would - forces a full graph rebuild after every single destroyed entry instead of at most
	// one rebuild per distinct ReplicationOwner touched by this pass.
	TArray<int32> IndicesToDestroy;
	IndicesToDestroy.Reserve(AuthorityEntries.Num());

	for (int32 i = AuthorityEntries.Num() - 1; i >= 0; --i)
	{
		FClientEntry& ClientEntry = AuthorityEntries[i];
		if (!ClientEntry.IsReferenced())
		{
			// IsReferenced only reflects the incremental inherited-reference bookkeeping, which erodes in
			// cyclic view model graphs: add propagation stops at the first node already on the current path
			// while remove propagation starts from whichever node changed, so a remove can retire a reference
			// no matching add ever created. Confirm against the live child graph before destroying a replica
			// a parent may still be pointing at.
			if (ClientEntry.ReplicationOwner.IsValid() && ClientEntry.ReplicationOwner->IsPropertyInterfaceEntryReachable(ClientEntry.Key))
			{
				UE_LOGF(LogVerseAssets, Verbose, "Keeping unreferenced but still reachable replicated copy of [%ls] for client [%ls]", *Verse::Names::UEPropToVerseName(GetName()), *GetControllerUniqueNetIdDebugString(ClientEntry.ReplicationOwner->GetPlayerController()));
				bHasKeptEntries = true;
				continue;
			}

			IndicesToDestroy.Add(i);
		}
	}

	for (int32 Index : IndicesToDestroy)
	{
		FClientEntry& ClientEntry = AuthorityEntries[Index];

		if (ClientEntry.ReplicationOwner.IsValid())
		{
			UE_LOGF(LogVerseAssets, Verbose, "Destroying unreferenced replicated copy of [%ls] for client [%ls]", *Verse::Names::UEPropToVerseName(GetName()), *GetControllerUniqueNetIdDebugString(ClientEntry.ReplicationOwner->GetPlayerController()));
			ClientEntry.ReplicationOwner->OnPerPlayerDataReplicationDestroyed.RemoveAll(this);
		}

		ClientEntry.CleanUpSubObjects();
		AuthorityEntries.RemoveAtSwap(Index, EAllowShrinking::No);
	}

	return bHasKeptEntries;
}

parameterized_property_interface::FClientEntry& parameterized_property_interface::AddClientEntry(APlayerController* Client, TFunctionRef<void(FClientEntry&)> EntryInitializer)
{
	// This technically isn't the "correct" place to put this, but it guarantees this PI has an AuthoritativeKey setup before it's duplicated for replication
	GetOrCreateAuthoritativeKey();
	
	AVersePerPlayerDataReplication* ReplicationOwner = UVersePerPlayerDataReplicationSubsystem::GetOrCreateReplicationActorForPlayer(Client);
	check(ReplicationOwner);
	
	FClientEntry& ClientEntry = AuthorityEntries.AddDefaulted_GetRef();
	ClientEntry.Key = FPropertyInterfaceKey::MakeKey();
	ClientEntry.ReplicationOwner = ReplicationOwner;

	ReplicationOwner->OnPerPlayerDataReplicationDestroyed.AddUObject(this, &parameterized_property_interface::OnReplicationOwnerDestroyed, ClientEntry.Key);
	
	EntryInitializer(ClientEntry);
	
	// Don't propagate flags like RF_WasLoaded because stable replication won't work
	EObjectFlags FlagMask = RF_AllFlags & ~(RF_WasLoaded | RF_LoadCompleted | RF_ArchetypeObject | RF_ClassDefaultObject);
	ClientEntry.ReplicationCopy = NewObject<parameterized_property_interface>(ReplicationOwner, GetClass(), NAME_None, GetMaskedFlags(FlagMask), this);
	ClientEntry.ReplicationCopy->Key = ClientEntry.Key;

	ensure(ClientEntry.ReplicationOwner->IsUsingRegisteredSubObjectList());

	AsyncLoadPropertyInterface(FStreamableDelegate::CreateUObject(this, &parameterized_property_interface::ReplicatePropertyInterfaceForClient, ClientEntry.Key));
	ReplicationOwner->RegisterPropertyInterface(ClientEntry.Key, this);

	// All the child PropertyInterface needs to be added and the child needs to be duplicated if needed.
	for (TPropertyValueIterator<FObjectProperty> It(this->GetClass(), this, EPropertyValueIteratorFlags::NoRecursion, EFieldIteratorFlags::ExcludeDeprecated); It; ++It)
	{
		const FObjectProperty* ObjectProperty = It.Key();
		void const* ValuePtr = It.Value();
		UObject* PropertyValue = ObjectProperty->GetObjectPropertyValue(ValuePtr);

		if (parameterized_property_interface* Child = Cast<parameterized_property_interface>(PropertyValue))
		{
			CreateChild(ClientEntry, Child, ObjectProperty);
		}
		else if (message* VerseMessage = Cast<message>(PropertyValue))
		{
			ClientEntry.ReplicationCopy->MessageReplicatorArray.AddOrReplace(ObjectProperty->GetFName(), IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(VerseMessage, this));
		}
	}

	for (TPropertyValueIterator<FOptionalProperty> It(this->GetClass(), this, EPropertyValueIteratorFlags::NoRecursion, EFieldIteratorFlags::ExcludeDeprecated); It; ++It)
	{
		const FOptionalProperty* OptionalProperty = It.Key();
		if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(OptionalProperty->GetValueProperty()))
		{
			const uint8* OptionalValuePtr = OptionalProperty->ContainerPtrToValuePtr<uint8>(this);
			if (const void* ValuePtr = OptionalProperty->GetValuePointerForReadIfSet(OptionalValuePtr))
			{
				UObject* PropertyValue = ObjectProperty->GetObjectPropertyValue_InContainer(ValuePtr);

				if (parameterized_property_interface* Child = Cast<parameterized_property_interface>(PropertyValue))
				{
					CreateChild(ClientEntry, Child, OptionalProperty);
				}
				else if (message* VerseMessage = Cast<message>(PropertyValue))
				{
					ClientEntry.ReplicationCopy->MessageReplicatorArray.AddOrReplace(OptionalProperty->GetFName(), IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(VerseMessage, this));
				}
			}
		}
	}

	// All the array elements of type PropertyInterface need to be added and the elements need to be duplicated if needed.
	for (TFieldIterator<FArrayProperty> VersePropertyIt(GetClass()); VersePropertyIt; ++VersePropertyIt)
	{
		if (const FArrayProperty* VerseArrayProperty = *VersePropertyIt)
		{
			if (const FObjectProperty* ElementProperty = CastField<const FObjectProperty>(VerseArrayProperty->Inner))
			{
				if (ElementProperty->PropertyClass->IsChildOf(parameterized_property_interface::StaticClass()))
				{
					void* SourceAddressReplicated = VersePropertyIt->ContainerPtrToValuePtr<void>(ClientEntry.ReplicationCopy.Get());
					FScriptArrayHelper VerseArrayReplicated = FScriptArrayHelper(VerseArrayProperty, SourceAddressReplicated);
					for (int32 Index = 0; Index < VerseArrayReplicated.Num(); ++Index)
					{
						void* ValuePtr = VerseArrayReplicated.GetElementPtr(Index);
						if (parameterized_property_interface* Child = Cast<parameterized_property_interface>(ElementProperty->GetObjectPropertyValue(ValuePtr)))
						{
							CreateArrayElement(ClientEntry, Child, ElementProperty, ValuePtr, VerseArrayProperty->GetFName(), Index);
						}
					}
				}
				else if (ElementProperty->PropertyClass->IsChildOf(message::StaticClass()))
				{
					void* SourceAddressReplicated = VersePropertyIt->ContainerPtrToValuePtr<void>(this);
					FScriptArrayHelper VerseArrayReplicated = FScriptArrayHelper(VerseArrayProperty, SourceAddressReplicated);
					for (int32 Index = 0; Index < VerseArrayReplicated.Num(); ++Index)
					{
						void* ValuePtr = VerseArrayReplicated.GetElementPtr(Index);
						if (message* VerseMessage = Cast<message>(ElementProperty->GetObjectPropertyValue(ValuePtr)))
						{
							ClientEntry.ReplicationCopy->MessageReplicatorArray.AddOrReplace(VerseArrayProperty->GetFName(), IVerseModule::Get().GetLocalizationProcessor().ToLocalizableMessage(VerseMessage, this), Index);
						}
					}
				}
			}
		}
	}

	return ClientEntry;
}

void parameterized_property_interface::ReplicatePropertyInterfaceForClient(FPropertyInterfaceKey InKey)
{
	FClientEntry* ClientEntry = AuthorityEntries.FindByPredicate([InKey](const FClientEntry& Other)
		{
			return Other.Key == InKey;
		});
	if (ClientEntry)
	{
		ClientEntry->ReplicationOwner->AddReplicatedSubObject(ClientEntry->ReplicationCopy);

		// Setup replication for 2 way properties (one way properties are replicated using the standard replication system).
		for (TFieldIterator<FProperty> VersePropertyIt(GetClass()); VersePropertyIt; ++VersePropertyIt)
		{
			FProperty* VerseProperty = *VersePropertyIt;
			if (IsSubscribable(VerseProperty))
			{
				UPropertyInterfaceValueBase* NewPropertyInterfaceValue = nullptr;

				for (const TSubclassOf<UPropertyInterfaceValueBase>& PropertyInterfaceValueType : UPropertyInterfaceValueBase::GetPropertyInterfaceValueTypes())
				{
					NewPropertyInterfaceValue = PropertyInterfaceValueType.GetDefaultObject()->ConstructValue(this, VerseProperty);
					if (NewPropertyInterfaceValue)
					{
						break;
					}
				}

				if (NewPropertyInterfaceValue != nullptr)
				{
					NewPropertyInterfaceValue->PropertyName = VerseProperty->GetFName();
					NewPropertyInterfaceValue->Owner = ClientEntry->ReplicationCopy;
					ClientEntry->ReplicationCopy->TwoWayProperties.Add(NewPropertyInterfaceValue);
					ClientEntry->ReplicationOwner->AddReplicatedSubObject(NewPropertyInterfaceValue);
				}
				else
				{
					//If you are there, it means that an unsupported type was used. Investigate why we are here, or add support for this new type everywhere if desired.
					checkNoEntry();
				}
			}
		}
	}
}

FPropertyInterfaceKey parameterized_property_interface::GetClientKey(APlayerController* Client) const
{
	// Entries of parked replication actors have no player controller; a null client must not match them.
	if (Client == nullptr)
	{
		return FPropertyInterfaceKey();
	}

	for (const FClientEntry& ClientEntry : AuthorityEntries)
	{
		if (ClientEntry.ReplicationOwner.IsValid() && ClientEntry.ReplicationOwner->GetPlayerController() == Client)
		{
			return ClientEntry.Key;
		}
	}

	return FPropertyInterfaceKey();
}

void parameterized_property_interface::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	verse::parameterized_property_interface* Instance = static_cast<verse::parameterized_property_interface*>(InThis);
	Collector.AddReferencedObject(Instance->LocalClientInstance);
	for (FClientEntry& Entry : Instance->AuthorityEntries)
	{
		Collector.AddReferencedObject(Entry.ReplicationCopy);
		Collector.AddReferencedObjects(Entry.ReplicationCopy->TwoWayProperties);
	}
}

void parameterized_property_interface::AsyncLoadPropertyInterface(FStreamableDelegate AsyncLoadDelegte)
{
	property_interface_UE5_definition* DefinitionPtr = UE5Class.Get().Get();
	DefinitionPtr->AsyncLoad(AsyncLoadDelegte);
}

} //namespace

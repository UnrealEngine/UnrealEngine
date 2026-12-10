// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestIrisDefaultState.h"

#include "AutoRTFM.h"
#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Iris/ReplicationState/ReplicationStateDescriptorBuilder.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/TypeCompatibleBytes.h"
#include "UObject/Class.h"
#include "UObject/CoreNet.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "VerseString.h"
#include "VerseTestScriptCore.gen.h"
#include "VerseTestScriptCmd.iris_default_state_base.gen.ipp"
#include "VerseTestScriptCmd.iris_default_state_native_control.gen.ipp"
#include "VerseVM/VVMNames.h"

namespace verse
{
namespace
{
// Iris requires /Script/Engine.Actor, but this test program does not link Engine.
class FScopedActorClassStandIn
{
public:
	FScopedActorClassStandIn()
	{
		if (StaticFindObject(UClass::StaticClass(), nullptr, TEXT("/Script/Engine.Actor"), EFindObjectFlags::ExactClass) != nullptr)
		{
			return;
		}

		StandIn = TStrongObjectPtr<UClass>(NewObject<UClass>(CreatePackage(TEXT("/Script/Engine")), FName(TEXT("Actor")), RF_Public | RF_Transient));
		StandIn->SetSuperStruct(UObject::StaticClass());
	}

	~FScopedActorClassStandIn()
	{
		if (StandIn.IsValid())
		{
			StandIn->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		}
	}

private:
	TStrongObjectPtr<UClass> StandIn;
};

FProperty* FindTestProperty(const UStruct* Struct, const FString& Name)
{
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		if (It->GetAuthoredName() == Name || Verse::Names::UEPropToVerseName(It->GetFName()) == Name)
		{
			return *It;
		}
	}
	return nullptr;
}

TOptional<int64> GetIrisDefaultStateRoundTripBits(UClass& Class, const bool bCooked)
{
	UObject* const CDO = Class.GetDefaultObject(false);
	const UObject* const Archetype = CDO ? CDO->GetArchetype() : nullptr;
	const FDoubleProperty* const Property = CastField<FDoubleProperty>(FindTestProperty(&Class, TEXT("NativeValue")));
	if (!Archetype || !Property || !Property->HasAnyPropertyFlags(CPF_Net))
	{
		return {};
	}

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, /*bIsPersistent=*/true);
	Writer.SetUseUnversionedPropertySerialization(true);
	// Write the default delta without running Verse's default-initialized property tracking on the shared CDO.
	Class.UClass::SerializeDefaultObject(CDO, FStructuredArchiveFromArchive(Writer).GetSlot());
	if (Writer.IsError())
	{
		return {};
	}

	// Seed private storage with the inherited value that the loader starts with before applying the delta.
	UObject* const RoundTripObject = NewObject<UObject>(GetTransientPackage(), &Class, NAME_None, RF_Transient);
	Property->SetPropertyValue_InContainer(RoundTripObject, Property->GetPropertyValue_InContainer(Archetype));
	FMemoryReader Reader(Bytes, /*bIsPersistent=*/true);
	Reader.SetUseUnversionedPropertySerialization(true);
	Reader.SetIsLoadingFromCookedPackage(bCooked);
	Class.SerializeDefaultObject(RoundTripObject, Reader);
	if (Reader.IsError() || !Reader.AtEnd())
	{
		return {};
	}

	return BitCast<int64>(Property->GetPropertyValue_InContainer(RoundTripObject));
}
}

void iris_default_state_base::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	UObject::GetLifetimeReplicatedProps(OutLifetimeProps);
	for (TFieldIterator<FProperty> PropertyIt(GetClass()); PropertyIt; ++PropertyIt)
	{
		if (PropertyIt->HasAnyPropertyFlags(CPF_Net))
		{
			OutLifetimeProps.AddUnique(FLifetimeProperty(PropertyIt->RepIndex));
		}
	}
}

iris_default_state_native_control::iris_default_state_native_control()
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		return;
	}

	// Mark the native field without making the base suite depend on framework attributes.
	FDoubleProperty* const Property = CastFieldChecked<FDoubleProperty>(FindTestProperty(GetClass(), TEXT("NativeValue")));
	check(Property);
	if (Property->GetOwnerStruct() == GetClass())
	{
		Property->SetPropertyFlags(CPF_Net);
		Property->SetPropertyValue_InContainer(this, BitCast<double>(0x8000'0000'0000'0000ULL));
	}
}

TOptional<int64> VerseTestScriptCmd::GetIrisDefaultStateFloatBits(const TNonNullPtr<iris_default_state_base> Object, const verse::string& MemberPath, const bool bReplicated)
{
	const UClass* const Class = Object->GetClass();
	const void* Container = Class->GetDefaultObject(false);
	if (Container == nullptr)
	{
		return {};
	}

	const FString Path = VerseStringToFString(MemberPath);
	FString Member = Path;
	FString Child;
	Path.Split(TEXT("."), &Member, &Child);
	const FProperty* Property = FindTestProperty(Class, Member);
	if (!Property || Property->HasAnyPropertyFlags(CPF_Net) != bReplicated)
	{
		return {};
	}

	if (!Child.IsEmpty())
	{
		const FStructProperty* const StructProperty = CastField<FStructProperty>(Property);
		if (!StructProperty)
		{
			return {};
		}
		Container = StructProperty->ContainerPtrToValuePtr<void>(Container);
		Property = FindTestProperty(StructProperty->Struct, Child);
	}

	if (const FDoubleProperty* const DoubleProperty = CastField<FDoubleProperty>(Property))
	{
		return BitCast<int64>(DoubleProperty->GetPropertyValue_InContainer(Container));
	}
	return {};
}

void VerseTestScriptCmd::AssertIrisDefaultStateRoundTrip(const TNonNullPtr<iris_default_state_base> Object, const bool bCooked, const int64 ExpectedBits)
{
	// Constructing a scratch Verse UObject can write TLS that the assertion transaction also writes.
	AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([Class = Object->GetClass(), bCooked, ExpectedBits] AUTORTFM_DISABLE()
	{
		check(!AutoRTFM::IsTransactional());
		const TOptional<int64> Bits = GetIrisDefaultStateRoundTripBits(*Class, bCooked);
		if (!Bits.IsSet())
		{
			ReportNativeAssertionFailure(TEXT("Unable to round-trip the Iris default state."));
		}
		else if (Bits.GetValue() != ExpectedBits)
		{
			ReportNativeAssertionFailure(*FString::Printf(TEXT("Iris default state round trip: expected %lld, got %lld."), ExpectedBits, Bits.GetValue()));
		}
	});
}

TOptional<int64> VerseTestScriptCmd::GetIrisDefaultStateHash(const TNonNullPtr<iris_default_state_base> Object)
{
	TOptional<int64> Hash;
	// Module startup and descriptor building take locks and cache data on the class.
	UE_AUTORTFM_OPEN
	{
		FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("IrisCore"));
		const FScopedActorClassStandIn ActorClassStandIn;
		UE::Net::FReplicationStateDescriptorBuilder::FResult Descriptors;
		UE::Net::FReplicationStateDescriptorBuilder::CreateDescriptorsForClass(Descriptors, Object->GetClass());
		if (Descriptors.Num() == 1 && Descriptors[0]->MemberCount == 1)
		{
			Hash = BitCast<int64>(Descriptors[0]->DescriptorIdentifier.DefaultStateHash);
		}
	};

	return Hash;
}
}

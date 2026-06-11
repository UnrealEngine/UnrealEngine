// Copyright Epic Games, Inc. All Rights Reserved.
#include "SolarisPersistence.h"

#include "AutoRTFM.h"
#include "Misc/CoreDelegates.h"
#include "SolarisLogging.h"
#include "VersePersistentJson.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMEnterVMInline.h"
#include "uLang/Common/Common.h"
#include "UObject/Package.h"
#include "Misc/PackageName.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
DEFINE_DERIVED_VCPPCLASSINFO(VSolarisPersistentMapReferences);
Verse::TGlobalTrivialEmergentTypePtr<&VSolarisPersistentMapReferences::StaticCppClassInfo> VSolarisPersistentMapReferences::GlobalTrivialEmergentType;
Verse::TGlobalHeapPtr<VSolarisPersistentMapReferences> FSolarisPersistence::PersistentMapReferences;

VSolarisPersistentMapReferences::VSolarisPersistentMapReferences(Verse::FAllocationContext Context)
	: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
{
	UE_LOGF(LogSolaris, Log, "VSolarisPersistentMapReferences: constructed");
}

VSolarisPersistentMapReferences::~VSolarisPersistentMapReferences()
{
	UE_LOGF(LogSolaris, Log, "VSolarisPersistentMapReferences: destroyed");
}

template <typename TVisitor>
void VSolarisPersistentMapReferences::VisitReferencesImpl(TVisitor& Visitor)
{
	Verse::FCellUniqueLock Lock(Mutex);
	for (auto It = Inner.CreateIterator(); It; ++It)
	{
		Visitor.Visit(It.Value().Container, TEXT("PersistentMap"));
	}
}
#endif

FSolarisPersistence::FSolarisPersistence()
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");
	Verse::FRunningContext Context = Verse::FRunningContext{Verse::FRunningContextPromise{}};
	PersistentMapReferences.Set(Context, &VSolarisPersistentMapReferences::New(Context));
#endif
	OnPersistentMapsReleasedHandle = OnPersistentMapsReleased().AddRaw(this, &FSolarisPersistence::OnMapsReleased);
#if WITH_VERSE_BPVM
	// Only BPVM holds UObject containers; VM builds reference Verse cells, which this UObject-based delegate cannot match
	CleanupUnloadingObjectsHandle = FCoreDelegates::CleanupUnloadingObjects.AddRaw(this, &FSolarisPersistence::OnCleanupUnloadingObjects);
#endif
}

FSolarisPersistence::~FSolarisPersistence()
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	PersistentMapReferences.Set(Verse::MakePersistentContext(), nullptr);
#endif
	OnPersistentMapsReleased().Remove(OnPersistentMapsReleasedHandle);
#if WITH_VERSE_BPVM
	FCoreDelegates::CleanupUnloadingObjects.Remove(CleanupUnloadingObjectsHandle);
#endif
}

const Verse::IVersePersistence::TPersistablePredicateVM FSolarisPersistence::GetPersistablePredicate() const
{
#if WITH_VERSE_BPVM
	return TFunction<bool (const FProperty*, void*)>([this](const FProperty* Property, void* Address) {
		if (!PersistablePredicate)
		{
			RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, "`FitsInPlayerMap` is unavailable.");
			return false;
		}

		TSharedPtr<FJsonValue> JsonValue = Verse::ToPersistentJson(Verse::MakePersistentContext(), Property, Address);
		if (CheckJsonValue(JsonValue))
		{
			return PersistablePredicate(::MoveTemp(JsonValue));
		}
		return false;
	});
#else
	return TFunction<bool (Verse::VValue)>([this](Verse::VValue Value) {
		if (!PersistablePredicate)
		{
			RAISE_VERSE_RUNTIME_ERROR(Verse::ERuntimeDiagnostic::ErrRuntime_NativeInternal, "`FitsInPlayerMap` is unavailable.");
			return false;
		}

		TSharedPtr<FJsonValue> JsonValue = Verse::ToPersistentJson(Verse::MakePersistentContext(), Value);
		if (CheckJsonValue(JsonValue))
		{
			return PersistablePredicate(::MoveTemp(JsonValue));
		}
		return false;
	});
#endif
}

bool FSolarisPersistence::CheckJsonValue(TSharedPtr<FJsonValue>& Value) const
{
	if (!Value)
	{
		UE_LOGF(LogSolaris, Error, "Failed to serialize persistent value to JSON");
		return false;
	}
	return true;
}

void FSolarisPersistence::SetPersistablePredicate(TPersistablePredicateSave Arg)
{
	PersistablePredicate = ::MoveTemp(Arg);
}

#if WITH_VERSE_BPVM
void FSolarisPersistence::AddPersistentMap(const FString& Path, const FString& RelativePath, EExternalAccess ExternalAccess, const FMapProperty* Property, UObject* Container)
{
	PersistentMapReferences.Inner.Emplace(RelativePath, FSolarisPersistentMapReference{Property, TStrongObjectPtr<UObject>(Container)});

	UPackage* Package = Container->GetPackage();
	FString MountPointName = Package ? FPackageName::GetPackageMountPoint(Package->GetName()).ToString() : FString();

	OnPersistentMapConstructedEvent.Broadcast(Path, RelativePath, ExternalAccess, MountPointName);
}
#else
void FSolarisPersistence::AddPersistentMap(const FString& Path, const FString& RelativePath, EExternalAccess ExternalAccess, const FString& MountPointName, Verse::VPersistentMap& Map)
{
	{
		Verse::FCellUniqueLock Lock(PersistentMapReferences->Mutex);
		Verse::TWriteBarrier<Verse::VPersistentMap> MapBarrier = Verse::TWriteBarrier(Verse::MakePersistentContext(), Map);
		PersistentMapReferences->Inner.Emplace(RelativePath, FSolarisPersistentMapReference{MapBarrier});
	}
	OnPersistentMapConstructedEvent.Broadcast(Path, RelativePath, ExternalAccess, MountPointName);
}
#endif

void FSolarisPersistence::UpdatePersistentPairs(const Verse::FUpdatedPersistentPairVM* First, const Verse::FUpdatedPersistentPairVM* Last)
{
	TArray<Verse::FUpdatedPersistentPairSave> Array;
	Array.Reserve(int(Last - First));
	for (const auto* It = First; It < Last; It++) {
#if WITH_VERSE_BPVM
		void* Key = It->Key;
		TSharedPtr<FJsonValue> Value = Verse::ToPersistentJson(Verse::MakePersistentContext(), It->MapProperty->GetValueProperty(), It->Value);
#else
		void* Key = It->Key.ExtractUObject();
		TSharedPtr<FJsonValue> Value = Verse::ToPersistentJson(Verse::MakePersistentContext(), It->Value);
#endif
		if (CheckJsonValue(Value))
		{
			Array.Emplace(
				It->Path,
				It->RelativePath,
				Key,
				Value,
#if WITH_VERSE_BPVM
				It->MapProperty,
#endif
				It->Value
			);
		}
	}
	OnPersistentPairsUpdatedEvent.Broadcast(Array);
}

FSolarisPersistence::FOnPersistentMapConstructed& FSolarisPersistence::OnPersistentMapConstructed()
{
	return OnPersistentMapConstructedEvent;
}

FSolarisPersistence::FOnPersistentPairsUpdated& FSolarisPersistence::OnPersistentPairsUpdated()
{
	return OnPersistentPairsUpdatedEvent;
}

FSolarisPersistence::FOnPersistentMapKeyAdded& FSolarisPersistence::OnPersistentMapKeyAdded()
{
	return OnPersistentMapKeyAddedEvent;
}

FSolarisPersistence::FOnPersistentMapKeyRemoved& FSolarisPersistence::OnPersistentMapKeyRemoved()
{
	return OnPersistentMapKeyRemovedEvent;
}

FSolarisPersistence::FOnPersistentMapsReleased& FSolarisPersistence::OnPersistentMapsReleased()
{
	return OnPersistentMapsReleasedEvent;
}

FSolarisPersistence::FOnPersistentMapsPairable& FSolarisPersistence::OnPersistentMapsPairable()
{
	return OnPersistentMapsPairableEvent;
}

bool FSolarisPersistence::TryAddPersistentPair(const FString& Path, const void* Key, const TSharedRef<const FJsonValue>& JsonValue)
{
#if WITH_VERSE_BPVM
	FSolarisPersistentMapReference* Reference = PersistentMapReferences.Inner.Find(Path);
	UObject* Container = Reference ? Reference->Container.Get() : nullptr;
	if (!Container)
	{
		UE_LOGF(LogSolaris, Error, UTF8TEXT("TryAddPersistentPair: Missing persistent map reference for path '%ls'"), *Path);
		return false;
	}

	FScriptMapHelper MapHelper(Reference->Property, Reference->Property->ContainerPtrToValuePtr<void>(Container));
	const FProperty* ValueProperty = Reference->Property->GetValueProperty();
	void* RetValue = ValueProperty->AllocateAndInitializeValue();
	const bool bDeserialized = Verse::FromPersistentJson(Verse::MakePersistentContext(), *JsonValue, ValueProperty, RetValue);
	if (bDeserialized)
	{
		MapHelper.AddPair(&Key, RetValue);
	}
	else
	{
		UE_LOGF(LogSolaris, Error, UTF8TEXT("TryAddPersistentPair: Failed to deserialize persistent value from JSON for path '%ls'"), *Path);
	}
	ValueProperty->DestroyAndFreeValue(RetValue);
	return bDeserialized;
#else
	bool bSuccess = false;
	Verse::FPersistentContext Context = Verse::MakePersistentContext();
	Context.EnterVM([&] {
		FSolarisPersistentMapReference* Reference = PersistentMapReferences->Inner.Find(Path);
		if (!Reference || !Reference->Container.Get())
		{
			UE_LOGF(LogSolaris, Error, UTF8TEXT("TryAddPersistentPair: Missing persistent map reference for path '%ls'"), *Path);
			return;
		}
		Verse::VPersistentMap* Container = Reference->Container.Get();
		Verse::VType* ValueType = &Container->GetValueType();
		ULANG_ASSERT(ValueType);

		Verse::VValue Value = ValueType->FromJSON(
			Context,
			*JsonValue,
			Verse::EValueJSONFormat::Persistence,
			[](Verse::FRunningContext, const FJsonValue&, Verse::VType&) { return Verse::VValue{}; });

		if (Value)
		{
			Verse::VValue VerseKey = (UObject*)Key;
			Verse::VValue MeltedValue = Verse::VValue::Melt(Context, Value);
			Container->Add(Context, VerseKey, MeltedValue);
			Verse::GlobalProgram->GetUpdatePersistentWeakMapPlayer().Invoke(Context, {*Container, VerseKey});
			bSuccess = true;
		}
		else
		{
			UE_LOGF(LogSolaris, Error, UTF8TEXT("TryAddPersistentPair: Failed to deserialize persistent value from JSON for path '%ls'"), *Path);
		}
	});
	return bSuccess;
#endif
}

#if WITH_VERSE_BPVM
void FSolarisPersistence::AddPersistentPair(const FString& Path, const void* Key, const void* Data)
{
	FSolarisPersistentMapReference* Reference = PersistentMapReferences.Inner.Find(Path);
	ULANG_ASSERT(Reference);
	UObject* Container = Reference->Container.Get();
	ULANG_ASSERT(Container);

	FScriptMapHelper MapHelper(Reference->Property, Reference->Property->ContainerPtrToValuePtr<void>(Container));
	MapHelper.AddPair(&Key, Data);
}
#else
void FSolarisPersistence::AddPersistentPair(const FString& Path, const void* Key, Verse::VValue Value)
{
	FSolarisPersistentMapReference* Reference = PersistentMapReferences->Inner.Find(Path);
	ULANG_ASSERT(Reference);
	Verse::VPersistentMap* Container = Reference->Container.Get();
	ULANG_ASSERT(Container);

	Verse::FPersistentContext Context = Verse::MakePersistentContext();
	Verse::VValue VerseKey = (UObject*)Key;
	Container->Add(Context, VerseKey, Value);
	Verse::GlobalProgram->GetUpdatePersistentWeakMapPlayer().Invoke(Context, {*Container, VerseKey});
}
#endif

void FSolarisPersistence::RemovePersistentPairs(const void* Key)
{
#if WITH_VERSE_BPVM
	for (auto I = PersistentMapReferences.Inner.CreateIterator(); I; ++I)
	{
		FSolarisPersistentMapReference& Reference = I.Value();
		UObject* Container = Reference.Container.Get();
		ULANG_ASSERT(Container);
		FScriptMapHelper MapHelper(Reference.Property, Reference.Property->ContainerPtrToValuePtr<void>(Container));
		MapHelper.RemovePair(&Key);
	}
#else
	for (auto I = PersistentMapReferences->Inner.CreateIterator(); I; ++I)
	{
		FSolarisPersistentMapReference& Reference = I.Value();
		Verse::VPersistentMap* Container = Reference.Container.Get();
		ULANG_ASSERT(Container);
		// TODO: Remove the key when we actually support removal.
		// TODO: This should also cancel the `await` tasks that update the save service on mutation, which are currently getting leaked.
	}
#endif
}

void FSolarisPersistence::ResetWeakMaps()
{
#if WITH_VERSE_BPVM
	for (auto It = PersistentMapReferences.Inner.CreateIterator(); It; ++It)
	{
		const FSolarisPersistentMapReference& Reference = It.Value();
		ULANG_ASSERT(!It.Key().IsEmpty());
		const FMapProperty* Property = Reference.Property;
		ULANG_ASSERT(Property);
		UObject* Container = Reference.Container.Get();
		ULANG_ASSERT(Container);
		Property->DestroyValue_InContainer(Container);
		Property->InitializeValue_InContainer(Container);
	}
#else
		// TODO: Reset when we actually support removal.
#endif
}

void FSolarisPersistence::OnMapsReleased()
{
#if WITH_VERSE_BPVM
	PersistentMapReferences.Inner.Empty();
#else
	Verse::FCellUniqueLock Lock(PersistentMapReferences->Mutex);
	PersistentMapReferences->Inner.Empty();
#endif
}

void FSolarisPersistence::OnCleanupUnloadingObjects(TArrayView<UObject*> UnloadingObjects)
{
#if WITH_VERSE_BPVM
	if (UnloadingObjects.IsEmpty())
	{
		return;
	}

	const TSet<UObject*> UnloadingObjectSet(UnloadingObjects);
	for (auto It = PersistentMapReferences.Inner.CreateIterator(); It; ++It)
	{
		if (UnloadingObjectSet.Contains(It.Value().Container.Get()))
		{
			It.RemoveCurrent();
		}
	}
#endif
}

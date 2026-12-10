// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Map.h"
#include "NiagaraDataChannel_Map.h"
#include "NiagaraSystem.h"
#include "UObject/GarbageCollection.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace NDCMapKeyTestLocal
{

template<typename T>
FNDCMapKey MakeKey(const T& Value)
{
	FNDCMapKey Key;
	FNDCMapKeyWriter Writer(Key);
	Writer << uint32(42);
	Writer << Value;
	return Key;
}

struct FObjectConverterPOD
{
	uint32 Value;

	operator const UObject*() const
	{
		return nullptr;
	}
};

static_assert(TIsPODType<FObjectConverterPOD>::Value);
static_assert(sizeof(FObjectConverterPOD) == sizeof(uint32));

}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNDCMapKeyObjectInputsTest, "System.Plugins.Niagara.DataChannels.MapKey.ObjectInputsRouteIdentically", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNDCMapKeyObjectInputsTest::RunTest(const FString& Parameters)
{
	using NDCMapKeyTestLocal::MakeKey;
	UNiagaraSystem* System = NewObject<UNiagaraSystem>();
	const UNiagaraSystem* ConstSystem = System;
	const UObject* BaseObject = System;
	const TObjectPtr<UNiagaraSystem> ObjectPointer = System;
	const FObjectKey ObjectKey(System);
	const FNDCMapKey Expected = MakeKey(BaseObject);
	TMap<FNDCMapKey, int32> Entries;
	Entries.Add(Expected, 17);

	const FNDCMapKey EquivalentKeys[] = { MakeKey(System), MakeKey(ConstSystem), MakeKey(ObjectPointer), MakeKey(ObjectKey) };
	for (const FNDCMapKey& Key : EquivalentKeys)
	{
		TestTrue(TEXT("Each object representation reuses the existing entry"), Entries.FindRef(Key) == 17);
		TestEqual(TEXT("Equal object keys have equal hashes"), GetTypeHash(Key), GetTypeHash(Expected));
	}

	const FNDCMapKey NullKey = MakeKey(static_cast<const UObject*>(nullptr));
	Entries.Add(NullKey, 23);
	const FNDCMapKey NullKeys[] = { MakeKey(nullptr), MakeKey(static_cast<UNiagaraSystem*>(nullptr)), MakeKey(TObjectPtr<UNiagaraSystem>()), MakeKey(FObjectKey()) };
	for (const FNDCMapKey& Key : NullKeys)
	{
		TestTrue(TEXT("Each null object representation reuses the null entry"), Entries.FindRef(Key) == 23);
	}
	TestTrue(TEXT("A null object key differs from a live object key"), NullKey != Expected);
	System->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNDCMapKeyObjectIdentityTest, "System.Plugins.Niagara.DataChannels.MapKey.SameNamedObjectsRouteSeparately", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNDCMapKeyObjectIdentityTest::RunTest(const FString& Parameters)
{
	using NDCMapKeyTestLocal::MakeKey;
	UObject* OuterA = NewObject<UNiagaraSystem>();
	UObject* OuterB = NewObject<UNiagaraSystem>();
	UObject* ObjectA = NewObject<UNiagaraSystem>(OuterA, FName("Handler"));
	UObject* ObjectB = NewObject<UNiagaraSystem>(OuterB, FName("Handler"));
	TestEqual(TEXT("The objects have identical names"), ObjectA->GetFName(), ObjectB->GetFName());
	const FNDCMapKey KeyA = MakeKey(ObjectA);
	const FNDCMapKey KeyB = MakeKey(ObjectB);
	TMap<FNDCMapKey, int32> Entries;
	Entries.Add(KeyA, 11);
	Entries.Add(KeyB, 22);
	TestEqual(TEXT("Same-named objects occupy separate entries"), Entries.Num(), 2);
	TestEqual(TEXT("The first object finds its own entry"), Entries.FindRef(KeyA), 11);
	TestEqual(TEXT("The second object finds its own entry"), Entries.FindRef(KeyB), 22);

	FNDCMapKey ForwardKey;
	FNDCMapKeyWriter ForwardWriter(ForwardKey);
	ForwardWriter << ObjectA;
	ForwardWriter << ObjectB;
	FNDCMapKey ReverseKey;
	FNDCMapKeyWriter ReverseWriter(ReverseKey);
	ReverseWriter << ObjectB;
	ReverseWriter << ObjectA;
	Entries.Add(ForwardKey, 33);
	Entries.Add(ReverseKey, 44);
	TestEqual(TEXT("The copied two-object key finds the forward entry"), Entries.FindRef(ForwardKey), 33);
	TestEqual(TEXT("Reversing object order finds a separate entry"), Entries.FindRef(ReverseKey), 44);
	OuterA->MarkAsGarbage();
	OuterB->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNDCMapKeyNumberedNamesTest, "System.Plugins.Niagara.DataChannels.MapKey.NumberedNamesRouteSeparately", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNDCMapKeyNumberedNamesTest::RunTest(const FString& Parameters)
{
	using NDCMapKeyTestLocal::MakeKey;
	const FName NameA("Routing", 1);
	const FName NameB("Routing", 2);
	TestTrue(TEXT("The names share the same comparison index"), NameA.GetComparisonIndex() == NameB.GetComparisonIndex());
	TMap<FNDCMapKey, int32> Entries;
	Entries.Add(MakeKey(NameA), 11);
	Entries.Add(MakeKey(NameB), 22);
	TestEqual(TEXT("Numbered names occupy separate entries"), Entries.Num(), 2);
	TestEqual(TEXT("The first numbered name finds its own entry"), Entries.FindRef(MakeKey(NameA)), 11);
	TestEqual(TEXT("The second numbered name finds its own entry"), Entries.FindRef(MakeKey(NameB)), 22);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNDCMapKeyPODInputsTest, "System.Plugins.Niagara.DataChannels.MapKey.ImplicitObjectConvertersRemainPOD", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNDCMapKeyPODInputsTest::RunTest(const FString& Parameters)
{
	using NDCMapKeyTestLocal::MakeKey;
	const NDCMapKeyTestLocal::FObjectConverterPOD Value{ 123 };
	TestTrue(TEXT("A POD object-conversion wrapper preserves its byte value"), MakeKey(Value) == MakeKey(Value.Value));
	const uint32 OtherValue = 456;
	TestTrue(TEXT("An unrelated pointer stays on the POD path"), MakeKey(&OtherValue).KeyObjects.IsEmpty());
	TestEqual(TEXT("The unrelated pointer occupies pointer-sized byte storage"), MakeKey(&OtherValue).KeyData.Num(), int32(sizeof(uint32) + sizeof(decltype(&OtherValue))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNDCMapKeyGarbageCollectionTest, "System.Plugins.Niagara.DataChannels.MapKey.ObjectCollectionDoesNotReuseEntry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNDCMapKeyGarbageCollectionTest::RunTest(const FString& Parameters)
{
	using NDCMapKeyTestLocal::MakeKey;
	const FName ObjectName = MakeUniqueObjectName(GetTransientPackage(), UNiagaraSystem::StaticClass(), FName("NDCMapKeyGCObject"));
	UObject* Object = NewObject<UNiagaraSystem>(GetTransientPackage(), ObjectName);
	const TWeakObjectPtr<UObject> WeakObject = Object;
	const FNDCMapKey OriginalKey = MakeKey(Object);
	TMap<FNDCMapKey, int32> Entries;
	Entries.Add(OriginalKey, 11);
	Object->MarkAsGarbage();
	Object = nullptr;
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The map key does not retain a garbage-marked object"), WeakObject.IsValid(true));

	UObject* Replacement = NewObject<UNiagaraSystem>(GetTransientPackage(), ObjectName);
	const FNDCMapKey ReplacementKey = MakeKey(Replacement);
	TestTrue(TEXT("The replacement object has a different key"), ReplacementKey != OriginalKey);
	TestNull(TEXT("The replacement does not find the retired object's entry"), Entries.Find(ReplacementKey));
	Entries.Add(ReplacementKey, 22);
	TestEqual(TEXT("The stored original key remains usable after collection"), Entries.FindRef(OriginalKey), 11);
	TestEqual(TEXT("The replacement finds its own entry"), Entries.FindRef(ReplacementKey), 22);
	Replacement->MarkAsGarbage();
	return true;
}

#endif

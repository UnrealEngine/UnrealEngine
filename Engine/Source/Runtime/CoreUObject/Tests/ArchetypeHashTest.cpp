// Copyright Epic Games, Inc. All Rights Reserved.

// ComputeArchetypeHash depends on the override manager (FOverridableManager), which is gated on
// WITH_EDITORONLY_DATA - not WITH_EDITOR. Gate the tests the same way so they build and run in
// editor-data-enabled low-level test targets (e.g. FoundationTests) that compile WITH_EDITOR=0.
#include "Misc/CoreMiscDefines.h"

#if WITH_LOW_LEVEL_TESTS && WITH_EDITORONLY_DATA

#include "ArchetypeHashTestObjects.h"

#include "TestHarness.h"

#include "ArchetypeHash/ArchetypeHash.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"

namespace UE::ArchetypeHash::Private::Test
{

/** Enable override-manager tracking on an object - an entity OR a sub-object/component. In the real
 *  scene graph both entities and their components are manager-tracked, so the tests track both:
 *  without this a sub-object created via raw NewObject is untracked and its overrides are invisible to
 *  the hash. No-op for plain (non-UsesOverridableSerialization) classes, whose hash collapses to
 *  (class, archetype) regardless. */
static void EnableOverridableTracking(UObject* Object)
{
#if WITH_EDITORONLY_DATA
	if (Object && Object->GetClass()->HasMetaData(TEXT("UsesOverridableSerialization")))
	{
		if (FOverridableManager* Manager = FOverridableManager::TryGet())
		{
			Manager->Enable(Object);
		}
	}
#endif
}

/** Construct a test object under the transient package, manager-tracked when its class opts into
 *  overridable serialization (see EnableOverridableTracking) so subsequent MarkOverridden calls take
 *  effect. */
template <typename T>
static T* MakeTestObject(FName Name = NAME_None)
{
	T* Object = NewObject<T>(GetTransientPackage(), T::StaticClass(), Name);
	EnableOverridableTracking(Object);
	return Object;
}

/** Mark a property as overridden in the manager's set for Object. No-op for plain classes;
 *  tests that depend on the override having been recorded should run only against overridable
 *  fixtures. */
static void MarkOverridden(UObject* Object, FName PropertyName)
{
#if WITH_EDITORONLY_DATA
	if (!Object->GetClass()->HasMetaData(TEXT("UsesOverridableSerialization")))
	{
		return;
	}
	FOverridableManager* Manager = FOverridableManager::TryGet();
	if (!Manager)
	{
		return;
	}
	FProperty* Prop = Object->GetClass()->FindPropertyByName(PropertyName);
	if (!Prop)
	{
		return;
	}
	FPropertyVisitorPath Path{FPropertyVisitorInfo(Prop)};
	Manager->OverrideProperty(Object, Path);
#endif
}

} // namespace UE::ArchetypeHash::Private::Test

using namespace UE::ArchetypeHash::Private::Test;

// Generic archetype-hash round-trip check, reused across every entity setup we test (authored, prefab,
// derived prefab, ...). Invariant: duplicating an entity preserves its archetype hash exactly - same
// class, archetype, component graph, and recorded override set. Callers build the entity in whatever
// configuration they want and pass it here.
static void CheckDuplicatePreservesArchetypeHash(UObject* Original)
{
	CHECK(Original != nullptr);
	if (!Original)
	{
		return;
	}

	const FBlake3Hash OriginalHash = UE::ArchetypeHash::ComputeArchetypeHash(Original);
	CHECK(OriginalHash != FBlake3Hash());

	UObject* Duplicate = DuplicateObject<UObject>(Original, Original->GetOuter());
	CHECK(Duplicate != nullptr);
	if (!Duplicate)
	{
		return;
	}

	const FBlake3Hash DuplicateHash = UE::ArchetypeHash::ComputeArchetypeHash(Duplicate);
	CHECK(OriginalHash == DuplicateHash);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::EntityWithComponent")
{
	// An overridable object carrying one instanced sub-object component, with recorded overrides on
	// both the entity and the component.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	Entity->IntValue = 123;
	MarkOverridden(Entity, TEXT("IntValue"));

	UArchetypeHashTestSubObject_Overridable* Component = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(Component);
	Component->InnerInt = 7;
	Entity->InstancedSub = Component;
	MarkOverridden(Entity, TEXT("InstancedSub"));
	MarkOverridden(Component, TEXT("InnerInt"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::ContainerOverrides")
{
	// Array / set / map property overrides - exercises the ordered + sorted-digest container hash paths.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	Entity->IntArray = {1, 2, 3};
	Entity->IntSet.Add(4);
	Entity->IntSet.Add(5);
	Entity->IntMap.Add(1, 10);
	Entity->IntMap.Add(2, 20);
	MarkOverridden(Entity, TEXT("IntArray"));
	MarkOverridden(Entity, TEXT("IntSet"));
	MarkOverridden(Entity, TEXT("IntMap"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::MultipleInstancedComponents")
{
	// Two distinct instanced sub-object components, each manager-tracked with its own overrides.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();

	UArchetypeHashTestSubObject_Overridable* C1 = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(C1);
	C1->InnerInt = 11;
	C1->InnerName = TEXT("c1");
	Entity->InstancedSub = C1;
	MarkOverridden(Entity, TEXT("InstancedSub"));
	MarkOverridden(C1, TEXT("InnerInt"));
	MarkOverridden(C1, TEXT("InnerName"));

	UArchetypeHashTestSubObject_Overridable* C2 = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(C2);
	C2->InnerInt = 22;
	Entity->InstancedSub2 = C2;
	MarkOverridden(Entity, TEXT("InstancedSub2"));
	MarkOverridden(C2, TEXT("InnerInt"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::InstancedStructAndOptional")
{
	// FInstancedStruct payload + set TOptional + FName override - exercises the SerializeItem-routed and
	// optional-set-state hash paths.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	Entity->NameValue = TEXT("Alpha");
	Entity->OptionalInt = 42;
	Entity->InstancedStructValue.InitializeAs<FArchetypeHashTestInnerStruct>();
	Entity->InstancedStructValue.GetMutable<FArchetypeHashTestInnerStruct>().Value = 7;
	MarkOverridden(Entity, TEXT("NameValue"));
	MarkOverridden(Entity, TEXT("OptionalInt"));
	MarkOverridden(Entity, TEXT("InstancedStructValue"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::PlainObject")
{
	// Plain (non-UsesOverridableSerialization) class: its hash collapses to (class, archetype) since the
	// manager does not track it, but it must still be stable under duplication.
	UArchetypeHashTestObject* Entity = MakeTestObject<UArchetypeHashTestObject>();
	Entity->IntValue = 5;
	Entity->InstancedSub = NewObject<UArchetypeHashTestSubObject>(Entity);

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::SharedOwnedReference")
{
	// InstancedSub and InstancedSub2 point at the SAME owned sub-object - exercises the revisit guard.
	// Duplication must preserve the sharing (one duplicated sub-object referenced twice), or the hash
	// would diverge.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	UArchetypeHashTestSubObject_Overridable* Shared = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(Shared);
	Shared->InnerInt = 9;
	Entity->InstancedSub = Shared;
	Entity->InstancedSub2 = Shared;
	MarkOverridden(Entity, TEXT("InstancedSub"));
	MarkOverridden(Entity, TEXT("InstancedSub2"));
	MarkOverridden(Shared, TEXT("InnerInt"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::InstancedSubObjectArray")
{
	// Owned sub-objects inside an instanced array - a different recursion path than the scalar pointer.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();

	UArchetypeHashTestSubObject_Overridable* E0 = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(E0);
	E0->InnerInt = 1;
	MarkOverridden(E0, TEXT("InnerInt"));

	UArchetypeHashTestSubObject_Overridable* E1 = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(E1);
	E1->InnerInt = 2;
	MarkOverridden(E1, TEXT("InnerInt"));

	Entity->InstancedSubArray.Add(E0);
	Entity->InstancedSubArray.Add(E1);
	MarkOverridden(Entity, TEXT("InstancedSubArray"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::SharedOwnedReferenceInMap")
{
	// The SAME owned sub-object is the value of two distinct InstancedSubMap entries. HashMapInto
	// resets Visited to the per-call snapshot before each entry, so the shared child is hashed in FULL
	// inside BOTH entry digests (never [Revisit]-stubbed in the second), then the per-entry discoveries
	// are unioned back so the global cycle-breaker still sees it. This keeps the sorted-digest multiset
	// independent of storage order; duplication must preserve the sharing and the hash. This is the
	// owned-ref-across-container-entries path the scalar SharedOwnedReference test does not reach.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	UArchetypeHashTestSubObject_Overridable* Shared = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(Shared);
	Shared->InnerInt = 7;
	Entity->InstancedSubMap.Add(1, Shared);
	Entity->InstancedSubMap.Add(2, Shared);
	MarkOverridden(Entity, TEXT("InstancedSubMap"));
	MarkOverridden(Shared, TEXT("InnerInt"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::ReferencePathsStable")
{
	// A root-relative owned sibling reference (A -> B) plus a non-owned external reference. The owned
	// sibling ref is remapped/root-relative under duplication; the external ref keeps its absolute path.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();

	UArchetypeHashTestSubObject_Overridable* A = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(A);
	UArchetypeHashTestSubObject_Overridable* B = NewObject<UArchetypeHashTestSubObject_Overridable>(Entity);
	EnableOverridableTracking(B);
	A->SiblingRef = B;
	Entity->InstancedSub = A;
	Entity->InstancedSub2 = B;
	Entity->ExternalRef = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	MarkOverridden(Entity, TEXT("InstancedSub"));
	MarkOverridden(Entity, TEXT("InstancedSub2"));
	MarkOverridden(Entity, TEXT("ExternalRef"));
	MarkOverridden(A, TEXT("SiblingRef"));

	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::DuplicatePreservesHash::EmptyOverrideSet")
{
	// Manager-tracked overridable object with NO recorded overrides - distinct from the plain-class
	// collapse. Hash is (class, archetype) only, and must still be stable under duplication.
	UArchetypeHashTestObject_Overridable* Entity = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	CheckDuplicatePreservesArchetypeHash(Entity);
}

TEST_CASE("UE::ArchetypeHash::ComputeArchetypeHash::HashDiscriminatesSetupsAndOverrides")
{
	// Discrimination guard: without this the DuplicatePreserves* suite could pass vacuously on a broken
	// hash that returns a constant. Two different override VALUES must hash differently, and recording an
	// additional override must change the hash.
	UArchetypeHashTestObject_Overridable* A = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	A->IntValue = 1;
	MarkOverridden(A, TEXT("IntValue"));

	UArchetypeHashTestObject_Overridable* B = MakeTestObject<UArchetypeHashTestObject_Overridable>();
	B->IntValue = 2;
	MarkOverridden(B, TEXT("IntValue"));

	const FBlake3Hash HashA = UE::ArchetypeHash::ComputeArchetypeHash(A);
	const FBlake3Hash HashB = UE::ArchetypeHash::ComputeArchetypeHash(B);
	CHECK(HashA != HashB);

	A->NameValue = TEXT("x");
	MarkOverridden(A, TEXT("NameValue"));
	CHECK(UE::ArchetypeHash::ComputeArchetypeHash(A) != HashA);
}

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITORONLY_DATA

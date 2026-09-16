// Copyright Epic Games, Inc. All Rights Reserved.

// Runs both as a low-level test in FoundationTests and as a UE automation test in the editor, via
// TestHarnessAdapter. WITH_EDITORONLY_DATA rather than WITH_EDITOR because FOverridableManager is.
// Named under OverridableSerialization to join the suite CI already runs, declared by
// EngineTest/Plugins/SerializationTest's FOverridableSerializationTestFixture.
#include "Misc/CoreMiscDefines.h"

#if WITH_TESTS && WITH_EDITORONLY_DATA

#include "ArchetypeHashTestObjects.h"

#include "Tests/TestHarnessAdapter.h"

#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UnrealType.h"

// Reuses the archetype-hash fixtures for a UsesOverridableSerialization class with an
// ExperimentalOverridableLogic array.

namespace UE::OverridableManagerTest
{

static UArchetypeHashTestObject_Overridable* MakeTrackedEntity()
{
	UArchetypeHashTestObject_Overridable* Entity = NewObject<UArchetypeHashTestObject_Overridable>(GetTransientPackage());
	if (FOverridableManager* Manager = FOverridableManager::TryGet())
	{
		Manager->Enable(Entity);
	}
	return Entity;
}

static UArchetypeHashTestSubObject_Overridable* MakeTrackedElement(FOverridableManager& Manager, UObject* Outer, FName Name)
{
	UArchetypeHashTestSubObject_Overridable* Element = NewObject<UArchetypeHashTestSubObject_Overridable>(Outer, Name);
	Manager.Enable(Element);
	return Element;
}

/** Pre/Post notify a ValueSet on Path with no entry index, filling the containers in between, as a details-panel paste does. */
template<typename TFill>
static void NotifyWholeValueSet(FOverridableManager& Manager, UArchetypeHashTestObject_Overridable* Entity, const FPropertyVisitorPath& Path, TFill&& Fill)
{
	Manager.PreOverrideProperty(Entity, Path, EPropertyChangeType::ValueSet);
	Fill();
	Manager.PostOverrideProperty(Entity, Path, EPropertyChangeType::ValueSet);
}

/** Record a Replace on every property except Skip, so the object is AllOverridden apart from that one. */
static void OverrideEveryPropertyExcept(FOverridableManager& Manager, UObject* Entity, const FProperty* Skip)
{
	for (TFieldIterator<FProperty> It(Entity->GetClass()); It; ++It)
	{
		FProperty* Prop = *It;
		if (Prop == Skip)
		{
			continue;
		}
		const FPropertyVisitorPath Path{FPropertyVisitorInfo(Prop)};
		Manager.OverrideProperty(Entity, Path);
	}
}

/** Leave DeltaSubArray's node Modified while its data is empty. */
static void MakeModifiedEmptiedArray(FOverridableManager& Manager, UArchetypeHashTestObject_Overridable* Entity, FArrayProperty* ArrayProp, FName ElementName)
{
	UArchetypeHashTestSubObject_Overridable* Element = MakeTrackedElement(Manager, Entity, ElementName);
	Entity->DeltaSubArray.Add(Element);

	FPropertyVisitorPath ElementPath;
	ElementPath.Push(FPropertyVisitorInfo(ArrayProp));
	ElementPath.Push(FPropertyVisitorInfo(ArrayProp->Inner, /*Index*/ 0, EPropertyVisitorInfoType::ContainerIndex));
	Manager.PreOverrideProperty(Entity, ElementPath, EPropertyChangeType::ValueSet);
	Manager.PostOverrideProperty(Entity, ElementPath, EPropertyChangeType::ValueSet);

	Entity->DeltaSubArray.Empty();
}

} // namespace UE::OverridableManagerTest

using namespace UE::OverridableManagerTest;

TEST_CASE_NAMED(FOverridableSerializationEmptiedContainerIsOverrideTest, "OverridableSerialization::GetOverriddenState::ModifiedEmptiedContainerCountsAsOverride", "[CoreUObject][EngineFilter]")
{
	// A Modified node over an empty container reaches the terminal arm, which used to return Stop without
	// setting either accumulator. Built directly because the notification flow would clean the node up; still
	// reachable via script mutation or undo, which change contents without a PostEditChange.
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	UClass* Class = UArchetypeHashTestObject_Overridable::StaticClass();
	FArrayProperty* ArrayProp = CastField<FArrayProperty>(Class->FindPropertyByName(TEXT("DeltaSubArray")));
	REQUIRE(ArrayProp != nullptr);
	REQUIRE(ArrayProp->Inner != nullptr);

	UArchetypeHashTestObject_Overridable* Entity = MakeTrackedEntity();

	// Baseline: nothing recorded yet, so there is genuinely nothing to report.
	REQUIRE(Manager->GetOverriddenState(Entity) == EOverriddenState::NoOverrides);

	// A per-entry override promotes the array node from None to Modified.
	UArchetypeHashTestSubObject_Overridable* Element = MakeTrackedElement(*Manager, Entity, TEXT("EmptiedContainerElement"));
	Entity->DeltaSubArray.Add(Element);

	FPropertyVisitorPath ElementPath;
	ElementPath.Push(FPropertyVisitorInfo(ArrayProp));
	ElementPath.Push(FPropertyVisitorInfo(ArrayProp->Inner, /*Index*/ 0, EPropertyVisitorInfoType::ContainerIndex));
	Manager->PreOverrideProperty(Entity, ElementPath, EPropertyChangeType::ValueSet);
	Manager->PostOverrideProperty(Entity, ElementPath, EPropertyChangeType::ValueSet);

	const FPropertyVisitorPath ArrayPath{FPropertyVisitorInfo(ArrayProp)};
	REQUIRE(Manager->GetOverriddenPropertyOperation(Entity, ArrayPath) == EOverriddenPropertyOperation::Modified);

	// The op must survive the emptying, or this is not the shape under test.
	Entity->DeltaSubArray.Empty();
	REQUIRE(Manager->GetOverriddenPropertyOperation(Entity, ArrayPath) == EOverriddenPropertyOperation::Modified);
	REQUIRE(Entity->DeltaSubArray.Num() == 0);

	// This returned NoOverrides before the fix.
	CHECK(Manager->GetOverriddenState(Entity) == EOverriddenState::HasOverrides);
}

TEST_CASE_NAMED(FOverridableSerializationExternalizedOnlyNodeTest, "OverridableSerialization::GetOverriddenState::ExternalizedOnlyNodeIsNotAnOverride", "[CoreUObject][EngineFilter]")
{
	// PropertyArray.cpp restores this shape on load for every ExperimentalExternalObjects array, regardless
	// of element count: a Modified node carrying one Externalized sub-node. verse::entity::OwnedEntities is
	// such an array, so any entity with no owned entities has it. That is not a divergence, and treating node
	// existence as one made every such entity report HasOverrides after load.
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	FArrayProperty* ArrayProp = CastField<FArrayProperty>(
		UArchetypeHashTestObject_Overridable::StaticClass()->FindPropertyByName(TEXT("DeltaSubArray")));
	REQUIRE(ArrayProp != nullptr);

	UArchetypeHashTestObject_Overridable* Entity = MakeTrackedEntity();
	FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Entity);
	REQUIRE(Set != nullptr);

	// Reproduce the restore exactly as PropertyArray.cpp does it.
	const FPropertyVisitorPath ArrayPath{FPropertyVisitorInfo(ArrayProp)};
	const FArchiveSerializedPropertyChain ArrayChain = ArrayPath.ToSerializedPropertyChain();
	FOverriddenPropertyNode* ArrayNode =
		Set->RestoreOverriddenPropertyOperation(EOverriddenPropertyOperation::Modified, &ArrayChain, /*Property*/ nullptr);
	REQUIRE(ArrayNode != nullptr);
	Set->RestoreSubPropertyOperation(EOverriddenPropertyOperation::Externalized, *ArrayNode, FOverriddenPropertyNodeID());

	REQUIRE(Manager->GetOverriddenPropertyOperation(Entity, ArrayPath) == EOverriddenPropertyOperation::Modified);
	REQUIRE(Entity->DeltaSubArray.Num() == 0);

	CHECK(Manager->GetOverriddenState(Entity) == EOverriddenState::NoOverrides);
}

TEST_CASE_NAMED(FOverridableSerializationSelfReferenceTest, "OverridableSerialization::GetOverriddenState::SelfReferenceTerminates", "[CoreUObject][EngineFilter]")
{
	// A self-pointer must not recurse. Excluded because SubObject->IsIn(Object) is false for self; replacing
	// that with an ownership helper accepting the root did cause a stack overflow during development.
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	UArchetypeHashTestObject_Overridable* Entity = MakeTrackedEntity();
	Entity->ExternalRef = Entity;

	// Must terminate at all, and a self-pointer is not ownership, so nothing is overridden.
	CHECK(Manager->GetOverriddenState(Entity) == EOverriddenState::NoOverrides);
}

TEST_CASE_NAMED(FOverridableSerializationPartialCoverageTest, "OverridableSerialization::GetOverriddenState::ModifiedEmptiedContainerIsNotFullCoverage", "[CoreUObject][EngineFilter]")
{
	// Covers bAllOverridden = false in that same arm, which the case above cannot: a later property at op None
	// clears it anyway. It only matters when every other property is overridden. Modified is partial by
	// definition, so without the assignment this reports AllOverridden.
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	UClass* Class = UArchetypeHashTestObject_Overridable::StaticClass();
	FArrayProperty* ArrayProp = CastField<FArrayProperty>(Class->FindPropertyByName(TEXT("DeltaSubArray")));
	REQUIRE(ArrayProp != nullptr);
	REQUIRE(ArrayProp->Inner != nullptr);

	// If the control is not AllOverridden the subject proves nothing, so fail here rather than vacuously.
	UArchetypeHashTestObject_Overridable* Control = MakeTrackedEntity();
	OverrideEveryPropertyExcept(*Manager, Control, ArrayProp);
	Manager->OverrideProperty(Control, FPropertyVisitorPath{FPropertyVisitorInfo(ArrayProp)});
	REQUIRE(Manager->GetOverriddenState(Control) == EOverriddenState::AllOverridden);

	// Subject: identical, except DeltaSubArray is Modified over emptied data rather than Replace.
	UArchetypeHashTestObject_Overridable* Subject = MakeTrackedEntity();
	OverrideEveryPropertyExcept(*Manager, Subject, ArrayProp);
	MakeModifiedEmptiedArray(*Manager, Subject, ArrayProp, TEXT("PartialCoverageElement"));

	const FPropertyVisitorPath ArrayPath{FPropertyVisitorInfo(ArrayProp)};
	REQUIRE(Manager->GetOverriddenPropertyOperation(Subject, ArrayPath) == EOverriddenPropertyOperation::Modified);
	REQUIRE(Subject->DeltaSubArray.Num() == 0);

	CHECK(Manager->GetOverriddenState(Subject) == EOverriddenState::HasOverrides);
}

TEST_CASE_NAMED(FOverridableSerializationValueSetWithoutIndexOnArrayTest, "OverridableSerialization::NotifyPropertyChange::ValueSetWithoutIndexReplacesOverridableArray", "[CoreUObject][EngineFilter]")
{
	// Pasting a whole container notifies ValueSet on it with no entry index. That used to trip a checkf; the meaning
	// is a full replacement, the same as an Unspecified change without an index.
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	FArrayProperty* ArrayProp = CastField<FArrayProperty>(UArchetypeHashTestObject_Overridable::StaticClass()->FindPropertyByName(TEXT("DeltaSubArray")));
	REQUIRE(ArrayProp != nullptr);

	UArchetypeHashTestObject_Overridable* Entity = MakeTrackedEntity();
	UArchetypeHashTestSubObject_Overridable* Element = MakeTrackedElement(*Manager, Entity, TEXT("WholeArrayElement"));

	const FPropertyVisitorPath ArrayPath{FPropertyVisitorInfo(ArrayProp)};
	NotifyWholeValueSet(*Manager, Entity, ArrayPath, [&]() { Entity->DeltaSubArray.Add(Element); });

	CHECK(Manager->GetOverriddenPropertyOperation(Entity, ArrayPath) == EOverriddenPropertyOperation::Replace);
	CHECK(Manager->GetOverriddenState(Entity) == EOverriddenState::HasOverrides);
}

TEST_CASE_NAMED(FOverridableSerializationValueSetWithoutIndexOnMapTest, "OverridableSerialization::NotifyPropertyChange::ValueSetWithoutIndexReplacesOverridableMap", "[CoreUObject][EngineFilter]")
{
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	FMapProperty* MapProp = CastField<FMapProperty>(UArchetypeHashTestObject_Overridable::StaticClass()->FindPropertyByName(TEXT("DeltaSubMap")));
	REQUIRE(MapProp != nullptr);

	UArchetypeHashTestObject_Overridable* Entity = MakeTrackedEntity();
	UArchetypeHashTestSubObject_Overridable* Element = MakeTrackedElement(*Manager, Entity, TEXT("WholeMapElement"));

	const FPropertyVisitorPath MapPath{FPropertyVisitorInfo(MapProp)};
	NotifyWholeValueSet(*Manager, Entity, MapPath, [&]() { Entity->DeltaSubMap.Add(7, Element); });

	CHECK(Manager->GetOverriddenPropertyOperation(Entity, MapPath) == EOverriddenPropertyOperation::Replace);
	CHECK(Manager->GetOverriddenState(Entity) == EOverriddenState::HasOverrides);
}

TEST_CASE_NAMED(FOverridableSerializationValueSetOnStructFansOutToContainersTest, "OverridableSerialization::NotifyPropertyChange::ValueSetOnStructReplacesContainedOverridableContainers", "[CoreUObject][EngineFilter]")
{
	// The details panel pastes a struct as one ValueSet on the struct property; NotifyAllPropertyChange fans that
	// out to the overridable containers inside it with no index. This is the shape that crashed pasting a
	// tag_instance_container (SOL-8816).
	FOverridableManager* Manager = FOverridableManager::TryGet();
	REQUIRE(Manager != nullptr);

	FStructProperty* StructProp = CastField<FStructProperty>(UArchetypeHashTestObject_Overridable::StaticClass()->FindPropertyByName(TEXT("DeltaContainersInStruct")));
	REQUIRE(StructProp != nullptr);
	FArrayProperty* ArrayProp = CastField<FArrayProperty>(StructProp->Struct->FindPropertyByName(TEXT("DeltaSubArray")));
	FMapProperty* MapProp = CastField<FMapProperty>(StructProp->Struct->FindPropertyByName(TEXT("DeltaSubMap")));
	REQUIRE(ArrayProp != nullptr);
	REQUIRE(MapProp != nullptr);

	UArchetypeHashTestObject_Overridable* Entity = MakeTrackedEntity();
	UArchetypeHashTestSubObject_Overridable* ArrayElement = MakeTrackedElement(*Manager, Entity, TEXT("StructArrayElement"));
	UArchetypeHashTestSubObject_Overridable* MapElement = MakeTrackedElement(*Manager, Entity, TEXT("StructMapElement"));

	const FPropertyVisitorPath StructPath{FPropertyVisitorInfo(StructProp)};
	NotifyWholeValueSet(*Manager, Entity, StructPath, [&]()
	{
		Entity->DeltaContainersInStruct.DeltaSubArray.Add(ArrayElement);
		Entity->DeltaContainersInStruct.DeltaSubMap.Add(7, MapElement);
	});

	FPropertyVisitorPath ArrayPath{FPropertyVisitorInfo(StructProp)};
	ArrayPath.Push(FPropertyVisitorInfo(ArrayProp));
	FPropertyVisitorPath MapPath{FPropertyVisitorInfo(StructProp)};
	MapPath.Push(FPropertyVisitorInfo(MapProp));

	CHECK(Manager->GetOverriddenPropertyOperation(Entity, ArrayPath) == EOverriddenPropertyOperation::Replace);
	CHECK(Manager->GetOverriddenPropertyOperation(Entity, MapPath) == EOverriddenPropertyOperation::Replace);
	CHECK(Manager->GetOverriddenState(Entity) == EOverriddenState::HasOverrides);
}

#endif // WITH_LOW_LEVEL_TESTS && WITH_EDITORONLY_DATA

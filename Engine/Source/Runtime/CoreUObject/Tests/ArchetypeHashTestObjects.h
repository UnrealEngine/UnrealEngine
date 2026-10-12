// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// These fixtures back the editor-only ComputeArchetypeHash tests. The UCLASS declarations are
// guarded by WITH_TESTS only (NOT && WITH_EDITOR): UHT emits their reflection (.gen.cpp)
// unconditionally, so an editor-disabled tests target (e.g. FoundationTests) would compile the
// gen code against stripped class declarations. The test bodies that need the override manager are
// gated in ArchetypeHashTest.cpp by WITH_LOW_LEVEL_TESTS && WITH_EDITORONLY_DATA instead - the manager
// is WITH_EDITORONLY_DATA (not WITH_EDITOR), so the tests must match that to run in editor-data targets.
#if WITH_TESTS

#include "Math/Box.h"
#include "Math/Quat.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"

#include "ArchetypeHashTestObjects.generated.h"

/** Plain reflected payload struct, stored inside an FInstancedStruct to exercise the custom-
 *  serializer routing: FInstancedStruct keeps its payload behind non-reflected members, so the hash
 *  must reach SerializeItem (capturing type + payload) rather than field-walking the wrapper. */
USTRUCT()
struct FArchetypeHashTestInnerStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/**
 * A struct that wraps a TSet. This is the reachable nested-container shape: UHT forbids directly
 * nested containers (TMap<K, TSet<V>>), but a struct holding a container can appear as a TMap value,
 * TSet element, TArray element, or a Replace'd struct field. The hash must field-walk the struct and
 * route the inner set through the sorted-digest path rather than SerializeItem's storage order.
 */
USTRUCT()
struct FArchetypeHashTestStructWithSet
{
	GENERATED_BODY()

	UPROPERTY()
	TSet<int32> Items;
};

/**
 * Overridable containers behind a struct, the shape a details-panel paste of the struct notifies through.
 * Driven by change notifications only and never instanced from a template, so ForcePostConstructLink is not needed here.
 */
USTRUCT()
struct FArchetypeHashTestOverridableContainers
{
	GENERATED_BODY()

	UPROPERTY(Instanced, ExperimentalOverridableLogic)
	TArray<TObjectPtr<UObject>> DeltaSubArray;

	UPROPERTY(Instanced, ExperimentalOverridableLogic)
	TMap<int32, TObjectPtr<UObject>> DeltaSubMap;
};

/**
 * Pure-hash fixtures: deliberately do NOT inherit IArchetypePackable so the tests in
 * ArchetypeHashTest.cpp prove the hash works without any pack-pipeline types in scope.
 *
 * Two variants per fixture:
 *   - Plain (no UsesOverridableSerialization): exercises the hash's no-manager path, where the
 *     instance collapses to (class, archetype) and per-instance value drift is invisible.
 *   - Overridable (UsesOverridableSerialization=true): exercises the manager-tracked path,
 *     including override-structure discrimination tests that don't apply to plain classes.
 * Each TEST_CASE instantiates a concrete fixture directly: most use the Overridable variant (to
 * exercise override-structure discrimination); the PlainObject test uses the plain variant to prove
 * the no-manager (class, archetype) collapse.
 */

UCLASS()
class UArchetypeHashTestSubObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 InnerInt = 0;

	UPROPERTY()
	FName InnerName;
};

UCLASS(meta=(UsesOverridableSerialization=true))
class UArchetypeHashTestSubObject_Overridable : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 InnerInt = 0;

	UPROPERTY()
	FName InnerName;

	/** Reference to a SIBLING object owned by the same parent root - exercises the single-root
	 *  ownership decision (must hash as root-relative [Sub], not absolute [Ext]). */
	UPROPERTY()
	TObjectPtr<UObject> SiblingRef;
};

UCLASS()
class UArchetypeHashTestObject : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 IntValue = 0;

	UPROPERTY()
	FName NameValue;

	/** Instanced sub-object - exercises recursion through owned references. */
	UPROPERTY(Instanced)
	TObjectPtr<UObject> InstancedSub;
};

UCLASS(meta=(UsesOverridableSerialization=true))
class UArchetypeHashTestObject_Overridable : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 IntValue = 0;

	UPROPERTY()
	FName NameValue;

	/** Instanced sub-object - exercises recursion through owned references. */
	UPROPERTY(Instanced)
	TObjectPtr<UObject> InstancedSub;

	/** Second instanced pointer - set equal to InstancedSub to exercise the revisit guard. */
	UPROPERTY(Instanced)
	TObjectPtr<UObject> InstancedSub2;

	/** Non-instanced external reference - exercises the [Ext]/[Null] reference paths
	 *  (not owned by the hash root, so hashed by class-path + object-path). */
	UPROPERTY()
	TObjectPtr<UObject> ExternalRef;

	/** TOptional<POD> - exercises the optional set/unset + inner-POD hash path. */
	UPROPERTY()
	TOptional<int32> OptionalInt;

	/** POD-struct array with inter-field padding - exercises the struct-field padding-skip walk.
	 *  FBox is two FVectors + a uint8, so its layout carries trailing padding. */
	UPROPERTY()
	TArray<FBox> BoxArray;

	/** Natively-serialized struct (WithSerializer) - routes through the SerializeItem fallback
	 *  rather than the POD fast path. */
	UPROPERTY()
	FQuat QuatValue = FQuat::Identity;

	/** Fixed C-array (ArrayDim > 1) - exercises the per-element static-array hash path, which must
	 *  hash GetElementSize() per visited element rather than over-reading the whole-array GetSize(). */
	UPROPERTY()
	int32 IntCArray[3] = {0, 0, 0};

	/** FName value - CPF_IsPlainOldData but must hash by string, not raw name-table bytes. */
	UPROPERTY()
	FName NameByteCheck;

	/** TMap / TSet - exercise the order-independent sorted-digest container hash paths. */
	UPROPERTY()
	TMap<int32, int32> IntMap;

	UPROPERTY()
	TSet<int32> IntSet;

	/** Dynamic TArray - exercises the ordered element hash path (position is significant). */
	UPROPERTY()
	TArray<int32> IntArray;

	/** TOptional with a non-POD inner - exercises the explicit bIsSet token + unified inner routing
	 *  (the SerializeItem-fallthrough branch that previously emitted no set/unset token). */
	UPROPERTY()
	TOptional<FString> OptionalString;

	/** Struct-wrapped TSet - exercises struct field-walk routing the inner set through the
	 *  sorted-digest path (the reachable nested-container case). */
	UPROPERTY()
	FArchetypeHashTestStructWithSet StructWithSet;

	/** FInstancedStruct - a custom-serializer struct whose payload lives behind non-reflected
	 *  members. Must route to SerializeItem so differing inner content hashes distinctly (field-
	 *  walking the wrapper would hash nothing and collide). */
	UPROPERTY()
	FInstancedStruct InstancedStructValue;

	/** Instanced array of owned sub-objects - exercises the Modified-op on TArray<instanced object>
	 *  branch (per-element HashReferenceInto recursion). */
	UPROPERTY(Instanced)
	TArray<TObjectPtr<UObject>> InstancedSubArray;

	/** Instanced map of owned sub-objects - exercises the per-entry Visited snapshot when a single
	 *  owned sub-object is shared across two entries. */
	UPROPERTY(Instanced)
	TMap<int32, TObjectPtr<UObject>> InstancedSubMap;

	/** Instanced object reference behind a TOptional (the Verse TOptional<TInterfaceInstance> shape) -
	 *  notification chains through it must forward into the referenced sub-object rather than keep
	 *  addressing this container's layout. Notification-driven only, so no ForcePostConstructLink. */
	UPROPERTY(Instanced)
	TOptional<TObjectPtr<UObject>> OptionalInstancedSub;

	/** Natively serialized struct behind a TOptional (see WithSerializer in TQuatStructOpsTypeTraits) -
	 *  the value serializes as one blob, so restoring an operation on one of its members must promote
	 *  the optional's node to Replace instead of recording a member sub-node. */
	UPROPERTY()
	TOptional<FQuat> OptionalQuat;

	/**
	 * Mirrors verse::entity::Components. ExperimentalOverridableLogic is what makes the manager record
	 * per-element Add/Remove sub-nodes; without it any edit degrades to a whole-array Replace.
	 *
	 * ForcePostConstructLink is required, not decorative: without it sub-object template instancing never
	 * runs, so an instance created from a template copies the template's element pointer and GetArchetype()
	 * stays the CDO.
	 */
	UPROPERTY(Instanced, ExperimentalOverridableLogic, ForcePostConstructLink)
	TArray<TObjectPtr<UObject>> DeltaSubArray;

	/** Map counterpart to DeltaSubArray, and the only way to reach a Modified map. */
	UPROPERTY(Instanced, ExperimentalOverridableLogic, ForcePostConstructLink)
	TMap<int32, TObjectPtr<UObject>> DeltaSubMap;

	/** Overridable containers one struct level down, for notifications that fan out from the struct. */
	UPROPERTY()
	FArchetypeHashTestOverridableContainers DeltaContainersInStruct;


	/** Soft object pointer - exercises the archive operator<<(FSoftObjectPtr&) path (reached via
	 *  SerializeItem), hashing the soft path string. */
	UPROPERTY()
	TSoftObjectPtr<UObject> SoftRef;

	/** Weak object pointer - exercises the archive operator<<(FWeakObjectPtr&) path, which resolves
	 *  and routes the referent through HashReferenceInto. */
	UPROPERTY()
	TWeakObjectPtr<UObject> WeakRef;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	/** Lazy object pointer - exercises the archive operator<<(FLazyObjectPtr&) path. */
	UPROPERTY()
	TLazyObjectPtr<UObject> LazyRef;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

#endif // WITH_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/FieldPath.h"
#include "UObject/SoftObjectPtr.h"

#include "EntityMetaDataGeneratedTestTypes.generated.h"

/*
 * Native classes the entity metadata type generator and the payload mappings are tested with in memory (EntityMetaDataGeneratedStructsTest.cpp,
 * EntityMetaDataPayloadMappingTest.cpp, EntityMetaDataComposeStructureTest.cpp, EntityMetaDataGuardsTest.cpp,
 * EntityMetaDataRecordRulesTest.cpp). No record rules apply to them outside a test (the tests apply theirs for the time of a check, see
 * FScopedTestRules), and no content holds them. The payload mapping over the mapping
 * classes (PayloadMappingTest.Switchable, from UEntityMetaDataTestMappingSource onto FEntityMetaDataTestMappingDestination) stays registered once a
 * test registered it, and fits those classes whenever no test switched the mapping's source class (GetSwitchableSource).
 */

/** The innermost element of three nested arrays of subobjects. */
UCLASS()
class UEntityMetaDataTestPoint : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float X = 0.0f;
};

/** An element holding an array of subobjects of its own. */
UCLASS()
class UEntityMetaDataTestLayer : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Weight = 0.0f;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TArray<TObjectPtr<UEntityMetaDataTestPoint>> Points;
};

/** An element holding an array of elements that hold arrays themselves. */
UCLASS()
class UEntityMetaDataTestDetail : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Scale = 0.0f;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TArray<TObjectPtr<UEntityMetaDataTestLayer>> Layers;
};

/** Stands for a component class with three nested arrays of subobjects: Details[...].Layers[...].Points[...]. */
UCLASS()
class UEntityMetaDataTestArrayHolder : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Value = 0.0f;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TArray<TObjectPtr<UEntityMetaDataTestDetail>> Details;
};

/** A struct holding an object reference, which a free struct cannot hold. */
USTRUCT()
struct FEntityMetaDataTestReferenceHolder
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UObject> Target = nullptr;
};

/** One property of each kind the generator decides on differently: what CanHoldProperty answers for each is checked against its types. */
UCLASS()
class UEntityMetaDataTestHoldCases : public UObject
{
	GENERATED_BODY()

public:
	/** A map: held. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TMap<FName, int32> Loot;

	/** A hard reference to an object that is not a subobject: not held. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UObject> Owner = nullptr;

	/** A struct holding an object reference: not held. */
	UPROPERTY(EditAnywhere, Category = "Test")
	FEntityMetaDataTestReferenceHolder Spawn;

	/** A subobject field: held (an entry of the header, and the subobject's own value). */
	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TObjectPtr<UEntityMetaDataTestPoint> Anchor = nullptr;

	/** A soft object reference: held (its path). */
	UPROPERTY(EditAnywhere, Category = "Test")
	TSoftObjectPtr<UObject> Asset;
};

/**
 * A map the override system tracks entry by entry (ExperimentalOverridableLogic): a level can add or remove single entries, its node then
 * Modified with an operation per key, where a map without it is saved whole (Compose.StaleContainerChangedByElement).
 */
UCLASS()
class UEntityMetaDataTestOverridableMapHolder : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, ExperimentalOverridableLogic, Category = "Test")
	TMap<FName, int32> Loot;
};

DECLARE_DYNAMIC_DELEGATE(FEntityMetaDataTestPing);

/**
 * Properties whose values the record's bytes cannot hold although no reflected field of theirs is an object reference (the engine counts
 * what their types serialize), and plain values the bytes hold: what CanHoldProperty answers for each is checked.
 */
UCLASS()
class UEntityMetaDataTestReferenceCases : public UObject
{
	GENERATED_BODY()

public:
	/** An instanced struct, which serializes its struct type (an object): not held. */
	UPROPERTY(EditAnywhere, Category = "Test")
	FInstancedStruct Bag;

	/** A field path, which serializes its owner (an object): not held. */
	UPROPERTY(EditAnywhere, Category = "Test")
	TFieldPath<FProperty> Field;

	/** A delegate, which serializes its object (a weak reference): not held. */
	UPROPERTY()
	FEntityMetaDataTestPing Ping;

	/** Soft object pointers inside a container: not held (only a soft reference at the top level is held, as a path). */
	UPROPERTY(EditAnywhere, Category = "Test")
	TArray<TSoftObjectPtr<UObject>> Assets;

	/** Plain values: held. */
	UPROPERTY(EditAnywhere, Category = "Test")
	double Speed = 0.0;

	UPROPERTY(EditAnywhere, Category = "Test")
	bool bLit = false;

	UPROPERTY(EditAnywhere, Category = "Test")
	int64 Count = 0;

	UPROPERTY(EditAnywhere, Category = "Test")
	FLinearColor Tint = FLinearColor::White;

	UPROPERTY(EditAnywhere, Category = "Test")
	FTransform Offset;
};

/** A class whose rules record Armor alone, until rules registered later for its subclass UEntityMetaDataTestFastTank record Speed too. */
UCLASS()
class UEntityMetaDataTestTank : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Armor = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Test")
	float Speed = 0.0f;
};

UCLASS()
class UEntityMetaDataTestFastTank : public UEntityMetaDataTestTank
{
	GENERATED_BODY()
};

/**
 * A class whose subobject field Inner holds an object of its own class: with its subclass UEntityMetaDataTestFastSelfNest standing for a
 * component class, Inner can hold a subobject of the component's class (Generated.Structs.RecordedPropertiesByPath).
 */
UCLASS()
class UEntityMetaDataTestSelfNest : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Weight = 0.0f;

	UPROPERTY(EditAnywhere, Instanced, Category = "Test")
	TObjectPtr<UEntityMetaDataTestSelfNest> Inner;
};

UCLASS()
class UEntityMetaDataTestFastSelfNest : public UEntityMetaDataTestSelfNest
{
	GENERATED_BODY()
};

/** A payload mapping source with the field the mapping copies (Amount). */
UCLASS()
class UEntityMetaDataTestMappingSource : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Amount = 0.0f;
};

/** A payload mapping source without the copied field Amount: what a rebuild that removed Amount leaves. */
UCLASS()
class UEntityMetaDataTestMappingSourceWithoutField : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	float Other = 0.0f;
};

/** A payload mapping destination. */
USTRUCT()
struct FEntityMetaDataTestMappingDestination
{
	GENERATED_BODY()

	UPROPERTY()
	float Amount = 0.0f;
};

/** A payload mapping source with wide numbers, which no record rules record. */
UCLASS()
class UEntityMetaDataTestMappingWideSource : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	int64 Count = 0;

	UPROPERTY(EditAnywhere, Category = "Test")
	double Amount = 0.0;

	UPROPERTY(EditAnywhere, Category = "Test")
	TObjectPtr<UObject> Target = nullptr;
};

/** A payload of UEntityMetaDataTestMappingWideSource's values (fields named after its properties). */
USTRUCT()
struct FEntityMetaDataTestMappingWidePayload
{
	GENERATED_BODY()

	UPROPERTY()
	int64 Count = 0;

	UPROPERTY()
	double Amount = 0.0;
};

/** A payload mapping destination with narrower numbers than its source. */
USTRUCT()
struct FEntityMetaDataTestMappingNarrowDestination
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Count = 0;

	UPROPERTY()
	float Amount = 0.0f;
};

/** A payload mapping destination holding a hard object reference. */
USTRUCT()
struct FEntityMetaDataTestMappingObjectDestination
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> Target = nullptr;
};

/**
 * A byte-backed enum (held as TEnumAsByte) a payload mapping copies from: 3 values, Third (2) being one EEntityMetaDataTestByteEnumB lacks (its
 * _MAX).
 */
UENUM()
enum EEntityMetaDataTestByteEnumA : int
{
	EntityMetaDataTestByteA_First,
	EntityMetaDataTestByteA_Second,
	EntityMetaDataTestByteA_Third,
	EntityMetaDataTestByteA_MAX,
};

/** A byte-backed enum (held as TEnumAsByte) a payload mapping copies into: 2 values, First (0) and Second (1). */
UENUM()
enum EEntityMetaDataTestByteEnumB : int
{
	EntityMetaDataTestByteB_First,
	EntityMetaDataTestByteB_Second,
	EntityMetaDataTestByteB_MAX,
};

/** A payload holding Mode as a TEnumAsByte of EEntityMetaDataTestByteEnumA; also a payload mapping destination of the same enum. */
USTRUCT()
struct FEntityMetaDataTestMappingByteEnumPayload
{
	GENERATED_BODY()

	UPROPERTY()
	TEnumAsByte<EEntityMetaDataTestByteEnumA> Mode = EntityMetaDataTestByteA_First;
};

/** A payload mapping destination holding Mode as a TEnumAsByte of another enum than the payload's (EEntityMetaDataTestByteEnumB). */
USTRUCT()
struct FEntityMetaDataTestMappingByteEnumDestination
{
	GENERATED_BODY()

	UPROPERTY()
	TEnumAsByte<EEntityMetaDataTestByteEnumB> Mode = EntityMetaDataTestByteB_First;
};

/** A mesh component payload holding the sort priority alone (fields named after the mesh component's properties). */
USTRUCT()
struct FEntityMetaDataTestPartialMeshPayload
{
	GENERATED_BODY()

	UPROPERTY()
	int64 TranslucencySortPriority = 0;
};

/** The payload UEntityMetaDataTestSectionPayloadSource adds to its package's structured metadata. */
USTRUCT()
struct FEntityMetaDataTestSectionPayload
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;
};

/**
 * An object that is not an entity and adds a payload of its own to its package's structured metadata (as any object of an entity package
 * can), so that a package holds a structured metadata section without any entity record.
 */
UCLASS()
class UEntityMetaDataTestSectionPayloadSource : public UObject
{
	GENERATED_BODY()

public:
#if WITH_EDITORONLY_DATA
	static void GetPackageStructuredMetadata(FPackageStructuredMetadataContext& Context);
#endif
};

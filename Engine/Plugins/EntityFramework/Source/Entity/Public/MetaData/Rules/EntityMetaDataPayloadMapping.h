// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"

#define UE_API ENTITY_API

class FProperty;
class UClass;
class UScriptStruct;
class UStruct;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Rules
{

/**
 * The values of a struct holding a source's complete values, looked up by the name each source property is declared with in Verse.
 *
 * Why Verse names:
 *   - payload fields keep the reflected property names, which Verse mangles (a `var CastShadow` is reflected as "__verse_0x..._CastShadow");
 *   - mappings name sources as the source class declares them, so the names are decoded once here.
 *
 * Example: a composed component's payload (FEntityMetaDataComposedComponent::Payload), holding the component's values with every
 * inheritance level applied.
 */
class FPayloadSourceValues
{
public:
	/** The fields of InStruct at InMemory, a struct whose fields are named after the source properties. */
	UE_API FPayloadSourceValues(const UStruct& InStruct, const void* InMemory);

	/** The field holding this source, or null when the struct has no such field. */
	UE_API const FProperty* FindField(FName InVerseName) const;

	/** The value of a field FindField returned. */
	UE_API const void* GetFieldValue(const FProperty& InField) const;

private:
	const void* FieldsMemory = nullptr;

	/** The fields by Verse name of the struct, case-sensitively (TVerseNameKeyFuncs), found once per struct and shared (see the constructor). */
	const TMap<FName, const FProperty*, FDefaultSetAllocator, TVerseNameKeyFuncs<const FProperty*>>* SharedFieldsByVerseName = nullptr;
};

/** What FPayloadMapping::ApplyTo did with a payload. */
struct FPayloadMappingApplyResult
{
	/** Fields filled: the copies done. */
	int32 NumFilled = 0;

	/**
	 * Verse names of the sources the mapping reads whose fields keep the caller's seed.
	 *
	 * 3 cases:
	 *   - the payload has no field for the source (the rules do not record it, or the payload's type is older than the mapping);
	 *   - the value's type cannot fill the field;
	 *   - the number is out of the field's range.
	 *
	 * A reader reports them as stale sources (FReadResult::StaleSources): the values may differ from loading's.
	 */
	TArray<FName> FailedSources;

	/**
	 * Nothing was applied, when:
	 *   - there is no payload (null source);
	 *   - the mapping's struct cannot be found;
	 *   - the destination is not the mapping's struct (an error is logged).
	 */
	bool bNotApplied = false;
};

/**
 * A declarative mapping from a composed component's payload onto a destination struct.
 *
 * Results:
 *   - how the reader turns the source properties a record holds (a component's, by property name) into the struct a consumer reads
 *     (FEntityMetaDataMeshComponentValues);
 *   - every destination field is filled from the source property of the same name, unless the mapping excludes it (Exclude);
 *   - a source the payload has no field for leaves the field at the caller's seed (the source's class defaults, or values derived from its
 *     assets), and ApplyTo reports it (FPayloadMappingApplyResult::FailedSources).
 *
 * Why the validation: the tests register a record validation for each registered mapping, under its name, so drift on either side fails
 * SceneGraph.EditorWorkflows.EntityMetaData.RecordValidations instead of silently leaving a field at its seed. It checks that:
 *   - every source resolves on the source class, can be recorded, and is recorded by the class's record rules;
 *   - every destination field has a same-named source or is excluded;
 *   - every copy has compatible types, copies no hard object reference and narrows no number.
 * Readers check fewer of these (IsPayloadMappingUsable).
 *
 * Example: the mesh visualization mapping fills FEntityMetaDataMeshComponentValues (the mesh visualization reader's struct) from
 * mesh_component's properties:
 *   - each field copies the mesh_component property of its name;
 *   - except MeshAsset, which is excluded: mesh_component has no such property, the reader takes the asset from the component's class.
 */
struct FPayloadMapping
{
	/** Identifies the mapping, and names its validation. */
	FName Name;

	/** The class whose properties the record holds. Resolved when used: Verse classes are bound after static initialization. */
	TFunction<const UClass*()> GetSourceClass;

	/** The struct the mapping fills. */
	TFunction<const UScriptStruct*()> GetDestinationStruct;

	/** Destination fields no record source fills: the caller's seed is always their value. */
	TArray<FName> ExcludedFields;

	/** Leaves InDestinationField at the caller's seed. */
	FPayloadMapping& Exclude(FName InDestinationField)
	{
		ExcludedFields.Add(InDestinationField);
		return *this;
	}

	/**
	 * Applies the fields of a struct holding the sources' complete values (a resolved component's payload, see FPayloadSourceValues) onto
	 * InOutDestination, a destination struct instance the caller already seeded.
	 *
	 * Results:
	 *   - each mapped field takes its source's value, converted where needed.
	 *
	 * Edge cases: these leave the field at its seed and are reported (FPayloadMappingApplyResult::FailedSources):
	 *   - a source the struct has no field for;
	 *   - a value of an incompatible type;
	 *   - a number out of the field's range.
	 * T has to be the mapping's destination struct: another type is reported as an error and left untouched (bNotApplied).
	 */
	template<typename T>
	FPayloadMappingApplyResult ApplyTo(const UStruct& InSourceStruct, const void* InSourceMemory, T& InOutDestination) const
	{
		return ApplyFieldsToStruct(InSourceStruct, InSourceMemory, *TBaseStructure<T>::Get(), &InOutDestination);
	}

	/** Appends one error per drift between the mapping, the source class, the record rules and the destination struct (see the struct's doc). */
	UE_API void Validate(TArray<FString>& OutErrors) const;

	/**
	 * Appends the Verse names of every source property the mapping reads, each once: the same-named source of every field not excluded.
	 *
	 * Why: this is what a writer has to record for the mapping to fill its destination.
	 */
	UE_API void GetSourceProperties(TArray<FName>& OutVerseNames) const;

	/**
	 * The checks a reader needs (IsPayloadMappingUsable); appends one error per failed check.
	 *
	 * Results: the source class and destination struct are available, and the mapping still fits them:
	 *   - every field it names exists;
	 *   - every destination field has a source on the class that can be recorded and copied.
	 *
	 * Edge cases:
	 *   - not checked here: the review checks (sources recorded by the rules, hard references, narrowing); a value they would affect reads as a
	 *     stale field instead (FPayloadMappingApplyResult).
	 */
	UE_API void ValidateForReaders(TArray<FString>& OutErrors) const;

private:
	// The entity metadata tests' access to ApplyFieldsToStruct, for destination structs made at run time (no native type for ApplyTo)
	friend struct FPayloadMappingTestAccess;

	/** ApplyTo of a source struct, once the destination's type is known as a struct. */
	UE_API FPayloadMappingApplyResult ApplyFieldsToStruct(const UStruct& InSourceStruct, const void* InSourceMemory, const UScriptStruct& InDestinationType, void* InOutDestination) const;

	/** Validate (bInReviewChecks) or ValidateForReaders. */
	void ValidateChecks(bool bInReviewChecks, TArray<FString>& OutErrors) const;
};

/**
 * Whether the mapping registered under InName still fits its source class and destination struct (FPayloadMapping::ValidateForReaders
 * finds nothing).
 *
 * Results:
 *   - false for a name with no mapping;
 *   - when it does not fit, an Error names the failed check, once per mapping and session.
 *
 * When: game thread only, as every reader. Decided:
 *   - the first time it is asked (only readers ask, so only when entity metadata is read);
 *   - again after the generated structs were dropped (a rebuild may replace the source class).
 *
 * Why: a reader whose mapping does not fit returns Unavailable (RecordMappingDrift) instead of values that may keep a field at its seed.
 */
UE_API bool IsPayloadMappingUsable(FName InName);

/**
 * Registers a mapping under its Name.
 *
 * Edge cases:
 *   - a second mapping of an already registered name is refused with an error: the first stays (FindPayloadMapping's earlier answers point
 *     at it).
 */
UE_API void RegisterPayloadMapping(FPayloadMapping InMapping);

/** The mapping registered under InName, or null. Mappings are registered at startup and never removed. */
UE_API const FPayloadMapping* FindPayloadMapping(FName InName);

} // namespace UE::EntityMetaData::Rules

#endif // WITH_EDITORONLY_DATA

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "MetaData/EntityMetaDataIssue.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "UObject/NameTypes.h"

/**
 * The status every entity metadata reader returns with its output (FReadResult). Declared in the Entity module so a component module's
 * reader hooks (FComponentReader::RefineStatus) can set it; the readers themselves are in the EntityMetaData module (EntityMetaDataReaders.h).
 */
namespace UE::EntityMetaData::Read
{

/**
 * How far a reader's output can be relied on, compared with what loading the entity gives; every entity metadata reader returns one with
 * its output.
 *
 * Edge cases:
 *   - more values may be added later (for a value close to loading's but not equal);
 *   - a value not listed here reads as Unavailable (the output is not to be relied on): a switch over this enum keeps a default case for it;
 *   - FReadResult::HasOutput is the safe test for "a value was written".
 */
enum class EReadStatus : uint8
{
	/** Every field the reader used matches what loading gives. */
	Valid,

	/**
	 * Some fields the reader used may differ from what loading gives (FReadResult::StaleFields, UnresolvedComponents and StaleSources say
	 * which). The output is still filled, as well as the metadata can.
	 */
	Stale,

	/** The metadata cannot answer (FReadResult::Issues says why). The output is left untouched. */
	Unavailable,

	/**
	 * Nothing to read; not a problem.
	 *
	 * Example:
	 *   - a mesh reader on an entity without a mesh component (and no unresolved component that could be one): NotPresent (there is no mesh
	 *     to read);
	 *   - any reader on an entity loading does not create (ClassMissing, TemplateChildMissing): NotPresent (loading has no such entity
	 *     either).
	 */
	NotPresent,
};

#if WITH_EDITORONLY_DATA

/** What a reader returns with its output: see EReadStatus. */
struct FReadResult
{
	EReadStatus Status = EReadStatus::NotPresent;

	/**
	 * The entity's issues, whatever the status, plus the reader issues this reader added (several flags can be set): why the status is not
	 * Valid, for logs, tooltips and reports.
	 */
	EIssue Issues = EIssue::None;

	/**
	 * When Stale: the record paths the reader used that may differ from loading, each relative to the field's component (the component's
	 * FEntityMetaDataComposedComponent::StaleFields the reader reads).
	 *
	 * Example: a prefab P_Truck with a mesh component Body saved CastShadow before the record rules recorded it; the mesh values reader
	 * (ReadComponentValues of FEntityMetaDataMeshComponentValues) on an instance Truck_1 of P_Truck that does not set CastShadow: ["CastShadow"].
	 */
	TArray<FEntityMetaDataRecordPath> StaleFields;

	/**
	 * When Stale or Unavailable: the components compose could not resolve (FEntityMetaDataComposedRecord::UncomposedComponents), by name.
	 * Each may be the component the reader reads, or replace that component, so the reader cannot rule it out.
	 *
	 * Example: the mesh values reader on an entity Truck_1 with a mesh component Body that resolves and a component Siren whose class is not
	 * in memory: ["Siren"] (Siren could be a mesh component too).
	 *
	 * Edge case: an unknown component list (FEntityMetaDataComposedRecord::bComponentListUnknown) names no component: the status says it,
	 * this list does not.
	 */
	TArray<FName> UnresolvedComponents;

	/**
	 * When Stale: the fields of the reader's values struct that kept their seed for this entity (FComponentReader::Read's OutStaleSources):
	 * their values may differ from loading's.
	 *
	 * Example: the mesh values reader on an entity Truck_1 whose mesh component Body has a payload struct with no CastShadow field, while
	 * the "MeshComponentVisualization" mapping copies CastShadow: ["CastShadow"] (FPayloadMappingApplyResult::FailedSources); the value keeps
	 * the seed's CastShadow (the class defaults').
	 */
	TArray<FName> StaleSources;

	/**
	 * When Unavailable with EIssue::UnrecordedValueSet: the values the reader depends on that some level set and the record does not hold,
	 * as record paths relative to their component.
	 *
	 * Examples:
	 *   - the world transform reader (BuildWorldTransform) on an entity whose transform component has an origin set: one path of one
	 *     segment, the reflected name of the origin field (the mangled "__verse_0x<8 hex digits>_OriginInternal"), since the record does not
	 *     hold the origin;
	 *   - the mesh materials reader on an entity whose mesh component's material slot field Tan holds a wrapper with a property bundle field
	 *     Params: the path "Tan.Params" ("<slot field>.<bundle field>").
	 */
	TArray<FEntityMetaDataRecordPath> UnavailableFields;

	/** Whether any of StaleFields, UnresolvedComponents and StaleSources holds an entry: what makes a read Stale beyond its issues. */
	bool HasStaleEntries() const
	{
		return !StaleFields.IsEmpty() || !UnresolvedComponents.IsEmpty() || !StaleSources.IsEmpty();
	}

	/** Empties StaleFields, UnresolvedComponents and StaleSources: a read that became Unavailable has no stale entries. */
	void ResetStaleEntries()
	{
		StaleFields.Reset();
		UnresolvedComponents.Reset();
		StaleSources.Reset();
	}

	/** Adds InOther's StaleFields, UnresolvedComponents and StaleSources to this result's, each once. */
	void AppendStaleEntries(const FReadResult& InOther)
	{
		for (const FEntityMetaDataRecordPath& Path : InOther.StaleFields)
		{
			StaleFields.AddUnique(Path);
		}
		for (const FName Component : InOther.UnresolvedComponents)
		{
			UnresolvedComponents.AddUnique(Component);
		}
		for (const FName Source : InOther.StaleSources)
		{
			StaleSources.AddUnique(Source);
		}
	}

	/**
	 * The stale entries as text, for display and logs: each of StaleFields as its path's text, then each of UnresolvedComponents as
	 * "Unresolved:<Name>", then each of StaleSources as its name.
	 *
	 * Example: StaleFields ["Details[D0].Scale"], UnresolvedComponents ["Siren"], StaleSources ["CastShadow"] give
	 * ["Details[D0].Scale", "Unresolved:Siren", "CastShadow"].
	 */
	TArray<FString> GetStaleEntryTexts() const
	{
		TArray<FString> Texts;
		Texts.Reserve(StaleFields.Num() + UnresolvedComponents.Num() + StaleSources.Num());
		for (const FEntityMetaDataRecordPath& Path : StaleFields)
		{
			Texts.Add(Path.ToString());
		}
		for (const FName Component : UnresolvedComponents)
		{
			Texts.Add(FString(TEXT("Unresolved:")) + Component.ToString());
		}
		for (const FName Source : StaleSources)
		{
			Texts.Add(Source.ToString());
		}
		return Texts;
	}

	/** Whether the output was written: Valid or Stale. The safe test, whatever statuses are added later. */

	bool HasOutput() const
	{
		return Status == EReadStatus::Valid || Status == EReadStatus::Stale;
	}
};

#endif // WITH_EDITORONLY_DATA

} // namespace UE::EntityMetaData::Read

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

namespace UE::EntityMetaData
{
	/**
	 * Why one entity's metadata cannot be trusted.
	 *
	 * Why: a reader meeting any of these loads the real entity instead of reading metadata. A guessed value would be worse than none: nothing
	 * downstream can tell it from a read one, so the error would spread silently.
	 *
	 * Two kinds:
	 *   - Entity issues: set on the entity in the store (FEntityMetaDataStore::GetEntityIssues). Most are decided afresh on every compose, as
	 *     what they depend on can come back; ScanTimeIssues are decided by the package read.
	 *   - Reader issues: set by a reader on its result only, never on an entity (MeshNotFromAsset, RecordMappingDrift, RecordRulesRefused,
	 *     UnrecordedValueSet). The entity's other readers are not affected.
	 */
	enum class EIssue : uint16
	{
		None = 0,

		/**
		 * The entity saved only its overrides, and the template they were saved against cannot be read from metadata: there is nothing to
		 * fold them onto. Loading builds the entity normally.
		 *
		 * Results:
		 *   - nothing is resolved for the entity: only loading it, or saving the prefab again, gives its values.
		 *
		 * When:
		 *   - decided from FEntityMetaDataSavedRecord::Base, which the writer records;
		 *   - also set when whether loading creates the entity cannot be told (see the Example); every entity under such an entity is
		 *     BaseUnavailable too.
		 *
		 * Why Base decides: the payload cannot answer it. A record naming only the fields it has reads the same whether they were overridden
		 * or were all there was to write.
		 *
		 * Example: a prefab P_Truck and Truck_1, an instance of P_Truck placed in a map M, whose record holds only its overrides of P_Truck:
		 *   - P_Truck was saved before entity metadata existed (no offset table, so no metadata section): Truck_1 is BaseUnavailable
		 *     (P_Truck's values cannot be read);
		 *   - P_Truck's file cannot be read while its class is still in memory: Truck_1 is BaseUnavailable (loading still creates Truck_1, but
		 *     P_Truck's values are unknown);
		 *   - P_Truck's own level is BaseUnavailable: so is Truck_1 (its overrides would fold onto unknown values);
		 *   - a child entity Light under Truck_1, in a map M saved with entity metadata off, is BaseUnavailable (map M may have added Light, so
		 *     it is not dropped as TemplateChildMissing; its values are unknown).
		 */
		BaseUnavailable = 1 << 1,

		/**
		 * Two metadata structs of one type on one entity.
		 *
		 * When: decided by the package read.
		 *
		 * Why: a lookup by struct type would return only the first, and no consumer could tell.
		 */
		DuplicateMetadata = 1 << 2,

		/**
		 * Loading builds part of the entity in a way its record does not represent (FEntityMetaDataSavedRecord::bNotRepresentable).
		 *
		 * Results: every reader returns Unavailable.
		 *
		 * When: decided on every compose from the levels' records; for a template-only entity, from the record it reads.
		 *
		 * Example, with a component of the entity:
		 *   - a subobject array of the component holds an element the component's package does not save: NotRepresentable (loading replaces
		 *     it with a new object of class defaults, RecordLoadingRules::IsElementDefaultConstructedOnLoad, which the record cannot say);
		 *   - a subobject of the component starts from its class defaults, and its class has class default subobjects the record lacks:
		 *     NotRepresentable (loading creates them, RecordLoadingRules::HasClassDefaultSubObject, and the record lacks their values).
		 */
		NotRepresentable = 1 << 3,

		/**
		 * The entity's record names a type the metadata cannot find: a component, subobject or struct type that was removed or is not in
		 * memory (Compose::ComposeEntityRecordLevel).
		 *
		 * Results: what the record says about those parts is missing; only loading the entity, or saving its package again, gives the real
		 * value.
		 *
		 * When: decided on every compose, since the type can come back (a plugin mounted again, a class redirect removed).
		 *
		 * Edge cases, not stale:
		 *   - a record written in another format version: dropped instead (MetaDataUnreadable);
		 *   - a recorded property that was removed or changed type: dropped or converted when the record is read, as loading does.
		 */
		StaleRecord = 1 << 4,

		/**
		 * The entity does not exist once its package is loaded: it was inherited from a template that no longer has a child of that name,
		 * and no inheritance level added it.
		 *
		 * Results: the metadata leaves it out, as loading does: tree walks skip it, it is not usable, and every entity under it goes with it.
		 *
		 * When: decided on every compose.
		 *
		 * Why: matches loading on purpose, see KEB_InheritedChildNeedsTemplateChild in EntityMetaDataKnownEngineBehaviors.h. Loading does not
		 * create such a child, whatever the package still holds for it (measured on a renamed, a moved and a deleted prefab child).
		 *
		 * Example: a prefab P_Truck whose template has a child entity Trailer, and Truck_1, an instance of P_Truck placed in a map M:
		 *   - after map M was saved, P_Truck renames Trailer to Cart;
		 *   - Truck_1's Trailer, still in map M's file, has TemplateChildMissing (loading map M does not create it: P_Truck's template has no
		 *     child Trailer any more).
		 *
		 * Pinned by: ManualOnly.EntityMetaData.Probe.EngineBugs.
		 */
		TemplateChildMissing = 1 << 5,

		/**
		 * An inheritance level this entity folds from is StaleRecord: what the entity gets from that level is as untrustworthy as the level.
		 *
		 * Why not StaleRecord: the remedy differs (save the prefab again, not this package), and it concerns a level the entity folds from,
		 * not its own record.
		 */
		InheritsStaleRecord = 1 << 6,

		/**
		 * No inheritance level has a record for the entity: the metadata cannot say which components it has, of which class.
		 *
		 * When: decided on every compose. A level with no metadata base always writes a record for an entity that has a component or that
		 * the level created (even an empty one). So such an entity:
		 *   - is in a package saved before records existed;
		 *   - or was not created at its level and saves no component and no removal.
		 */
		RecordMissing = 1 << 7,

		/**
		 * The entity does not exist once its package is loaded: its class is not in memory, and its package is not on disk, cannot be read,
		 * or holds no class.
		 *
		 * Results: the metadata leaves those objects out, as loading does: tree walks skip them, they are not usable, and every entity under
		 * the entity carries the flag.
		 *
		 * When: decided on every compose, since the prefab can come back.
		 *
		 * Why: loading fails the class import, then every object inside the entity fails to load its outer.
		 *
		 * Edge cases:
		 *   - not set when instance data object placeholders are on, see PlaceholderClass.
		 *
		 * Example: a prefab P_Truck, and Truck_1, an instance of P_Truck placed in a map M. P_Truck's file is deleted: Truck_1 has
		 * ClassMissing (loading map M cannot find P_Truck's class, so creates neither Truck_1 nor any entity under it).
		 *
		 * Pinned by: ManualOnly.EntityMetaData.Parity.MissingPrefab.
		 */
		ClassMissing = 1 << 8,

		/**
		 * The entity's class cannot be found (see ClassMissing), but loading creates the entity with a placeholder class, because instance
		 * data object placeholders are on (IDO.Enable and IDO.Placeholder.Enable) with their feature replacing missing type imports
		 * (IDO.Placeholder.Feature.ReplaceMissingTypeImportsOnLoad, on by default).
		 *
		 * Results: the metadata resolves as loading does. The placeholder has no template, so:
		 *   - only what the entity's own level added survives (its added components and children);
		 *   - what it inherited or modified is gone.
		 *
		 * When: decided on every compose.
		 *
		 * Edge cases, also a reader issue, not set on the entity:
		 *   - a component whose class is gone, which loading keeps with a placeholder class in the same configuration
		 *     (FEntityMetaDataUncomposedComponent::bPlaceholderClass);
		 *   - the record cannot read its values: a reader of that component returns Unavailable, and a reader that may meet it returns Stale;
		 *     both add this issue.
		 */
		PlaceholderClass = 1 << 9,

		/**
		 * Reader issue (mesh readers): the entity's mesh component draws a mesh it makes itself, not the asset of its Mesh wrapper
		 * (verse::mesh_component::DrawsMeshAsset is false for its class).
		 *
		 * Results: the metadata cannot say which mesh such a component draws, nor its slot materials or visualization: those readers return
		 * Unavailable.
		 *
		 * Example: an entity whose mesh component is a capsule_mesh_component, which builds a procedural capsule: MeshNotFromAsset for the
		 * mesh readers (the capsule is not a mesh asset).
		 */
		MeshNotFromAsset = 1 << 10,

		/**
		 * Reader issue: the reader fills its consumer struct through a payload mapping that no longer fits that struct or its source class
		 * (IsPayloadMappingUsable).
		 *
		 * Results: the reader returns Unavailable.
		 *
		 * Why: a field could keep its seed.
		 *
		 * Edge cases:
		 *   - a field the mapping cannot fill from one entity's values (the payload lacks it, a value out of range) is not drift: the reader
		 *     returns Stale, with the field in FReadResult::StaleSources.
		 *
		 * Example: a consumer struct field whose source property the class no longer has, or can no longer record and copy:
		 * RecordMappingDrift.
		 */
		RecordMappingDrift = 1 << 11,

		/**
		 * Reader issue (component readers): the record rules of the component's class are refused (Generated::AreRecordRulesRefused).
		 *
		 * Results: the reader returns Unavailable.
		 *
		 * Why: the rules select a hard reference to a non-subobject, which a record cannot hold. The record may lack a recorded value.
		 */
		RecordRulesRefused = 1 << 12,

		/**
		 * Reader issue: a value the reader depends on is set at some level, or by a component's class defaults, and the record does not hold
		 * it (FEntityMetaDataComposedComponent::IsUnrecordedValueSet).
		 *
		 * Results: the reader returns Unavailable, with those values' record paths in FReadResult::UnavailableFields. Each reader says which values
		 * it depends on.
		 *
		 * Edge cases:
		 *   - also set by the mesh materials reader for a slot whose material wrapper holds a property bundle: the runtime sets the bundle's
		 *     members as material parameters, and the record holds none of them (KEB_MaterialBundleMembersNotRecorded).
		 *
		 * Example: the world transform reader depends on transform_component's origin:
		 *   - with an origin set, the local transform is relative to another entity, an actor or a socket, which the record does not hold;
		 *   - an origin set on the entity or an ancestor makes the world transform Unavailable, with the origin's path;
		 *   - the local transform reader is not affected.
		 */
		UnrecordedValueSet = 1 << 13,

		/**
		 * The package holds metadata for the entity that the scan could not use: what it says about the entity is unknown.
		 *
		 * Results:
		 *   - every reader returns Unavailable;
		 *   - an entity with a parent level carrying the flag reads BaseUnavailable (what that level set is unknown).
		 *
		 * When: decided by the package read (ScanTimeIssues); saving the package again clears it.
		 *
		 * Why: without the flag, the entity would fold its parent levels' values over the missing record and read them as valid.
		 *
		 * Example, with a package that saves entities:
		 *   - an entity's payload fails to decode (a damaged or truncated file, or a writer bug): MetaDataUnreadable for that entity (the
		 *     half-read value is dropped, whatever its struct);
		 *   - an entity's record was written in another format version: MetaDataUnreadable for that entity (the record is dropped too);
		 *   - a structured metadata index or table entry of the package cannot be read: MetaDataUnreadable for every entity of the package
		 *     (what the package says about any of its entities is unknown);
		 *   - the package was saved without entity metadata (no marker of the version read, see FEntityMetaDataPackageMarker):
		 *     MetaDataUnreadable for every entity of the package (no record does not mean "inherits everything" there).
		 */
		MetaDataUnreadable = 1 << 14,
	};
	ENUM_CLASS_FLAGS(EIssue)
} // namespace UE::EntityMetaData

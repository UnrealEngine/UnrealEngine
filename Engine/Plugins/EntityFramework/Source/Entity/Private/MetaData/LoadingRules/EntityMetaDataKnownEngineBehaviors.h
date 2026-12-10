// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/*
 * Known engine behaviors the entity metadata mirrors
 * ===================================================
 *
 * Entity metadata must resolve to what loading the package produces, including where loading loses or changes data. Each entry below is an engine
 * behavior the metadata matches on purpose (or, where it says so, does not match yet), as a boxed table with these rows, in this order: Kind, Raised,
 * Behavior, Example, Engine (where the engine decides it), Metadata (what the metadata does), Repro, Canary (asserts the engine behavior itself),
 * Parity tests (compare metadata with the reloaded map, so they follow an engine change on their own), If this changes (what the metadata must change
 * then). "None." marks a row that does not apply.
 *
 * Each entry has a kind:
 * - Design: an engine rule the metadata mirrors on purpose.
 * - Suspected bug: loading likely does not do what was intended; the metadata still matches it, and Raised says whether the owner was told.
 * - Limitation: works as built, but surprising.
 * - Removed: no longer tracked; the entry says why (not an engine behavior, or the metadata stopped mirroring it by decision).
 * - Limitation, guarded: the metadata does not represent the behavior; it detects the case and flags the entity (every reader of the entity reports
 *   Unavailable), or the one reader that depends on it (that reader reports Unavailable).
 *
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 * | Kind                | Known engine behaviors
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 * | Design              | KEB_ArchetypeByClassAndName, KEB_ComponentNamesAreClassAndIndex, KEB_ComponentCreatesTransformOnInitialization,
 * |                     | KEB_OneComponentPerKeyTypeAfterLoad,
 * |                     | KEB_InheritedChildNeedsTemplateChild, KEB_NonIdentifierSlotsGetNoField, KEB_RenamedOrRetypedPropertyConvertedOnLoad,
 * |                     | KEB_RemovalPlaceholderCountsOnlyWhenExternal, KEB_MissingClassObjectDroppedOnLoad, KEB_RenamedPrefabLoadsThroughRedirector,
 * |                     | KEB_SubObjectArchetypeByName, KEB_VerseSubObjectArraySavedWhole, KEB_UnreferencedSubObjectValuesDropped,
 * |                     | KEB_UnlistedElementNotInstanced, KEB_InstanceOnlyClassRedirectAppliesToTemplates, KEB_ClassRedirectFollowsPackageRedirects.
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 * | Suspected bug       | KEB_ChildRemovalLostOnBaseRename, KEB_VerseColorReachesMIDOpaque, KEB_UndoneExternalChildRemovalKeptOnDisk,
 * |                     | KEB_UndoAfterInternalizeLeavesOwnerUnsavable, KEB_ReinstancingPairsComponentsByNameOnly,
 * |                     | KEB_RedirectFromLivePropertyDependsOnSavedOrder, KEB_ExternalChildRemovalLostOnPrefabRename,
 * |                     | KEB_InheritedTemplateEntityDelaysExternalOverrides, KEB_SameNameSubObjectsShareOneObject,
 * |                     | KEB_InstanceSubObjectKeepsSavedClass, KEB_ComponentRemovalLostOnCompileOnLoad.
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 * | Limitation          | KEB_MeshAssetChangeNeedsClassRegeneration, KEB_OverrideMapKeyTextBecomesOneName, KEB_WrapperPathFromCodeNotKept.
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 * | Removed             | KEB_LevelInstanceExternalChildrenNotLoaded, KEB_LevelRootTransientReplicationComponent.
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 * | Limitation, guarded | KEB_NullNonNullableElementDefaultConstructed, KEB_NullNonNullableFieldTakesArchetypeObject,
 * |                     | KEB_ClassValueRedirectRenamesExports, KEB_MaterialBundleMembersNotRecorded.
 * +---------------------+----------------------------------------------------------------------------------------------------------------------------
 *
 * A canary fails the day the engine behaves differently, most of them with "Known engine behavior KEB_<RuleName> changed"; the pinned-loading
 * checks of the Parity tests fail with their own check names. Then update the entry, the code comments citing "KEB_<RuleName>" and the test
 * expectations relying on the old behavior. Canaries that observe a reload run their steps in one session, with
 * a session reset between steps (UE::EntityMetaData::Tests::Utils::ResetSessionForNextStep).
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ArchetypeByClassAndName]
 * | An object's archetype on load is picked by class and name; the override system is not consulted.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A component (or child entity) whose class and name match an object under the archetype of its outer gets that object as
 * |                 | archetype on load, even when the override system marks the component added (WasAdded). So a component a prefab instance added
 * |                 | merges with a component of the same class and name the prefab adds later: the instance's overrides apply over the prefab's
 * |                 | values. And an inherited component deleted and re-added with the same class gets the deleted component's name
 * |                 | (KEB_ComponentNamesAreClassAndIndex), so after a reload it inherits the prefab component's values again, although in the
 * |                 | session that re-added it it started from its class defaults.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FindArchetypeFromRequiredInfoImpl (the object of the same class and name under the outer's archetype); its inputs are class,
 * |                 | outer, name and flags only.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | A record's components are keyed by name; a component resolves over the inherited component of its name whose class is its own
 * |                 | class or a subclass, which loading makes its archetype (ComposeEntityRecordLevel, EntityMetaDataComposeEntityRecordLevel.cpp);
 * |                 | the writer saves a component over the same counterpart (BuildEntityRecord); a whole entity record resolves over a same-name
 * |                 | base of the entity's class or a subclass found at read time (ComposeRecord, EntityMetaDataCompose.cpp,
 * |                 | HierarchyLoadingRules::CanInheritedEntityBeArchetype).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | A prefab P and an instance I of P placed in a map M: I adds a component of class X (named X_0) and overrides CastShadow on it,
 * |                 | save M; P adds a component of class X (also X_0) with TranslucencySortPriority 5, save only P; restart, load M: I has one X_0,
 * |                 | with I's CastShadow and P's TranslucencySortPriority 5 (P's X_0 is the archetype of I's X_0).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | KnownEngineBehavior.ArchetypeByClassAndName; the "loading ..." checks in SameNameComponentMerges and SameNameChildEntityMerges.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | StructureRecord.SameNameComponentMerges, StructureRecord.SameNameChildEntityMerges, StructureRecord.ComponentReplacement,
 * |                 | Parity.LoadingRuleCoverage.SameNameChildGainedByThePrefab.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Loading honors WasAdded, or pairs on something other than the name: the name pairing in ComposeEntityRecordLevel, ComposeRecord
 * |                 | and the writer must follow the new rule; SameName*Merges and ComponentReplacement flip.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ComponentNamesAreClassAndIndex]
 * | New components are named class + index; new entities get a universally unique name.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A component created by the SceneGraph API is named after its class and the first free index (X_0 for a class X), so a prefab
 * |                 | instance and its prefab adding the same class independently pick the same name, and a component deleted and re-added gets the
 * |                 | deleted one's name. Entities get a unique suffix, so two entities never collide in editor-made content. This naming turns
 * |                 | KEB_ArchetypeByClassAndName into a merge for components in practice; for child entities the merge needs content authored
 * |                 | outside the editor. The name is the class's short name: two classes of the same short name in different packages (a Verse
 * |                 | class of each of two Verse packages, or the mesh classes of two mesh assets of the same folder path in two plugins) give the
 * |                 | same name, so two components of different classes share a name on two levels (RecordLoadingRules::EComponentClassConflict;
 * |                 | measured: Parity.ComponentClassConflict).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | UE::SceneGraphAPI::ConstructComponent passes NAME_None to NewObject, while ConstructEntity uses
 * |                 | MakeUniversallyUniqueObjectName.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Nothing specific; the name-keyed fold of KEB_ArchetypeByClassAndName gives the loaded result with either naming.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | On a prefab instance placed in a map, delete its mesh component and add a mesh component of the same class: the new component
 * |                 | gets the deleted one's name (the class's first free index is free again).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | KnownEngineBehavior.ComponentNamesAreClassAndIndex.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | As KEB_ArchetypeByClassAndName; Parity.ComponentClassConflict (components of two classes of the same short name).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Components get unique names too: no metadata change. ComponentReplacement's same-class case then loads the re-added component
 * |                 | with its class defaults rather than the prefab's values, and SameNameComponentMerges needs forced names, as
 * |                 | SameNameChildEntityMerges already does.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ComponentCreatesTransformOnInitialization]
 * | Some components create a transform_component on their entity when it initializes. Not mirrored by the metadata yet: a known gap.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design, not mirrored yet (a known gap).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A mesh, decal, light, particle system, physics, render settings volume, rigid body, sound, text display or keyframed movement
 * |                 | component, a camera (editor builds only), movement, time of day modifier, modular vehicle or grid sample grass component, or a
 * |                 | subclass of one (the classes found when this was written; the list is not complete: other plugins' components do it too),
 * |                 | gets a transform_component on its entity when the entity initializes, unless the entity has a
 * |                 | component of that key type. The component is new (class defaults), named transform_component_0 (the first free index,
 * |                 | KEB_ComponentNamesAreClassAndIndex) and appended to the components array. Loading initializes every entity of a world, so an
 * |                 | instance whose prefab gained a mesh after the instance was saved, or a template-only child of an instance whose template child
 * |                 | has a mesh and no transform, loads with a transform_component no record holds. A prefab's default object and its template
 * |                 | entities are not initialized (except while the prefab is open in the prefab editor).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | A prefab P whose template has a mesh and no transform_component, and an instance I of P placed in a map M: I loads with P's mesh
 * |                 | and with transform_component_0, at its class defaults.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | The OnInitializedInternal of those components: UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component> or
 * |                 | entity::GetOrCreateComponentByType (creates one only when no component of the key type exists). No class flag or metadata says
 * |                 | which classes do it. A project's own plugins do it too.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Not mirrored. The composed record holds only the components the levels saved: in the cases above it has no
 * |                 | transform_component while the loaded entity has transform_component_0. @todo_sg_metadata in Compose::Private::ComposeRecord.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | A prefab P of a plain entity without components and an instance I of P placed in a map M, save M; give P a mesh and save only
 * |                 | P; load M: I has the mesh and transform_component_0.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | None (Parity.EntityWithoutOverrideSet has no case where a prefab gains a mesh).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | When mirrored: add the transform_component to the composed record of a world entity and to what a template-only child reads,
 * |                 | with a canary listing the classes and parity tests for both cases.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_OneComponentPerKeyTypeAfterLoad]
 * | After load, one component per key type is kept: the instance's over the template's.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | When an entity ends up with two components of one key type (a prefab instance added one, its prefab later added another under
 * |                 | another name), the post-load dedup removes one, keeping the later in the components array; template components come first, so
 * |                 | the instance's is kept. The dedup also runs when a prefab compile reinstances placed entities. The removal is not recorded in
 * |                 | the override data, so every load dedups again.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Entity::Initialize (RemoveComponentByPredicate on component::GetComponentKeyType: removes a component while another of its key
 * |                 | type remains, so the later in the array is kept; key types compared as classes). Only live entities are initialized: a prefab's
 * |                 | default object keeps both duplicates (the prefab editor initializes it while the prefab is open). The components array on load
 * |                 | is the archetype's, minus this level's removals, with this level's additions appended (FArrayProperty::SerializeItem), so a
 * |                 | derived level that removes the surviving duplicate gets the other one back.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Compose keeps the components array order (FEntityMetaDataComposedRecord::ComponentOrder) and, on a prefab level, the
 * |                 | duplicates its default object keeps (FEntityMetaDataComposedRecord::ShadowedComponents), which the derived levels compose
 * |                 | over; the composed record keeps one component per key type, the later in the array (ComposeEntityRecordLevel,
 * |                 | EntityMetaDataComposeEntityRecordLevel.cpp). The writer records as removed only what the override system recorded, not a
 * |                 | duplicate the initialization dropped (BuildEntityRecord).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | In the gym map, Case09, an instance of the prefab Prefab_Base, added a cube mesh; give Prefab_Base's root a cylinder mesh and
 * |                 | save only the prefab: Case09 keeps its cube (the instance's mesh comes later in the array), an untouched instance of
 * |                 | Prefab_Base gets the cylinder (nothing to dedup).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | The "live mesh class" checks of InstanceAddWinsOverPrefabAdd; ManualOnly.EntityMetaData.Probe.ComponentDedup (three steps in
 * |                 | one session, reset between them): Step2 and Step3 assert the instance's leaf keeps only its own mesh after the prefab compile
 * |                 | and after a fresh load (CheckInstanceAddWins, EntityMetaDataEngineBugProbesTest.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | StructureRecord.InstanceAddWinsOverPrefabAdd; Parity.ComponentStructure (five steps, a session reset between them): I_Keep
 * |                 | (inherited duplicates, the later kept), I_Del and P2 (the survivor removed by an instance and by a derived prefab level: the
 * |                 | other duplicate comes back), I_Save (an instance saved after its initialization dropped a duplicate: nothing removed).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The rule relaxed or the other one kept: change the dedup pass in the fold to match; InstanceAddWinsOverPrefabAdd flips.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_InheritedChildNeedsTemplateChild]
 * | A child entity inherited from a template exists only while its template child does.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | When a prefab renames, moves or deletes a child after a map was saved, loading the map does not create the instance's copy of
 * |                 | that child, and whatever the map holds for it (an override, or nothing) is gone; a child the instance added itself is always
 * |                 | created. Probe.EngineBugs cases: an instance's override lost after the prefab renames the child (B), moves it under another
 * |                 | child (C) or deletes it (D); an untouched child the prefab deleted, next to a child the instance added, which is kept (W).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Measured, not located in code (loading only creates a template-instanced child whose saved archetype still resolves); see
 * |                 | ManualOnly.EntityMetaData.Probe.EngineBugs.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | ComposeDirtyEntities flags with EIssue::TemplateChildMissing a child record whose template child is gone and whose own record
 * |                 | does not say it was created at its level (FEntityMetaDataSavedRecord::bCreatedAtThisLevel); GetResolvedChildren skips the
 * |                 | flagged child and IsEntityUsable rejects it (FlagTreeIssues / ExistsWhenLoaded, EntityMetaDataCompose.cpp). When a fact that
 * |                 | could keep the child is unreadable (the child's or the parent's record MetaDataUnreadable, or unreadable metadata on a prefab
 * |                 | level nearer than the one naming the child), the child is kept with EIssue::BaseUnavailable instead.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | (B): a prefab BasePrefab whose template has a child entity entityX, save; in a map, an instance of BasePrefab overrides
 * |                 | CastShadow on its entityX, save the map; rename entityX to entityX_Renamed in BasePrefab, save; restart, open the map: the
 * |                 | instance has entityX_Renamed with the prefab's CastShadow (the override was saved for entityX) and no entityX. C instead moves
 * |                 | entityX under BasePrefab's other child entityY; D deletes entityX; W: the instance adds its own child entityW, and BasePrefab
 * |                 | deletes entityY.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.EngineBugs Check step (Author, Edit, Check in one session, reset between them).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | StructureRecord.TemplateChildMissing (one session, against the measured load); the unreadable cases:
 * |                 | Parity.CommitOnSave.SavedWithoutMetaData, Parity.CommitOnSave.AddedChildRecordUnreadable, Parity.ParentChain.UnknownBase.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Renames or moves followed (e.g. through redirectors or GUID identity): pair template children the same way in ExistsWhenLoaded
 * |                 | and in the template lookup, so the child and its overrides survive as on load; TemplateChildMissing and the B/C expectations
 * |                 | flip. Pairing on the unique part of the name (ParseUniversallyUniqueObjectName) survives a rename but not a move, which needs a
 * |                 | template lookup by that identity rather than by the chain of names; neither may land before loading pairs the same way, or the
 * |                 | metadata keeps a child loading drops.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ChildRemovalLostOnBaseRename]
 * | A derived prefab's deletion of a base child is lost when the base renames that child.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner to identify (template child removals matched by name across a rename).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | The deletion is recorded against the child's name, so after the base prefab renames the child, the derived prefab (and each of
 * |                 | its instances) shows the renamed child again. Case A of Probe.EngineBugs.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Measured (removals of template subobjects are matched by name on load); see Probe.EngineBugs.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Removals are names (FEntityMetaDataRecordDecoded::RemovedEntities, and the component map's removed entries) and are applied by
 * |                 | name, so the renamed child is not removed either (GetResolvedChildren, EntityMetaDataResolve.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | A prefab BasePrefab whose template has the child entities entityX and entityY, save; a prefab DerivedPrefab derives from
 * |                 | BasePrefab and deletes entityX, save; place an instance of DerivedPrefab in a map, save; rename entityX to entityX_Renamed in
 * |                 | BasePrefab, save; restart, open DerivedPrefab: entityX_Renamed is present, on DerivedPrefab and on the map's instance (the
 * |                 | deletion names entityX, which is gone).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.EngineBugs Check step.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Probe.EngineBugs (A cases).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | A removal survives the rename: record or resolve removals by the identity loading uses.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_MeshAssetChangeNeedsClassRegeneration]
 * | A placed mesh does not follow a change to its mesh asset until Verse generates its class again.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Verse generates a mesh_component class per mesh asset, with the asset's slot materials as the slot fields' defaults, at editor
 * |                 | start and with every Verse build (Build Verse Code); after the asset's slot material is changed and saved, a placed mesh draws
 * |                 | the old material until the next Verse build in the session or the next start.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Verse asset reflection makes one field per slot, defaulting to the slot's material, from the asset registry's data of the asset
 * |                 | (VerseMeshReflection.cpp, MeshInstancedReflection::GetVersePropertiesFromObjectProperties, WITH_VERSE_COMPILER); every Verse
 * |                 | build in the editor makes the asset manifests again (FSolarisModule::CreateProjectSource, ShouldReuseAssetManifest false
 * |                 | WITH_EDITOR). Measured by Probe.AssetSaveRegeneration: in the session, saving the asset alone changes nothing, and a Verse
 * |                 | build after it makes the placed mesh and the metadata draw the new material; after a restart both draw it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Matches: a slot no level overrides resolves to its class defaults' wrapper value, which follows the asset once the class is
 * |                 | generated again, as the live component's wrapper does (ComposeEntityRecordLevel, EntityMetaDataComposeEntityRecordLevel.cpp;
 * |                 | BuildMaterialInstances, MeshComponentMetaDataMaterials.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Change a mesh asset's slot 0 material and save it: the placed mesh draws the old material until Verse is built or the editor
 * |                 | restarts.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.AssetSaveRegeneration (Author, Place, Check in one session, reset between them; Place builds Verse after the asset is
 * |                 | saved).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | PrefabLevel.AssetDefaultsPropagate (the slot draws what the live component's wrapper names).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Placed meshes follow a saved asset at once: live and metadata agree in the session as well; nothing to change.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_VerseColorReachesMIDOpaque]
 * | Verse color parameters reach the material instance with alpha 1, unless the color's content keeps the material's alpha (VerseMaterialReflection:
 * | content uploaded at 44.00 or later, Verse.Material.PreserveColorAlpha), which the metadata reader decides through the same engine function
 * | (verse::MaterialReflection::ConditionallySetColorAlphaFromMaterial).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner of the Verse material reflection conversion table (verse::MaterialReflection).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Every material wrapper whose class has parameters gets a MID, and initializing the MID pushes every parameter; a Verse color
 * |                 | has no alpha, so the MID gets alpha 1 for a color parameter, whatever the material's own value, overridden or not (unless the
 * |                 | color's content keeps the material's alpha, see the entry's first line).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Verse::material constructor and verse::material::InitializeMID; SetMaterialParametersFromProperty.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Matches: the rebuild builds a MID for every slot whose wrapper class has parameters and sets every parameter at the wrapper's
 * |                 | value, overridden or not, converted as the runtime converts it (AddMaterialParameter, MakeSlotMID and BuildMaterialInstances,
 * |                 | MeshComponentMetaDataMaterials.cpp; verse::Colors::ToFLinearColor), so a color gets alpha 1 and a color_alpha its own
 * |                 | alpha.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | A material with a vector parameter whose default alpha is 0, assigned to a mesh slot: the slot's MID has alpha 1 for that
 * |                 | parameter (the Verse color carries no alpha).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | KnownEngineBehavior.VerseColorReachesMIDOpaque. Under -nullrhi, observable only with Verse.Material.InitMIDOnServer and
 * |                 | Verse.Material.SetInternalMaterialParamsOnServer, which the canary turns on: otherwise InitializeMID does nothing when nothing
 * |                 | can render.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | ColorWholeAndMemberOverrides, ColorMemberOverrides (overridden colors); MaterialOverrides (every color parameter of every slot,
 * |                 | alpha included, against the MID the runtime builds for the wrapper: the test material Tan has a color parameter MyColorParam
 * |                 | with alpha 0 that no level overrides, and the parameter is alpha 1 on both sides).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The MID keeps the material's alpha: the rebuild must then set colors the way the runtime does (AddMaterialParameter and
 * |                 | MakeSlotMID, MeshComponentMetaDataMaterials.cpp; MakeSlotMID already calls ConditionallySetColorAlphaFromMaterial).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_NonIdentifierSlotsGetNoField]
 * | Mesh slots whose names are not Verse identifiers get no field.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Verse generates one field per mesh slot, named after the slot, and skips a slot whose name is not a compatible identifier (e.g.
 * |                 | "Generic Black"), so that slot cannot be overridden and always draws the mesh's own material.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | IsCompatibleNameIdentifier, as the Verse mesh reflection calls it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Matches: the record only holds slot fields (UE::SceneGraph::MeshMaterialSlots::IsSlotField), so nothing is recorded for such a
 * |                 | slot and the rebuild draws the mesh's own material.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | A mesh with a slot named "Generic Black": the mesh's generated class has no field for that slot (the space is not allowed in an
 * |                 | identifier).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | KnownEngineBehavior.NonIdentifierSlotsGetNoField.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | StructureRecord.MatchesLiveTree and MaterialOverrides (slot materials against live).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Such slots get a field under a sanitized name: the slot becomes overridable; IsSlotField then selects it and the record follows
 * |                 | unchanged, but check that the slot resolver maps the sanitized field name back to the slot (GetSlotIndex takes the field's
 * |                 | Verse name).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_RenamedOrRetypedPropertyConvertedOnLoad]
 * | A saved property renamed or retyped since the save is dropped or converted per value; loading goes on.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Loading reads a package's values tag by tag. A tag naming a property the class no longer has (renamed with no redirect, or
 * |                 | removed) is skipped silently and the property keeps its archetype value. A tag whose type differs from the property's is
 * |                 | converted by the property where it can be, even lossily, and skipped otherwise:
 * |                 | - int8 -5 into int64: -5, no log. bool true into int32: 1, no log.
 * |                 | - int64 300 into int8: 44 (wraps), LogClass Warning "Potential data loss during conversion".
 * |                 | - float -2.75 into int32: -2 (truncates), the same LogClass Warning.
 * |                 | - int32 2 into bool: true, LogClass Log (not a warning).
 * |                 | - uint8 200 (a byte property with no enum) into int32: -56, no log: the byte is read as a signed int8.
 * |                 | - FName into FString: not converted, no log: the string keeps its archetype value.
 * |                 | - FColor into FLinearColor: not converted, LogClass Warning "struct type mismatch": the color keeps its value.
 * |                 | - An enum value whose name still exists: loaded as saved, no log. One whose name no longer exists: the enum's _MAX, LogEnum
 * |                 | Warning.
 * |                 | A material slot renamed on a mesh asset is the real-world case of a removed property: the generated class's slot field is named
 * |                 | after the slot, and the class is generated again only by the next Verse build or editor start
 * |                 | (KEB_MeshAssetChangeNeedsClassRegeneration). After the restart, a material saved on the slot under its old name is dropped
 * |                 | silently: the renamed slot's field holds its class default wrapper and draws the mesh's own material, while the other slots
 * |                 | keep what was saved on them. Loading logs nothing about it, and the wrapper saved for the old field is not in memory after the
 * |                 | load.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | UStruct::SerializeVersionedTaggedProperties (Class.cpp: tag lookup, then FProperty::ConvertFromType and the skip), called by
 * |                 | UObject::SerializeScriptProperties for every object a package load creates; TProperty_Numeric::ConvertFromType (UnrealType.h:
 * |                 | the cast and the data-loss check; a byte tag is read as int8); FStrProperty (no Name case), FStructProperty (mismatched struct
 * |                 | types), FEnumProperty / UEnum redirects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Matches. A level is read with loading's own tagged serialization into the type generated from the class as it is today
 * |                 | (Record::DecodeStructDelta), so every conversion listed in Behavior, lossy ones included, comes out the same, and a value
 * |                 | loading skips keeps what the parent levels give. Such properties do not make a record stale; only a type that no longer exists
 * |                 | does. Nothing is loaded to read the level.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Save a component with a property set, change that property's name or type in code (no redirect), restart, load: the renamed
 * |                 | property has its default, the retyped one the converted value listed in Behavior or its default. Slots: replace the material of
 * |                 | a placed mesh's slot, save the map; rename that slot on the mesh asset, save the mesh only; restart, open the map: the slot
 * |                 | draws the mesh's own material.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | KnownEngineBehavior.RenamedOrRetypedPropertyConvertedOnLoad (saves one test struct and loads the bytes as a struct of the same
 * |                 | field names and other types, through the same function a package load uses); for the slot rename, Probe.SlotRename (Author,
 * |                 | Place, Check in one session in VersePrototypes, reset between them; see EntityMetaDataEngineBehaviorProbesTest.cpp), whose Check
 * |                 | step fails when the renamed slot keeps the material saved under its old name.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | KnownEngineBehavior.RenamedOrRetypedPropertyConvertedOnLoadParity (the cases above through the generated structs, against the
 * |                 | same load); StaleRecord.TypesAndProperties (a removed and a retyped mesh property on saved gym content: dropped and converted,
 * |                 | not stale); Probe.SlotRename's Check step (the renamed slot draws from metadata what the loaded component draws).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | A conversion added, removed or logging differently: the metadata reader follows on its own, since it reuses the engine's
 * |                 | conversion; the canary still says what changed.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_UndoneExternalChildRemovalKeptOnDisk]
 * | Undoing the deletion of an inherited child, when the owner saves its owned entities in their own packages, does not survive a reload.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner of the external objects override helpers (OverriddenObjectsExternalPackageHelpers.cpp, used by
 * |                 | FEntityExternalObjectsOverrideHelper).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Deleting an inherited child writes a removal placeholder package <owner package>/<child>_removed
 * |                 | (FExternalObjectsOverrideHelper::CreateExternalRemoveObjectPackage). Undoing the deletion brings the child back in the session
 * |                 | and dirties the placeholder package again, but saving leaves the placeholder on disk, still a removal: after a restart the
 * |                 | child is gone again, although the editor showed it before closing.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Measured, not located in code (FExternalObjectsOverrideHelper::RemoveExternalObjectPackage empties a placeholder package so
 * |                 | that saving deletes it, but the undo does not go through it).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Matches loading, not the session: the scan reads the placeholder still on disk as a removal (the fix for an inherited child
 * |                 | deleted under one file per entity), so once the undo is saved the metadata hides the child, as the next load does, while the
 * |                 | session still shows it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | (probe case P): a prefab BasePrefab whose template has the child entities entityX and entityY; in a map, an instance of
 * |                 | BasePrefab that saves its owned entities in their own packages; delete the instance's inherited entityX, save the dirty
 * |                 | packages; undo, save the dirty packages again (the placeholder package is among them and stays on disk); restart, open the map:
 * |                 | the instance has entityY only (the placeholder still removes entityX).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.EngineBugs case P (Author, Edit, Check in one session, reset between them), whose Check step fails when a reload keeps
 * |                 | the restored child.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | StructureRecord.OwnedEntityRemovalInSession (one session: after the deletion and after the undo, the metadata against what
 * |                 | loading shows; the session's tree after the undo is reported only).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The undo deletes or empties the placeholder: nothing to change in the metadata, which reads whatever the placeholder packages
 * |                 | on disk say; flip the expectation of case P and of OwnedEntityRemovalInSession.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_RemovalPlaceholderCountsOnlyWhenExternal]
 * | A removal placeholder counts only while its owner saves its owned entities in their own packages, and then it wins over the child's own package.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not needed: the save that makes the owned entities internal deletes the placeholder package, so no stale file is left.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A deletion saved while the owner saves its owned entities in their own packages writes the <owner package>/<child>_removed
 * |                 | placeholder package, which loading reads through the owner and which then wins over the child's own package. Making the owned
 * |                 | entities internal ("Save Entities As Internal Files") dirties the placeholder package with the map, and the save deletes the
 * |                 | placeholder's file: the owner's own package then records the deletion itself. Undoing the deletion and saving brings the child
 * |                 | back in the owner's own package; making the owned entities external again saves the child and its siblings in their own
 * |                 | packages, with no placeholder left: loading shows the child. The rule itself still holds: a placeholder counts only while its
 * |                 | owner saves its owned entities in their own packages.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | The placeholders are read through the owner's dynamic imports (RF_HasDynamicImports, set with bSaveOwnedEntitiesAsExternalFiles
 * |                 | by UBaseEntity::SetSaveOwnedEntitiesAsExternalFiles). Making the owned entities internal outers the delete placeholder to the
 * |                 | owner's level (FEntityExternalObjectsOverrideHelper::GetEmptyPackageDummyEntityOuter falls back to GetTypedOuter<ULevel>() when
 * |                 | GetLevel() is null), so the map's save lists the placeholder package among the level's external packages and deletes its file;
 * |                 | outered to the transient package, the placeholder would not be saved and its file would stay.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Placeholder removals count only while the entity's store record has bHasExternalChildren
 * |                 | (FEntityMetaDataStore::FindRemovalPlaceholderPaths); they then replace the removals of the entity's own record, which
 * |                 | FEntityMetaDataStore::FindOwnRemovedEntities ignores, and they drop a child the entity saved in the child's own package
 * |                 | (UE::EntityMetaData::Read::GetResolvedChildren). An entity that starts saving its owned entities in their own packages makes
 * |                 | the world metadata read the packages already in its folder (UEntityWorldMetaData::UpdateStoreFromSavedPackage,
 * |                 | UE::EntityMetaData::UpdateStoreFromOwnedEntityPackages): packages already in the folder are not among the ones the save writes.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | (probe cases Q, V, U): as KEB_UndoneExternalChildRemovalKeptOnDisk's, but after the deletion is saved (the save writes
 * |                 | entityX_removed), make the owned entities internal outside any transaction (as the entity's context menu does) and save: Q,
 * |                 | the save deletes entityX_removed, the instance has entityY only after a restart. Then undo the deletion, make the owned
 * |                 | entities internal again (KEB_UndoAfterInternalizeLeavesOwnerUnsavable) and save: V, entityX is back in the instance's own
 * |                 | package, the instance has entityX and entityY after a restart. Then make the owned entities external again and save: U, the
 * |                 | save writes the packages of entityX and entityY only, the instance has entityX and entityY after a restart, as the session.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.EngineBugs cases O, Q, V and U (a session reset between the steps), whose Check step fails when a reload differs: O
 * |                 | fails when the placeholder stops counting while its owner is external, U when a stale placeholder is left and counts again.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | StructureRecord.StalePlaceholderInSession (one session: after each save, applied from the saved objects and read again from
 * |                 | disk, against the live tree or the load the probe measured; after the last save, against a fresh scan of the map).
 * |                 | Parity.CommitOnSave.ExternalizeReadsOwnerFolder for the read of the owner's folder.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | A placeholder read whatever the owner does: drop the bHasExternalChildren condition in
 * |                 | FEntityMetaDataStore::FindRemovalPlaceholderPaths (and decide then whether FindOwnRemovedEntities still ignores the own
 * |                 | removals). A placeholder left on disk again when the owned entities become internal: restore the expectation of case U
 * |                 | (entityY only).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_UndoAfterInternalizeLeavesOwnerUnsavable]
 * | Undoing a deletion saved before the owned entities were made internal leaves the owner unsavable.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner of the entities saved as external files (bSaveOwnedEntitiesAsExternalFiles / RF_HasDynamicImports).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | The deletion's transaction recorded bSaveOwnedEntitiesAsExternalFiles true. Making the owned entities internal outside any
 * |                 | transaction (as the context menu does) clears the property together with RF_HasDynamicImports; undoing the deletion then
 * |                 | restores the property but not the flag, verse::entity::PreSave's consistency ensure fires ("inconsistent RF_HasDynamicImports
 * |                 | (False) and bSaveOwnedEntitiesAsExternalFiles (True)") and the map fails to save.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Entity.cpp verse::entity::PreSave (the ensure), UBaseEntity::SetSaveOwnedEntitiesAsExternalFiles (the property and the flag set
 * |                 | together), UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles (called outside a transaction).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Nothing; the map does not save. The tests make the owned entities internal again before saving.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | (probe case V without its fix-up): see KEB_RemovalPlaceholderCountsOnlyWhenExternal; after the undo the instance reports owned
 * |                 | entities external 1, dynamic imports 0, and Save All fails on the map.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | MakeInternalAfterUndo in EntityMetaDataEngineBugProbesTest.cpp (Probe.EngineBugs cases V and U, and
 * |                 | StructureRecord.StalePlaceholderInSession; both are manual tests, ManualOnly.EntityMetaData).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | None (nothing is saved in the inconsistent state).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The undo restores both, or neither: drop the fix-up in MakeInternalAfterUndo.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ReinstancingPairsComponentsByNameOnly]
 * | A derived prefab's component is paired with a base prefab's component of another class by name alone when the base is compiled.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owners of the Blueprint reinstancer (KismetReinstanceUtilities.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Compiling a prefab reinstances the prefabs derived from it. The reinstancer pairs each subobject of the old class default
 * |                 | object with the same-named subobject of the new one, whatever its class, and copies the old subobject's values onto the new one
 * |                 | by property name. So when the base prefab adds a component under a name a derived prefab's own component (of another class)
 * |                 | already has, the derived prefab's component is replaced by the base's, keeping the values of the properties both classes have.
 * |                 | A prefab instance with the same data keeps its own component instead, renamed out of the way (FObjectInstancingGraph,
 * |                 | CoreNative.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | KismetReinstanceUtilities.cpp PreCreateSubObjectsForReinstantiation_Inner (the new subobject looked up by name only),
 * |                 | UnrealEngine.cpp UEngine::CopyPropertiesForUnrelatedObjects (values copied by name).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | On a prefab level (FEntityMetaDataStore::HoldsPrefabLevels), a component of another class than the inherited component of its
 * |                 | name is read over the inherited one with the inherited class's types (ComposeEntityRecordLevel,
 * |                 | EntityMetaDataComposeEntityRecordLevel.cpp), as for a component whose inherited class changed since the level was saved; on an
 * |                 | instance it is renamed out of the way.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | With the combination matrix's prefab P (derived from the truck prefab) and prefab Q (whose root's only child is an instance of
 * |                 | P): in the case Nest_Q_ComponentAddNameTakenLater_LateByMesh, Q adds to that child a Valet_BasicTruck_Monster_Proto mesh named
 * |                 | ComboTakenLater with sort 6; P later adds a Bump_StaticMesh mesh under that name with sort 9 and is saved: Q has one mesh, of
 * |                 | P's class (P's component replaced Q's), with Q's sort 6 (copied by property name). In Nest_Q_ComponentAddNameTakenLater_Late P
 * |                 | adds its rotate_self component, which shares no recorded property with the mesh: Q's mesh is gone. The instance cases (Flat_I,
 * |                 | Nest_I) keep the instance's mesh, renamed ComboTakenLater_0.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | The same cases' loading-vs-oracle check (ExpectCombo), which fails the day the reinstancer pairs by class too.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | The combination matrix's ComponentAddNameTakenLater and LateReclassMesh groups (metadata vs loading).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Paired by name and class: prefab levels then behave like instances; drop HoldsPrefabLevels and the prefab-level branches of
 * |                 | ComposeEntityRecordLevel, and update the oracle.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_RedirectFromLivePropertyDependsOnSavedOrder]
 * | A property redirect from a name that is still a property applies or not depending on what was saved before it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner of tagged property loading (CoreUObject, UStruct::SerializeVersionedTaggedProperties).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Loading keeps a cursor on the property it expects next (the one after the last property read) and looks a saved name up among
 * |                 | the property redirects only when the name is not that property. So a redirect registered while its old name is still a property
 * |                 | applies or not depending on which other properties were saved. Example, with a class whose properties are A, B, Old, X in this
 * |                 | order and a redirect Old -> X: an object that saved {A, Old} gets the saved Old value in X (after A the cursor is on B, so Old
 * |                 | is looked up); one that saved {B, Old} gets it in Old (after B the cursor is on Old: no lookup).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Class.cpp UStruct::SerializeVersionedTaggedProperties (the cursor, then the lookup only for a tag that is not the expected
 * |                 | property), Property.cpp FProperty::FindRedirectedPropertyName.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | A class's property redirects are mirrored onto its generated structs (MakeMirroredRedirects,
 * |                 | EntityMetaDataGeneratedStructs.cpp), so the engine's loop applies them with the same cursor rule over the type's fields, which
 * |                 | hold only the recorded properties in the class's order: the result can differ from loading for such a redirect (in the example,
 * |                 | with A and B not recorded, the value stays in Old in both cases). Exact for every redirect whose old name is no longer a
 * |                 | property, which loading always looks up.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | KnownEngineBehavior.RedirectFromLivePropertyDependsOnSavedOrder (the example above, on a struct).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | KnownEngineBehavior.RedirectFromLivePropertyDependsOnSavedOrder pins the engine's rule; Parity.PropertyRedirectSources fails
 * |                 | when a redirect's old name is still a saved property of a recorded class (none is registered).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.PropertyRedirects (also a property and an old name redirected to it both saved, in either order: no own-name preference,
 * |                 | the later tag in the class's property order wins, UStruct::SerializeVersionedTaggedProperties, and the record keeps that
 * |                 | order).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Every saved name looked up, or a live property never redirected: with every name looked up, the generated types follow on their
 * |                 | own; PropertyRedirectSources can then go.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_MissingClassObjectDroppedOnLoad]
 * | A component or child entity whose class no longer exists is dropped on load; the entity loads as usual.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | When a component's class is gone (a deleted Verse class, a native class whose module is gone), its import fails and the
 * |                 | entity's initialization removes the invalid component; a child entity of a gone class is not created, nor anything inside it.
 * |                 | Inherited or own alike: a prefab's component of a deleted class is gone from its instances too. The entity itself loads and is
 * |                 | usable; only the linker logs the failed imports.
 * |                 | Edge case: with instance data object placeholders on (IDO.Enable, IDO.Placeholder.Enable) and their feature replacing missing
 * |                 | type imports (IDO.Placeholder.Feature.ReplaceMissingTypeImportsOnLoad, on by default), the import of a non-native class gets a
 * |                 | placeholder class instead: the component is kept under its name with a placeholder class of the same name, and the child entity
 * |                 | is created with a placeholder class (measured: Parity.VerseClassDeleted, mode deleted-ido).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | LinkerLoad.cpp (the failed class import; FLinkerLoad::TryCreatePlaceholderClassImport for the placeholder class),
 * |                 | entity::Initialize (removes invalid components).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | A component whose class is not in memory and whose package is not on disk, or whose class was replaced by a newer version, is
 * |                 | left out without flagging the record (ComposeEntityRecordLevel, EntityMetaDataComposeEntityRecordLevel.cpp); a class whose
 * |                 | package is on disk but not loaded flags the record stale (the metadata cannot tell what loading it gives). A child entity of a
 * |                 | gone class is flagged ClassMissing and not listed. With placeholders (RecordLoadingRules::IsMissingClassReplacedByPlaceholder,
 * |                 | one rule for both): the component is kept unresolved (FEntityMetaDataUncomposedComponent::bPlaceholderClass), its readers
 * |                 | return Unavailable with PlaceholderClass, never a value; the child entity is flagged PlaceholderClass.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.VerseClassDeleted (a Verse component class and entity class written, used by a prefab, an instance and a plain entity,
 * |                 | then the Verse file deleted, Verse built and the map loaded after a session reset; mode deleted-ido with placeholders on).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.VerseClassDeleted's loading checks (both entities load, without the deleted classes' components and children; in mode
 * |                 | deleted-ido, with them, of placeholder classes).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.VerseClassDeleted (with its pinned check, modes deleted, deleted-ido); StaleRecord.TypesAndProperties (a
 * |                 | class redirected to a missing one).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The entity rejected, or the component kept without placeholders: follow it in ComposeEntityRecordLevel. Placeholders no
 * |                 | longer given to a component: drop the placeholder branch of ComposeEntityRecordLevel.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ExternalChildRemovalLostOnPrefabRename]
 * | A removal under children saved in their own packages is lost when the prefab is renamed or moved.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owners of the external objects overrides (FExternalObjectsOverrideHelper,
 * |                 | OverriddenObjectsExternalPackageHelpers.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | An instance whose children are saved in their own packages removes an inherited child; the removal is the `<child>_removed`
 * |                 | placeholder, whose OverrideRemoved tag names the child's archetype as a path under the prefab's class default object (e.g.
 * |                 | /Game/P.Default__P_C:Target_... for a prefab P with a child Target_...). Once the prefab asset is renamed or moved (redirector
 * |                 | left), loading resolves that path with FSoftObjectPtr::Get, which follows no redirector, finds nothing and drops the removal:
 * |                 | the child is back. With the children inline the removal is a hard reference through the import table, which follows the
 * |                 | redirector, and holds. Edits of the child survive in both layouts.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | OverriddenObjectsExternalPackageHelpers.cpp (GetOverridesFromExternalObjects: AssetObject = FSoftObjectPtr(removed path).Get();
 * |                 | ApplyTo matches Object->GetArchetype() against it).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | A placeholder removes the inherited child whose archetype path (built from the class metadata's current class path,
 * |                 | TreeLoadingRules::GetInheritedChildArchetypePath) equals the placeholder's tag; an owner saving its owned entities in their own
 * |                 | packages takes no removal from its record.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.ChildStructure (Author / Mutate / Check, VersePrototypes): CS_P_Ext_Remove (an instance of a prefab that is then
 * |                 | renamed) and CS_Q_Ext_Remove (an instance of a prefab that is then moved), each with external children and an inherited child
 * |                 | removed: the removed child is back after the rename or move.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.ChildStructure's pinned loading results (ExpectedLoading).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.ChildStructure (agrees with loading in both layouts).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The removal follows the redirector: match placeholders through the redirect, as the class metadata follows it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_InheritedTemplateEntityDelaysExternalOverrides]
 * | The removal placeholders of an entity a derived prefab inherited are not applied when the prefab loads.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug (mirrored).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owners of the SceneGraph entity (Entity.cpp). Possible fix: a template never delays its external overrides
 * |                 | (FEntityExternalObjectsOverrideHelper::ShouldDelayOverridesLoadForEntity), or the linker applies the saved RF_HasDynamicImports
 * |                 | to an object it reuses.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A derived prefab Leaf inherits from its parent prefab Top an entity M (an instance of another prefab that Top placed, or a
 * |                 | plain entity), saves M's owned entities in their own packages and removes M's child Child: the save writes the
 * |                 | `<child>_removed` placeholder, outered to M, whose OverrideRemoved tag names Child under Top's class default object
 * |                 | (/Game/Top.Default__Top_C:M.Child; through a middle prefab, the immediate parent's). Loading Leaf keeps Child, in Leaf's class
 * |                 | default object and in Leaf's instances. M already exists when its export is read (instanced from Top's M when Leaf's class
 * |                 | default object is built), so the linker reuses M without the RF_HasDynamicImports flag the export saved;
 * |                 | FEntityExternalObjectsOverrideHelper::ShouldDelayOverridesLoadForEntity then delays M's external overrides (and its own ensure,
 * |                 | that a template never delays, fails), the OwnedEntities external overrides handler (GetExternalOverrides) skips
 * |                 | LoadExternalEntities, and the delayed path (entity::PostLoad, entity::PostLoadSubobjects) applies nothing to a template. A
 * |                 | child of an entity Leaf placed itself is removed (that entity's export creates it, with the flag), and so is a child of Leaf's
 * |                 | root. Seen only when Leaf is saved without a compile first: a compile before the save drops the inherited entity's
 * |                 | externalization (the removal is then saved inline and applies).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FLinkerLoad::CreateExport (an existing object is reused without the export's saved flags); Entity.cpp:
 * |                 | FEntityExternalObjectsOverrideHelper::ShouldDelayOverridesLoadForEntity, the OwnedEntities external overrides handler's
 * |                 | GetExternalOverrides (LoadExternalEntities skipped when delayed), entity::PostLoad and entity::PostLoadSubobjects (the delayed
 * |                 | load, for objects that are not templates only).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Mirrored by TreeLoadingRules::IsRemovalPlaceholderAppliedByLoading (EntityMetaDataTreeLoadingRules.h), called by
 * |                 | DoesRemovalPlaceholderRemoveChild and IsRemovedByRemovalPlaceholder. The archetype path is computed as the save writes it
 * |                 | (TreeLoadingRules::GetInheritedChildArchetypePath, parent prefab step), so the rule alone keeps the child.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Probe.InheritedNestedRemoval (Author / Place / Check, VersePrototypes): cases AN (M inherited from Top), CN (as AN, through a
 * |                 | middle prefab) and EN (as AN, for a plain entity Top placed) keep Child; BN (M placed by Leaf itself) removes Child.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.InheritedNestedRemoval's pinned loading results for AN, CN and EN, and its check that loading's discovery still finds the
 * |                 | placeholder naming the kept child's archetype.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Probe.InheritedNestedRemoval: its Author step (single session: each saved tag equals the computed path, and the children read
 * |                 | from the prefab's metadata equal loading's), then metadata against loading in a fresh session, prefab and instances.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Loading applies the placeholder: delete the rule (TreeLoadingRules::IsRemovalPlaceholderAppliedByLoading); the computed path
 * |                 | already names the child loading then removes.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_RenamedPrefabLoadsThroughRedirector]
 * | An instance of a prefab renamed or moved loads through the redirector left under the old name.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | The instance's class import names the old package and class; the old package holds only redirectors, and loading resolves the
 * |                 | import to the class at its new path. The instance, the instance's values and its inline removals load as before.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | LinkerLoad.cpp (an import found as a UObjectRedirector resolves to its DestinationObject).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | UEntityClassMetaData::FindOrLoad follows a class package holding no class default object but a redirector of the class's name
 * |                 | to the redirector's DestinationObject (the redirector's asset registry tag, read from the package header:
 * |                 | UE::EntityMetaData::ReadRedirectorDestination). Without it, every instance of a renamed or moved prefab would be dropped
 * |                 | (ClassMissing).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.ChildStructure: the CS_P_* instances (of a prefab that is then renamed) and the CS_Q_* instances (of a prefab that is
 * |                 | then moved) all load (through the redirector).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.ChildStructure's loading checks (the instances load).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.ChildStructure (the P and Q instances are listed with the children loading gives).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Redirectors no longer followed for classes: ClassMissing for such instances again.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * The next five entries are about subobjects of a component held in its fields (Verse class-typed fields, dynamic subobject instancing), at any
 * depth, and arrays of them. Their canary is Parity.NestedSubObjects (Write, Author, Mutate, Rename, then Check without and with property redirects;
 * a session reset between steps), which pins what loading gives every instance ("Loading (pinned)", ExpectedLoading) and compares the metadata with
 * it. Test types: VerseContent/Content/EntityMetaDataTests/entity_metadata_nested_types.verse.
 * Names used: a holder H is a component whose fields Detail (a subobject, with a subobject Noise) and Details (an array of subobjects) hold the test
 * subobjects; the test prefabs P (adds H), P2 (derived from P), PC, PZ, PN and PW each add a holder; a case NSO_<group>_<edit> is an instance, placed
 * in the map, of its group's prefab (I: P; P2: P2; C: PC; Z: PZ; N: PN; W: PW), making the edit its last part names (D2 / D3: a value at depth 2 / 3;
 * ElemEdit / ElemD3: a value of an array element; Add / Remove: an element added / removed; New: Detail replaced by an object of the instance's own;
 * Cls: Detail replaced by an object of another class; Ctrl: no edit).
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_SubObjectArchetypeByName]
 * | A subobject continues the object of its name under its outer's archetype, at any depth and whatever field holds it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Values set on a subobject at depth 2 or 3 of an instance stay per object, the rest inherited from the prefab's same-named
 * |                 | object; an element of an array of subobjects is followed by name, not index: after the prefab inserts an element at the front,
 * |                 | an instance's edit of "Details_1" stays on "Details_1", now at index 2; an instance's own object takes the prefab's later
 * |                 | same-named object as its archetype, in another field as well.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FindArchetypeFromRequiredInfoImpl (the archetype is the object of the same name under the outer's archetype, of the class or a
 * |                 | subclass), FObjectPropertyBase::InstanceSubobjects, FArrayProperty::InstanceSubobjects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Header entries name each subobject's object name and outer chain (SubObjectNameChain); ConvertPayload pairs each subobject
 * |                 | with the parent level's object of the same outer chain and name (the subobject name chain key: its real outer's counterpart,
 * |                 | not the counterpart of the subobject holding the field; RecordLoadingRules::PairsWithArchetype, shared with components); array
 * |                 | elements are keyed by name ("Field[Name]"), and every element under the component is one (IsElementSubObject).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | NSO_I_D2, NSO_I_D3, NSO_I_ElemEdit, NSO_I_ElemD3, NSO_I_Add (collision), NSO_C_Cls, NSO_I_New; NC_* (flat outers).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.NestedSubObjects "Loading (pinned)".
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.NestedSubObjects, Parity.NestedSubObjectsPairedByName.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Paired by index or by field: key elements and fields as loading does.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_VerseSubObjectArraySavedWhole]
 * | A Verse array of subobjects is saved whole or not at all.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | No Verse property carries ExperimentalOverridableLogic, so an array is never tracked element by element: adding or removing an
 * |                 | element saves the whole list, which replaces the inherited one (an instance does not see its prefab's later insertion); editing
 * |                 | a value inside an element saves no list (the instance sees the prefab's later insertion).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FArrayProperty::SerializeItem (only arrays with CPF_ExperimentalOverridableLogic take the set-like path).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | The element list (TArray<FName> under the array's name) is Replace when the override system recorded an operation on the array
 * |                 | other than SubObjectsShadowing (RecordLoadingRules::IsElementListSavedWhole), otherwise the parent level's list applies.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | NSO_I_Add, NSO_I_Remove, NSO_P2_Ctrl / NSO_P2_Elem (P2 removed an element), NSO_I_ElemEdit.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.NestedSubObjects "Loading (pinned)".
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.NestedSubObjects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Verse arrays tracked per element: lists become per-element deltas (Add / Remove by name).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_UnreferencedSubObjectValuesDropped]
 * | Values saved for a subobject a field no longer references are dropped.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | An instance's edit of Detail.Scale is lost once its prefab replaces Detail with an object of another name (the instance's
 * |                 | object is orphaned). A component saved whole (a Replace root) saves only the values of a subobject
 * |                 | instancing gives, not the reference (an instanced subobject equals its template by class and name); after a field rename, with
 * |                 | or without a property
 * |                 | redirect, those values are lost, as are an instance's values on objects it did not reference itself; an instance that saved its
 * |                 | array whole keeps its old-named elements, which take the prefab's orphaned old-named objects as templates.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FObjectPropertyBase::StaticIdentical, FObjectPropertyBase::InstanceSubobjects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | A values-only header entry carries bValuesOnly and the object (outer chain and name) it was saved for; the read drops its
 * |                 | values when the level resolves to another object at that path (another name, or the same name under another outer), or when
 * |                 | the class of the object they were saved for no longer exists, which
 * |                 | loading cannot create either (RecordLoadingRules::IsReferenceInstancedFromArchetype, RecordLoadingRules::KeepsValuesSavedFor).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | NSO_C_D2; NSO_N_* (rename Part -> One, Parts -> Items, Check none and redirect).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.NestedSubObjects "Loading (pinned)".
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.NestedSubObjects; Parity.SubObjectClassRename.NoClassRedirect (the class renamed with no redirect).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Orphaned values re-targeted: keep the values on the field's current object.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_UnlistedElementNotInstanced]
 * | An element a level's array does not list is not an object of that level.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | P2 saved its list whole before P inserted "entity_metadata_nested_detail_0"; an instance of P2 that added its own
 * |                 | "entity_metadata_nested_detail_0" gets the class defaults as archetype, not P's element of that name, which P2 never instances.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FArrayProperty::InstanceSubobjects (only referenced elements are instanced).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | An inherited element entry the level's list no longer holds, and that the level did not write, is left out of the resolved
 * |                 | header (RecordLoadingRules::IsElementInstanced); an element the level wrote stays, as the template of the element of its name
 * |                 | for the derived levels.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | NSO_P2_Add.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.NestedSubObjects "Loading (pinned)".
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.NestedSubObjects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Unreferenced elements instanced: keep them as templates.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_SameNameSubObjectsShareOneObject]
 * | Two fields referencing subobjects of one name hold one object.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner of dynamic subobject instancing (CoreUObject, FObjectInstancingGraph, CoreNative.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | An instance of P (case NSO_I_New) replaced Detail with its own "entity_metadata_nested_detail_0"; P later inserted an element
 * |                 | named "entity_metadata_nested_detail_0" in Details. On load the instance's array element is the instance's Detail object (one
 * |                 | object of that name under the holder), with the instance's values; P's element is that object's archetype. The outcome is the
 * |                 | same whichever of the instance's object and its holder the package exports first.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | The instance's object takes the prefab's element of its name as archetype (FindArchetypeFromRequiredInfoImpl), so it counts as
 * |                 | a default subobject (UObjectBaseUtility::IsDefaultSubobject: its archetype is not its class default object); the holder's
 * |                 | PostLoadSubobjects adds every default subobject to the instancing graph under its archetype (UObject::PostLoadSubobjects,
 * |                 | FObjectInstancingGraph::AddNewInstance), and instancing the array element (FArrayProperty::InstanceSubobjects;
 * |                 | FObjectInstancingGraph::InstancePropertyValue) finds the instance's object there first
 * |                 | (FObjectInstancingGraph::GetInstancedSubobject). The branch that meets an existing object by name and depends on whether it was
 * |                 | already post-loaded (FObjectInstancingGraph::GetInstancedSubobject: reused as is when post-loaded and of the element's class,
 * |                 | else renamed out of the way and a fresh copy instanced; post-load runs in export order, exports sorted by full name, class name
 * |                 | first, FObjectExportSortHelper::SortExports) is not reached here: a diagnostic log in it never fired for these objects. Only a
 * |                 | same-named object the element does not pair with (another class) reaches it, which names built from classes
 * |                 | (MakeUniqueObjectName) never give.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | The paths naming one object take the value of the path the level holds it at (RecordLoadingRules::ChooseObjectValuePath) when
 * |                 | the inherited object pairs with the level's (RecordLoadingRules::IsOneObjectOnLoad); an unpaired one leaves the component
 * |                 | unresolved.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | NSO_I_New (the object exported before its holder), NSO_Z_New (an entity_metadata_nested_zdetail, whose class name sorts after
 * |                 | the holder's: exported after it).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.NestedSubObjects "Loading (pinned)" and the two export-order checks.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.NestedSubObjects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The element instanced as an object of its own: drop the sharing.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_LevelInstanceExternalChildrenNotLoaded]
 * | (removed) Children an entity saves in their own packages were not loaded inside a level instance.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Removed: not an engine behavior. The entry came from a local change that disabled entity::InjectDynamicImportsFor (an entity's
 * |                 | external children as dynamic imports of its package); with the depot's InjectDynamicImportsFor, each level instance copy of the
 * |                 | entity loads the child the entity added and not the one it removed, as the map opened on its own does (measured: the copies
 * |                 | hold only OwnChild, the child the entity added; with the call disabled again, they hold no child).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Unchanged; the world scan reads only the world package and the entity packages under it (ScanWorldPackageMetaData): entities of
 * |                 | level instances are not in the store at all; Tests::Utils::GetUnscannedLevelPackages lists the loaded levels the scan does not
 * |                 | read.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.LevelInstanceChildren (the copies' loading pinned; the map opened on its own: metadata = loading).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_LevelRootTransientReplicationComponent]
 * | (removed) A level root gets a transient replication component when its level's entities are added to the scene. Removed by decision: transient
 * | objects do not concern the metadata, so compose adds no such component to a level root, and the tests comparing the metadata with a live tree
 * | leave the live tree's transient components out. The behavior itself still holds.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design (until removed).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A map opened in the editor has a replication_component on its level root (replication_component_0, its class defaults) that no
 * |                 | package saves: it is transient, made when the level's entities are added to the scene, and only when the root has no component
 * |                 | of its key type.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | ALevelEntity::AddEntitiesToScene (while Entity.Net.MakeLevelEntityAlwaysRelevant is on, its default) calls
 * |                 | UE::SceneGraphAPI::GetOrCreateTransientComponentByType: NewObject with RF_Transient, added without recording an override.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | The writer records no component its package's save leaves out (RecordLoadingRules::IsSaved), and compose adds none: the
 * |                 | composed components of a level root are its loaded components except its transient ones.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Any map (the canary loads the truck map or the gym).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Test: KnownEngineBehavior.LevelRootTransientReplicationComponent, kept to check that the level root's composed components are
 * |                 | its loaded ones minus the transient ones, and that the level root holds a transient one to leave out.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.GeneratedValuesAgainstLoading (level root), StructureRecord.MatchesLiveTree (gym), PackageTables (no record names a
 * |                 | component outside its package's tables).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | No runtime component, or a saved one: nothing to change in the metadata (a saved component is recorded as any other); the
 * |                 | test's check that a transient component is there to leave out then goes.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_InstanceSubObjectKeepsSavedClass]
 * | An instance's subobject keeps the class its package saved it with after the archetype's object of its name changed class.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owner of dynamic subobject instancing (CoreUObject, FObjectInstancingGraph, CoreNative.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A component class's field default changes class under the same object name (Verse: Swap : entity_metadata_nested_rename_part =
 * |                 | entity_metadata_nested_rename_part{} becomes entity_metadata_nested_rename_part_alt{}; the default subobject stays named Swap).
 * |                 | Prefabs follow (compiled or regenerated, their objects are instanced again from their archetypes), but an instance in a map
 * |                 | saved before keeps an entity_metadata_nested_rename_part, with its own saved values, edited or not: its package exports the
 * |                 | object, loading creates the export of the class its export table names, and the field ends up referencing that export, as for
 * |                 | KEB_SameNameSubObjectsShareOneObject. An instance whose component itself changed class (its prefab replaced the component)
 * |                 | drops its objects with the component instead (DecideComponentClassConflict).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FLinkerLoad::CreateExport (the export's class); the holder's default subobjects in the instancing graph under their archetypes
 * |                 | (Obj.cpp, FObjectInstancingGraph::GetInstancedSubobject, CoreNative.cpp), as traced for KEB_SameNameSubObjectsShareOneObject.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | The reader takes the class of each object an entity's package saves from the package's export table (in tests, from the live
 * |                 | objects: Tests::Hooks::BuildEntityRecordWithClasses) (FEntityMetaDataRecordDecoded::ExportClasses); composing an instance level gives each subobject that class where
 * |                 | it differs from the one the parent level gives its same-named object (RecordLoadingRules::KeepsExportSubObjectClass,
 * |                 | ApplyExportSubObjectClasses), before the level's values are read; values the level does not hold come from the parent level by
 * |                 | name (ConvertPayload). An instance's entity exported without a record of its own (an inherited child its level changed nothing
 * |                 | of) reads its record from the parent level, so the class loading keeps is not composed: the scan keeps the entity's export
 * |                 | classes (FEntityMetaDataExportClasses) and flags the entity NotRepresentable where a kept class differs (every reader of the
 * |                 | entity reports Unavailable). A saved class not in memory: one whose package is not on disk keeps the parent level's class
 * |                 | (Parity.SubObjectClassRename, NoClassRedirect); one whose package is on disk, which loading would load, makes the level
 * |                 | NotRepresentable (Generated.Values.SavedSubObjectClassNotLoaded).
 * |                 | @todo_sg_metadata compose the class loading keeps instead
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.NestedSubObjects NSO_W_Ctrl (unedited) and NSO_W_Edit (Swap.Scale 9): loading gives Swap an
 * |                 | entity_metadata_nested_rename_part, the prefab PW an entity_metadata_nested_rename_part_alt. Nested (measured with one file per
 * |                 | entity on, as every VersePrototypes probe): PWN, a prefab whose children NSO_WN_Edit (Swap.Scale 9 at PWN's level) and
 * |                 | NSO_WN_Ctrl are instances of PW, placed twice in the map (NSO_WN_Root; NSO_WN_Inst, whose NSO_WN_Ctrl sets Swap.Scale 7): every
 * |                 | child of both instances keeps an entity_metadata_nested_rename_part, changed by the map or not (the instance's package exports
 * |                 | the child's objects either way), with PWN's values; PWN itself, compiled on load, holds an
 * |                 | entity_metadata_nested_rename_part_alt. The rule is the instance level's, whichever package the child entity was authored in.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.NestedSubObjects "Loading (pinned)" for NSO_W_Ctrl, NSO_W_Edit and the four NSO_WN_* children.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.NestedSubObjects (NSO_W_*; NSO_R2_* for the dropped component; NSO_WN_* for the nested case: the child with a record of
 * |                 | its own at the instance agrees, the others are flagged).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The instance follows the archetype's class: drop KeepsExportSubObjectClass and the record-less guard.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_NullNonNullableElementDefaultConstructed]
 * | A non-nullable array element saved as null loads as a new object of the array's element class, with class defaults.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation, guarded.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A level puts in an array of subobjects an element its package does not save (a transient object): the save writes a null
 * |                 | reference. Read without defaults (the list saved whole), the null reaches a CPF_NonNullable property with no default, and
 * |                 | loading makes a new object of the property's class (the array's element class, whatever the transient one's class was) with
 * |                 | class defaults, named after that class under the holder (<Class>_N), logging "Failed to serialize value for non-nullable
 * |                 | property".
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FLinkerSave::MapObject (null index for an object not exported); FArrayProperty serialization of a list saved whole
 * |                 | (FArrayProperty::SerializeItem); FObjectProperty::PostSerializeObjectItem and
 * |                 | FObjectPropertyBase::ConstructDefaultObjectValueIfNecessary under CoreUObject.NonNullableBehavior 2 (its default);
 * |                 | MakeUniqueObjectName for the name.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Not represented: the writer flags the record (FEntityMetaDataSavedRecord::bNotRepresentable,
 * |                 | RecordLoadingRules::IsElementDefaultConstructedOnLoad), as does compose for a subobject starting from class defaults whose
 * |                 | class default subobjects the record lacks (RecordLoadingRules::HasClassDefaultSubObject: the kept element whose prefab element
 * |                 | was renamed away); the entity reads NotRepresentable, every reader Unavailable. Where loading leaves the null element null (an
 * |                 | abstract element class, or CoreUObject.NonNullableBehavior 0 or 1), the record lists a null element there, as loading does:
 * |                 | never the archetype's element of that name, which stands there only when the level did not save the list (DecideSubObject,
 * |                 | EntityMetaDataCaptureComponentLevel.cpp).
 * |                 | @todo_sg_metadata mirror the default-constructed element
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.ArrayElementStandIn TReplace, TReplaceAlt, TReplace1 (Details[0] or [1] set to a new transient
 * |                 | entity_metadata_nested_detail / entity_metadata_nested_detail_alt).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.ArrayElementStandIn "(KEB_NullNonNullableElementDefaultConstructed)": the loaded element's class, name and values, and
 * |                 | CoreUObject.NonNullableBehavior 2.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.ArrayElementStandIn (every instance that differs from loading is flagged, none that agrees is);
 * |                 | Parity.ArrayElementStandInNullStays (the same under CoreUObject.NonNullableBehavior 0: the null element stays null, and the
 * |                 | record lists it null).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The element stays null, or keeps a class of its own: the metadata already lists a null element (as under
 * |                 | CoreUObject.NonNullableBehavior 0); revisit the guard.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_NullNonNullableFieldTakesArchetypeObject]
 * | A non-nullable single subobject field saved as null loads the object its owner's archetype holds in that field.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation, guarded.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A level puts in a single subobject field an object its package does not save (a transient object), in a field the level
 * |                 | saves (an operation on the field, its owner set at this level, or its owner saved whole): the save writes a null reference.
 * |                 | Read back, the null reaches a CPF_NonNullable property, which takes its default: the object the owner's archetype holds in that
 * |                 | field, instanced as the owner's own copy, of the archetype object's class and with its values.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | Truck_1 is an instance of prefab P_Truck in map M; code puts a new transient material wrapper in the slot Tan of Truck_1's
 * |                 | mesh component Body. Loading M gives Tan a copy of the wrapper P_Truck's Body holds in Tan, of its class and with its values.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FLinkerSave::MapObject (null index for an object not exported); the default value of a non-nullable object property read as
 * |                 | null (UObject/PropertyObject.cpp); subobject instancing from the owner's archetype.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Not represented: the capture flags the level (DecideSubObject, EntityMetaDataCaptureComponentLevel.cpp), so the record is flagged
 * |                 | (FEntityMetaDataSavedRecord::bNotRepresentable); the entity reads NotRepresentable, every reader Unavailable. In a field the
 * |                 | level does not save, nothing is written for the object, and the metadata reads the archetype's object, as loading does.
 * |                 | Representing it is left for later (a @todo_sg_metadata in DecideSubObject).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.GeneratedValuesAgainstLoading GVL_TransientSlot, GVL_TransientUnderNew, GVL_AddedMeshTransientSlot;
 * |                 | Generated.Values.UnsavedSubObjectInSavedField.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.GeneratedValuesAgainstLoading "(KEB_NullNonNullableFieldTakesArchetypeObject)": GVL_TransientSlot's loaded Tan is of
 * |                 | the prefab wrapper's class, with the prefab's wrapper as archetype.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.GeneratedValuesAgainstLoading (the three cases read NotRepresentable; GVL_TransientInherited, whose level does not
 * |                 | save the slot, agrees with loading and is not flagged).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The field stays null, or keeps an object of its own: the metadata must record that instead; revisit the guard.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_InstanceOnlyClassRedirectAppliesToTemplates]
 * | Instance-only class redirects apply to every export not named as a class default object, a prefab's templates included.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | An ActiveClassRedirects entry with InstanceOnly=true (Type_Class | Category_InstanceOnly) changes the class of every export of
 * |                 | the old class whose own name does not start with Default__, after the import's class redirect: an instance's entities and
 * |                 | components, and a prefab's component templates and template children too (only the class default object itself is spared).
 * |                 | Removed (no new name): the export is filtered out and never created, nor anything nested under it. Shipped case:
 * |                 | Engine/Plugins/EntityFramework/Config/DefaultEntityFramework.ini removes every saved mass_component this way.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FLinkerLoad::FixupExportMap (the DEFAULT_OBJECT_PREFIX check, GetRedirectedName and IsKnownMissing with Type_Class |
 * |                 | Category_InstanceOnly, bWasFiltered).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Mirrored. Components and subobjects: RecordLoadingRules::GetExportClassPathOnLoad at compose (ComposeEntityRecordLevel,
 * |                 | ResolveOwnEntrySubObjects, ApplyExportSubObjectClasses, KeepsValuesSavedFor, KeepsExportClassesTheRecordLacks); a removed class
 * |                 | leaves the object out. Entities: UE::EntityMetaData::TreeLoadingRules::GetEntityClassOnLoad at scan time (PrepareContents); a removed
 * |                 | class leaves the entity out with everything its package nests under it. Followed only at the next scan of the packages: an
 * |                 | entity class redirect registered after a package was scanned, and an instance-only redirect of a component or subobject class,
 * |                 | or a class redirect with value changes, registered or removed after a compose.
 * |                 | @todo_sg_metadata follow a redirect registered after the scan
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.ClassRedirectKinds InstanceOnly / InstanceOnlyRemoved (mesh component class A -> B, or removed, at the prefab level and
 * |                 | the instance level), InstanceOnlyEntityClass / InstanceOnlyEntityClassRemoved (a prefab instance's class -> entity, or
 * |                 | removed).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.ClassRedirectKinds "loading creates the component of class B" / "loading drops the component" (PinLoading), and the
 * |                 | entity class variants' loaded subtree.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.ClassRedirectKinds (every variant compares metadata with the loaded entities; the instance-level variants, except
 * |                 | InstanceOnly, InstanceOnlyRemoved and ValueRename, also compare a store composed before the redirect and composed again after
 * |                 | it with a fresh store).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Prefab templates spared too, or the export kept: GetExportClassPathOnLoad and GetEntityClassOnLoad follow the new rule.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ClassValueRedirectRenamesExports]
 * | A class redirect with value changes renames every export of that class and name.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation, guarded.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | An ActiveClassRedirects entry with OldSubobjName / NewSubobjName (Type_Class value changes) renames, on load, every export of
 * |                 | that class named OldSubobjName, with or without a new class; renamed to None, the export fails to load.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FLinkerLoad::FixupExportMap (GetValueRedirects with Type_Class, applied before the other redirects).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Not represented: the record names the object by its saved name. Composing flags the entity NotRepresentable (every reader of
 * |                 | the entity reports Unavailable) when an object its level's package saves is renamed this way
 * |                 | (RecordLoadingRules::IsExportRenamedOnLoad, looked up under the saved class and the class its redirects lead to).
 * |                 | @todo_sg_metadata follow the rename in RecordLoadingRules::IsExportRenamedOnLoad instead of flagging the entity
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.ClassRedirectKinds ValueRename (A -> A, mesh_component_0 -> emr_body), ValueRenameNewClass (A -> B, the same rename).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.ClassRedirectKinds "loading renames the component" (PinLoading).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.ClassRedirectKinds ValueRename, ValueRenameNewClass (guarded at both levels).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | No rename: drop the guard.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ClassRedirectFollowsPackageRedirects]
 * | A class redirect lookup also follows package redirects.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Design.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | Looking up a Type_Class redirect also searches the Type_Package redirects (implicitly, for a search that is neither for
 * |                 | packages nor for removed entries), so a class whose package moved is found under its new package with no class redirect of its
 * |                 | own.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FCoreRedirects::GetMatchingRedirects (bSearchPackageRedirects).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Shared: RecordLoadingRules::RedirectClassPath calls FCoreRedirects::GetRedirectedName(Type_Class), the same search.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Parity.ClassRedirectKinds PackageMoved (a prefab copy patched to name a moved package for mesh class A, a package redirect back
 * |                 | to A's package).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.ClassRedirectKinds PackageMoved "loading keeps the component, of class A" (PinLoading).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.ClassRedirectKinds PackageMoved.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Package redirects not followed for classes: RedirectClassPath looks the package redirect up itself.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_MaterialBundleMembersNotRecorded]
 * | The members of a property bundle a material wrapper holds reach the MID as parameters; a record holds none of them.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation, guarded.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | With Valkyrie.Materials.EnablePropertyBundles set (off by default), a material whose parameters are named as bundle members,
 * |                 | "(Field:/Package/_Verse.Class).Member", generates a wrapper class (based on material_with_property_bundle) with a field Field
 * |                 | holding a replicated_property_bundle of class Class. The runtime sets every replicated member of the bundle object on the
 * |                 | wrapper's MID, under the name "(Field:<class path>).<Member>". The record rules record only the wrapper's double, color and
 * |                 | texture fields (MaterialReflectionMirror::IsMaterialParameterProperty), not the bundle nor its members: a level's change of a
 * |                 | member is not recorded, and the slot's values lack those parameters. No content in the depot uses bundles.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | VerseMaterialReflection's SetMaterialParametersFromProperty (its replicated_property_bundle branch, GetBundleFieldPrefix); the
 * |                 | bundle fields of the material asset reflection (Valkyrie.Materials.EnablePropertyBundles).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Not represented, guarded: the "MeshMaterials" reader reads Unavailable with UnrecordedValueSet for a record with a slot holding
 * |                 | a wrapper whose class has a field holding a property bundle, with the record path "<SlotField>.<BundleField>" in
 * |                 | UnavailableFields (GetUnrecordedMaterialParameterFields and MaterialReflectionMirror::GetPropertyBundleFields,
 * |                 | MeshComponentMetaDataMaterials.cpp); the entity's other readers are not affected. The MeshComponentRecordRules record
 * |                 | validation fails while a loaded material class has such a field.
 * |                 | @todo_sg_metadata record the bundle fields and read their members as parameters
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | With Valkyrie.Materials.EnablePropertyBundles set: a material with a parameter "(Tint:/MyPackage/_Verse.tint_bundle).Color",
 * |                 | tint_bundle a Verse class deriving from replicated_property_bundle with a replicated color Color; a mesh whose slot holds a
 * |                 | wrapper of that material, the bundle's Color changed in a map: the MID sets the parameter from the bundle, and the record holds
 * |                 | no Color.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | The MeshComponentRecordRules record validation (RecordValidations): fails when a loaded material class has a field holding a
 * |                 | property bundle.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | None. The guard is tested by MaterialBundleUnavailable (a material class with a bundle field, written and built by the test:
 * |                 | the record validation reports it, and the "MeshMaterials" reader reads Unavailable with UnrecordedValueSet).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Content uses bundles (the record validation fails), or the runtime stops setting bundle members: record the bundle fields and
 * |                 | their members in the wrapper's generated struct and read them as parameters named as the runtime names them, or drop the guard.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_ComponentRemovalLostOnCompileOnLoad]
 * | An instance's removal of a component a prefab's child entity holds is lost by a save made after the prefab was compiled on load.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Suspected bug.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | Not raised yet; owners of the Blueprint reinstancer (KismetReinstanceUtilities.cpp) and of the overridable serialization
 * |                 | (FOverriddenPropertySet, OverriddenPropertySet.cpp: the override keys of removed template components are not remapped to the
 * |                 | reinstanced class default object's components).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A prefab P whose template saves its owned entities in their own packages (one file per prefab entity) has a child entity C
 * |                 | holding a component M; an instance I of P removes C's M. I's save writes the removal, keyed on C's archetype's M, and loading
 * |                 | that file applies it. But loading the file loads P too, and compiles P on load: the reinstancing moves P's old class default
 * |                 | object to the transient package, and I's C keeps its removal keyed on the old object's M (/Engine/Transient.Default__P_C:C.M),
 * |                 | or on nothing once that object is gone, not on the M of C's new archetype. The next save of the package holding I's C (a
 * |                 | resave, a save after an edit, a Save All that includes it) finds no removal of its archetype's M, writes none, and drops M's
 * |                 | import: loading that file gives C its M back. With P's template entities saved in P's own package, the key stays on C's
 * |                 | archetype's M and the removal survives. An instance's removal of C itself survives (measured with P's template entities in
 * |                 | their own packages: its key stays on the live template child). Why the component's key is not remapped is not established
 * |                 | (the reinstancing's replacement map lists C's old entity, not its components). Seen in every load path tried (commandlet,
 * |                 | -Cmd editor, LoadMap in a session), metadata on or off.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | The gym's Case07 Cylinder, Case26 LeafCompDrop and Prefab_MatrixL2's MidCompDrop: built from memory they hold their removal,
 * |                 | and lose it at the first load-then-save of their package.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | KismetReinstanceUtilities.cpp (the class default object reinstanced on compile on load, the old one moved to the transient
 * |                 | package; FCoreUObjectDelegates::OnObjectsReinstanced); FOverridableManager::HandleObjectsReInstantiated and
 * |                 | FOverriddenPropertyNodeID::HandleObjectsReInstantiated (a key is remapped only when its object is in the replacement map).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | The writer follows the override key, as the save does (BuildEntityRecord writes a Remove only for the archetype components
 * |                 | RecordLoadingRules::GetComponentsRemovedByOverrides finds): after the compile on load it writes no removal, so the component
 * |                 | reads as inherited, which is what loading the saved file gives. Users see the removed component come back after such a save, in
 * |                 | the editor and in the metadata alike; the removal has to be made again.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | A prefab P whose template child C holds a cube mesh M, P set to save its template entities as external files and compiled; a
 * |                 | map with an instance I of P whose C deletes M, save the map and P; restart, open the map (C has no M), save C's package
 * |                 | without changing anything; restart, open the map: C has M again.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probe.ComponentRemovalLostOnCompileOnLoad: CRL_Lost's key after the compile on load (not on the archetype's mesh), and its
 * |                 | mesh back after the resave; CRL_Kept (template entities in the prefab's package) pins that the removal survives there.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Probe.ComponentRemovalLostOnCompileOnLoad (the record of each instance's entityX against loading, before and after the resave).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The key follows the reinstancing (the removal survives the resave): no metadata change, the writer already follows the key;
 * |                 | remove this entry and the canary's pinned results.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_OverrideMapKeyTextBecomesOneName]
 * | Outside the default identifier mode, the override set turns the export text of a changed map entry's key into one FName.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | The override set names each added, removed or modified entry of a map saved with ExperimentalOverridableLogic by the export
 * |                 | text of its key (FOverriddenPropertyNodeID::FromMapKey), and finds the entry again by importing that text. In the default
 * |                 | identifier mode (OverridableSerializationLogic.UseNewIdentifier 2) the text stays a string, so a key of any length works. In
 * |                 | modes 0 and 1 the engine makes one FName of the text: a key whose export text reaches NAME_SIZE (1024) characters hits the
 * |                 | FName length check inside the engine, whatever the key's type. The cvar is read-only; no ini of Engine/Config or
 * |                 | FortniteGame/Config sets it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | A mesh component whose material slot field and one of its parameters have names of 600 characters each: the header entry of
 * |                 | that parameter's subobject has the key text "<slot>.<parameter>", 1201 characters.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | FOverriddenPropertyNodeID::FromMapKey (export text under PPF_None, held as an FString) and the FOverriddenPropertyNodeID(FString)
 * |                 | constructor, which makes FName(String) unless the implementation mode is the variant one (OverriddenPropertySet.cpp).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | The saved header map, FEntityMetaDataSavedComponentHeader::SubObjects, is keyed by FEntityMetaDataRecordPath, whose export text
 * |                 | is the path's dotted text; the metadata itself never makes one name of a whole path. Nothing guards modes 0 and 1.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | Start the editor with OverridableSerializationLogic.UseNewIdentifier 0 and save a component whose header has an entry key of
 * |                 | 1024 characters or more.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Probes.RecordPathMapKey (in mode 2, a key of 1201 characters round-trips through the map delta with its operation; outside mode
 * |                 | 2 the case is skipped with a warning).
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | The default mode makes a name of the key text: long paths fail to save inside the engine; the key would have to be saved in a
 * |                 | form whose export text stays short (an index or a hash), with its own text kept beside it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

/*
 * +--------------------------------------------------------------------------------------------------------------------------------------------------
 * | [KEB_WrapperPathFromCodeNotKept]
 * | A Verse asset wrapper's asset path assigned from code is not kept by loading, even on a component created at its level.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Kind            | Limitation.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Raised          | None.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Behavior        | A mesh component added at an entity's level is saved whole. The test writes an asset path into the asset path property of
 * |                 | the component's Tan wrapper from code (AssetForEditor, without an override record, as a script or tool writing the property
 * |                 | would) and saves the map: after a reload Tan holds the slot's default path, the same as an untouched wrapper of an added mesh.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Example         | GVL_AddedMeshSetPath, compared with GVL_AddedMesh, whose wrapper is untouched.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Engine          | Not traced; measured only. Saves under overridable serialization carry only the overridden properties of a wrapper
 * |                 | (UVerseAssetPtr::AssetForEditor), and the write records no override.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Metadata        | Nothing specific: the record does not hold the path either, and resolves the slot's default, as loading does.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Repro           | GVL_AddedMeshSetPath in Parity.GeneratedValuesAgainstLoading.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Canary          | Parity.GeneratedValuesAgainstLoading "Loading: a wrapper of a component created at its level does not keep a path given
 * |                 | from code" and "... holds the slot's default, as an untouched one does".
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | Parity tests    | Parity.GeneratedValuesAgainstLoading ("the resolved asset path is the one loading gives").
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 * | If this changes | Loading keeps the path: the record must keep it too (capture it although no override is recorded) and resolve it.
 * +-----------------+--------------------------------------------------------------------------------------------------------------------------------
 */

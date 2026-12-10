// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/Function.h"

class UObject;

#if WITH_EDITORONLY_DATA

/*
 * Dropping the generated structs (EntityMetaDataGeneratedStructs.h) and what is made from them, and the scope that defers it while the metadata
 * is in use.
 */

namespace UE::EntityMetaData::Generated
{

/**
 * Whether a Type_Struct core redirect renames GetNestedStructName, or renames another struct name to it.
 *
 * Why: tagged loading would then read nested structs saved under another struct name, or none. Warned about whenever the mirrored
 * redirects are refreshed.
 */
ENTITY_API bool IsNestedStructNameRedirected();

/**
 * Drops every generated struct: each is renamed to "<name>_Old_<n>" and the cache is emptied, so the next request generates from the
 * current classes. Bytes are unaffected.
 *
 * Order:
 *   1. the types are renamed away and their mirrored redirects removed;
 *   2. every cache of this module made from the types resets (OnGeneratedStructsInvalidated included);
 *   3. only then the handler registered with SetGeneratedStructsInvalidatedHandler runs (UEntityClassMetaData's handler drops its classes,
 *      and the worlds compose again and tell their listeners).
 * Why: nothing composes or reads against a cache not yet reset.
 *
 * A dropped type stays alive while values of it do: the entity metadata stores report their values' types to the garbage collector, which
 * frees the dropped type once no value of it is left.
 *
 * While entity metadata is in use (IsMetaDataInUse), the whole invalidation is deferred to the release of the outermost FMetaDataUseScope,
 * once for all requests made meanwhile. Why: the current types' values and levels are being read.
 *
 * Called when:
 *   - a cached class or a component class is reinstanced (FCoreUObjectDelegates::OnObjectsReinstanced, see NotifyObjectsReinstanced);
 *   - record rules change (RegisterComponentRecordRules once types exist, Tests::Hooks::NotifyComponentRecordRulesChanged).
 * Never by a lookup, which may run while its caller holds values of the current types.
 *
 * Game thread only.
 */
ENTITY_API void InvalidateGeneratedStructs();

/**
 * Registers the one handler InvalidateGeneratedStructs calls once every cache of this module is reset: the entity metadata subsystem's
 * (UEntityClassMetaData, in a module depending on this one). Checks that no other handler is registered; an empty function unregisters.
 */
ENTITY_API void SetGeneratedStructsInvalidatedHandler(TFunction<void()> InHandler);

/**
 * The number of InvalidateGeneratedStructs that ran (a deferred one counts once it runs). Why: a defaults level or a type taken under
 * another generation may be gone; compare before using it.
 */
ENTITY_API int32 GetGeneratedStructsGeneration();

/**
 * Invalidates the generated structs when InReplacementMap replaces one of these. Bound to OnObjectsReinstanced.
 *   - a class a generated struct was made from;
 *   - any component class: a composed record holds the class of every component it lists, whether a type was made from it or not;
 *   - only the class default object of one of those: a map may hold the class default objects without their classes.
 *
 * Example: a Verse compile reinstances a Verse component class no type was made from (its record rules record nothing). The composed
 * records still hold the old class, so the types are dropped and the stores compose again.
 *
 * Edge case: does nothing while no type is cached.
 */
ENTITY_API void NotifyObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementMap);

/**
 * Brings the property redirects mirrored onto every generated struct up to date with the redirects registered now.
 *
 * Why mirrored: when generated, a type gets the property redirects of its source class and supers, registered under its own name, so the
 * engine's tagged loading applies them to its bytes as to the class's objects.
 *
 * Why refreshed: redirects can be registered and removed at runtime, so this is called when metadata is read again.
 * InvalidateGeneratedStructs unregisters them.
 *
 * Example: a property redirect on vehicle_component renames Speed to Velocity. The generated struct of vehicle_component gets the same
 * redirect under its own name, so a record saved with Speed reads its value into the struct's Velocity field.
 *
 * Also warns when a struct redirect names the nested struct name (IsNestedStructNameRedirected).
 */
ENTITY_API void RefreshMirroredPropertyRedirects();

/**
 * Changes whenever records already read may now read differently. Why: whoever keeps values read under one revision reads them again under
 * the next (UE::EntityMetaData::Compose::ComposeDirtyEntities composes the whole store).
 *
 * The revision changes when:
 *   - the generated structs are dropped (InvalidateGeneratedStructs);
 *   - RefreshMirroredPropertyRedirects finds that:
 *     - the redirects mirrored onto a type already generated changed;
 *     - a class path a record named (FindClassFollowingRedirects) now leads to another path (a class redirect registered or removed).
 *
 * Edge case: an instance-only class redirect, or a class redirect with value changes, registered or removed after a compose does not change
 * the revision: the records follow it at the next scan of their packages.
 * @todo_sg_metadata follow these redirects when registered or removed after a compose
 *
 * Edge case: a class loaded or unloaded since does not change the revision.
 */
ENTITY_API uint32 GetRecordReadRevision();

} // namespace UE::EntityMetaData::Generated

namespace UE::EntityMetaData
{

/**
 * Marks the game thread as using entity metadata: class metadata and its template stores, generated structs and the levels and caches made
 * from them, world stores. While a scope is in use, what would free that data is queued (DeferWhileMetaDataInUse) and runs when the
 * outermost scope ends, in request order:
 *   - InvalidateGeneratedStructs;
 *   - UEntityClassMetaData::InvalidatePackages;
 *   - a world store composed again after objects were replaced;
 *   - a defaults level replaced;
 *   - record rules registered, changed or unregistered: the rules revision bump and the drop of the types made under the previous rules
 *     (Rules::RegisterComponentRecordRules, Tests::Hooks::NotifyComponentRecordRulesChanged), and for a registration or an unregistration the
 *     addition or removal of the rules as well (Rules::RegisterComponentRecordRules, Rules::UnregisterComponentRecordRules); until then
 *     every lookup keeps the previous rules' answers.
 * The events those raise (UEntityClassMetaData::OnClassesInvalidated, UEntityWorldMetaData::OnStoreChanged) come then too.
 *
 * Why: the composes, the readers, the class metadata, the scan and the record writer hold one, so a load, a broadcast or a rules
 * registration reached from inside one of them frees nothing it holds.
 *
 * Example: a consumer keeping metadata pointers across several reader calls keeps a scope in use around those calls.
 *
 * Nests. Game thread only.
 */
class FMetaDataUseScope
{
public:
	ENTITY_API FMetaDataUseScope();
	ENTITY_API ~FMetaDataUseScope();
	UE_NONCOPYABLE(FMetaDataUseScope);
};

} // namespace UE::EntityMetaData

namespace UE::EntityMetaData::Generated
{

/** Whether a FMetaDataUseScope is in use on the game thread. Game thread only. */
ENTITY_API bool IsMetaDataInUse();

/**
 * Runs InWork now when no FMetaDataUseScope is in use, else when the outermost one ends.
 *
 * Edge case: work deferred while queued work runs (an invalidation composing the worlds again) runs at once, before the rest of the queue,
 * as no scope is in use while the queue runs; work deferred inside a scope the queued work opened runs when that scope ends.
 *
 * Game thread only.
 */
ENTITY_API void DeferWhileMetaDataInUse(TFunction<void()> InWork);

} // namespace UE::EntityMetaData::Generated

#endif // WITH_EDITORONLY_DATA

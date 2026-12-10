// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Fault injection for the entity metadata tests.
 *
 * Why: no content or real behavior produces these situations, so the tests force them here:
 *   - a step of the record writer failing (SetWriterFailure);
 *   - a free reaching the metadata by a path no use scope covers (FMetaDataUseScopeBypass);
 *   - a payload mapping that stops fitting its native types (SetPayloadMappingUnusable);
 *   - a record of another format version (SetWrittenFormatVersion).
 *
 * Also: record rules scoped to a test (Tests::Hooks::FScopedComponentRecordRules); and the guard every test that replaces the editor's map runs
 * first (Tests::Hooks::CanReplaceEditorMap). The simulated save is in EntityMetaDataSimulatedSave.h.
 *
 * Compiled only with the automation tests; not part of the module's public API. Callers write Tests::Hooks::<Function>.
 */

#include "Misc/CoreMiscDefines.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PackageStructuredMetadataFormat.h"
#include "UObject/SoftObjectPath.h"

class FAutomationTestBase;
class UObject;
struct FEntityMetaDataSavedRecord;
namespace verse { class entity; }

namespace UE::EntityMetaData::Tests::Hooks
{

/** Removes the component reader named InName (Read::RegisterComponentReader), a test's own reader; false when there is none. */
ENTITY_API bool UnregisterComponentReader(FName InName);

/**
 * The names of the editor map's packages with unsaved changes: each editor world level's package (persistent and every loaded streaming
 * level) and its external packages (actors and entities saved in their own packages). Empty without an editor world.
 *
 * Why: replacing the map (a new blank map, another map loaded) without saving discards these changes, so the guards of the tests and
 * commands that replace the map refuse while it is not empty.
 */
ENTITY_API TArray<FString> GetDirtyEditorMapPackages();

/**
 * Whether a test may replace the editor's map (a new blank map, another map loaded): false, with an error on InTest naming the packages,
 * when a map package has unsaved changes (GetDirtyEditorMapPackages) that replacing the map would discard. True with an info naming the
 * packages when the editor was started with -unattended (no user is there whose work could be lost). FApp::IsUnattended does not tell: it is
 * also true while any automation test runs (GIsAutomationTesting), in a user's editor too.
 *
 * Why: a test run by hand in a user's editor must not lose the user's work. Every test that replaces the map calls it first, before anything
 * that replaces the map when the test ends (FScopedTestContentFolder, ON_SCOPE_EXIT), and returns when it is false.
 */
ENTITY_API bool CanReplaceEditorMap(FAutomationTestBase& InTest);

/** CanReplaceEditorMap with bInUnattended standing for -unattended on the command line: the test of the guard checks both answers in any editor. */
ENTITY_API bool CanReplaceEditorMap(FAutomationTestBase& InTest, bool bInUnattended);

/**
 * The FormatVersion BuildEntityRecord writes. INDEX_NONE: FEntityMetaDataSavedRecord::CurrentFormatVersion.
 *
 * Why: to test the read of a record of another version.
 */
ENTITY_API void SetWrittenFormatVersion(int32 InVersion);

/** The step of writing a record that BuildEntityRecord makes fail (SetWriterFailure). */
enum class EWriterFailure : uint8
{
	None,
	/** Capturing the component's counterpart in the archetype. */
	CounterpartCapture,
	/** Capturing the component itself. */
	ComponentCapture,
	/** Writing the component's values over its parent (the whole-value refusal of EncodeComponentLevel). */
	ComponentSave,
	/** Writing the record's components map (FEntityMetaDataSavedRecord::ComponentsDelta), once every component is written. */
	ComponentsWrite,
};

/**
 * Makes InFailure happen for every component BuildEntityRecord writes for the entity at InEntityPath, or for that entity's components map
 * (ComponentsWrite). None: nothing fails.
 *
 * Why: to test what a record says about a part the writer could not write. No content makes these steps fail.
 */
ENTITY_API void SetWriterFailure(EWriterFailure InFailure, const FSoftObjectPath& InEntityPath);

/**
 * Makes IsMetaDataInUse false while the bypass lives, so a free of the metadata runs at once even with a use scope open.
 *
 * Why: it mimics a free reaching the metadata by a path no scope covers; the tests check that the guards
 * (UEntityClassMetaData::GetGeneration, GetGeneratedStructsGeneration) detect it.
 */
class FMetaDataUseScopeBypass
{
public:
	ENTITY_API FMetaDataUseScopeBypass();
	ENTITY_API ~FMetaDataUseScopeBypass();
	UE_NONCOPYABLE(FMetaDataUseScopeBypass);
};

/**
 * Makes ValidateForReaders of the mapping registered under InName fail (bInUnusable), or stop failing.
 *
 * Why: a rebuild does the same when it replaces the mapping's source class with one that no longer fits.
 *
 * Edge case: takes effect the next time IsPayloadMappingUsable decides; an answer already decided stays until the generated structs are
 * dropped, as after a rebuild.
 */
ENTITY_API void SetPayloadMappingUnusable(FName InName, bool bInUnusable);

/**
 * Bumps the record rules revision and drops the generated structs made from the rules (deferred while entity metadata is in use, as for a
 * registration). Registering or unregistering rules already does this; call it only when a registered rule changes what it records (a
 * test adding a recorded property).
 */
ENTITY_API void NotifyComponentRecordRulesChanged();

/**
 * Record rules registered (Rules::RegisterComponentRecordRules) while the scope lives, and unregistered (Rules::UnregisterComponentRecordRules)
 * when it ends or is reset. Move-only; a default constructed scope holds no rules.
 *
 * Why: a test's rules must not outlive it. Every rules lookup resolves the class of every registered entry, so leftover rules slow every
 * later save of the session and keep recording for a class that later tests expect without rules.
 *
 * Example: a test declares FScopedComponentRecordRules HolderRules(GetHolderClass, MakeHolderRules) before its content folder, so the rules
 * apply while the test saves and deletes its content and are removed once it returns. GetHolderClass and MakeHolderRules are the class
 * getter and the rules factory RegisterComponentRecordRules takes.
 */
class FScopedComponentRecordRules
{
public:
	FScopedComponentRecordRules() = default;

	FScopedComponentRecordRules(TFunction<const UClass*()> InGetComponentClass, Rules::FComponentRecordRulesFactory InMakeRules)
		: Handle(Rules::RegisterComponentRecordRules(MoveTemp(InGetComponentClass), MoveTemp(InMakeRules)))
	{
	}

	FScopedComponentRecordRules(FScopedComponentRecordRules&& InOther)
		: Handle(InOther.Handle)
	{
		InOther.Handle = Rules::FComponentRecordRulesHandle();
	}

	FScopedComponentRecordRules& operator=(FScopedComponentRecordRules&& InOther)
	{
		if (this != &InOther)
		{
			Reset();
			Handle = InOther.Handle;
			InOther.Handle = Rules::FComponentRecordRulesHandle();
		}
		return *this;
	}

	FScopedComponentRecordRules(const FScopedComponentRecordRules&) = delete;
	FScopedComponentRecordRules& operator=(const FScopedComponentRecordRules&) = delete;

	~FScopedComponentRecordRules()
	{
		Reset();
	}

	/** Unregisters the rules now, if the scope holds any. */
	void Reset()
	{
		if (Handle.IsValid())
		{
			Rules::UnregisterComponentRecordRules(Handle);
			Handle = Rules::FComponentRecordRulesHandle();
		}
	}

	bool IsRegistered() const
	{
		return Handle.IsValid();
	}

private:
	Rules::FComponentRecordRulesHandle Handle;
};

/*
 * The calls this module's product code makes into the hooks above, each the only test line at its site (inside #if
 * WITH_DEV_AUTOMATION_TESTS). The hooks' state lives in EntityMetaDataTestHooks.cpp, not in product files.
 */

/** Sets InOutFormatVersion to the version SetWrittenFormatVersion set, if any: the record writer, on each record it starts. */
void OverrideWrittenFormatVersion(int32& InOutFormatVersion);

/** Whether SetWriterFailure makes InStep fail for InEntity's record: the record writer, at each step that can fail. */
bool IsWriterFailureForced(const verse::entity& InEntity, EWriterFailure InStep);

/** Whether an FMetaDataUseScopeBypass is alive: IsMetaDataInUse answers false then. Game thread only. */
bool IsMetaDataUseScopeBypassed();

/** Adds to OutErrors the error of a mapping SetPayloadMappingUnusable made unusable, when InName is one: FPayloadMapping::ValidateForReaders. */
void AddForcedPayloadMappingError(FName InName, TArray<FString>& OutErrors);

} // namespace UE::EntityMetaData::Tests::Hooks

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

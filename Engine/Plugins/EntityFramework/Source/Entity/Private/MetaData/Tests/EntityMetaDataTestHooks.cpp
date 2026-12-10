// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * State of the Entity module's entity metadata test hooks (EntityMetaDataTestHooks.h): what the tests set, and the calls the product code
 * makes into it. Compiled only with the automation tests, so the product files hold no test state.
 */

#include "MetaData/Tests/EntityMetaDataTestHooks.h"

#if WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

#include "Containers/Set.h"
#include "Entity.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/Package.h"
#if WITH_EDITOR
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#endif

namespace UE::EntityMetaData
{

using Tests::Hooks::EWriterFailure;

/** See SetWrittenFormatVersion. */
static int32 GWrittenFormatVersion = INDEX_NONE;

/** See SetWriterFailure: the step that fails, and the entity whose record fails it. */
static EWriterFailure GWriterFailure = EWriterFailure::None;
static FSoftObjectPath GWriterFailureEntity;

/** Number of FMetaDataUseScopeBypass in use. Game thread only. */
static int32 GMetaDataUseBypassDepth = 0;

/** The payload mappings made unusable (SetPayloadMappingUnusable). Game thread only, as ValidateForReaders, which reads them. */
static TSet<FName>& GetUnusableMappings()
{
	static TSet<FName> Names;
	return Names;
}

TArray<FString> Tests::Hooks::GetDirtyEditorMapPackages()
{
	TArray<FString> DirtyPackages;
#if WITH_EDITOR
	const UWorld* World = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (World == nullptr)
	{
		return DirtyPackages;
	}
	// Every level of the map (persistent and loaded streaming), each saved in its own package with its own external packages
	for (const ULevel* Level : World->GetLevels())
	{
		const UPackage* LevelPackage = Level != nullptr ? Level->GetPackage() : nullptr;
		if (LevelPackage == nullptr)
		{
			continue;
		}
		if (LevelPackage->IsDirty())
		{
			DirtyPackages.Add(LevelPackage->GetName());
		}
		for (const UPackage* External : LevelPackage->GetExternalPackages())
		{
			if (External != nullptr && External->IsDirty())
			{
				DirtyPackages.Add(External->GetName());
			}
		}
	}
#endif
	return DirtyPackages;
}

bool Tests::Hooks::CanReplaceEditorMap(FAutomationTestBase& InTest)
{
	// Not FApp::IsUnattended, which is also true while any automation test runs (GIsAutomationTesting), in a user's editor too
	static const bool bStartedUnattended = FParse::Param(FCommandLine::Get(), TEXT("unattended"));
	return CanReplaceEditorMap(InTest, bStartedUnattended);
}

bool Tests::Hooks::CanReplaceEditorMap(FAutomationTestBase& InTest, bool bInUnattended)
{
	const TArray<FString> DirtyPackages = GetDirtyEditorMapPackages();
	if (!DirtyPackages.IsEmpty() && bInUnattended)
	{
		// No user's work to keep: build machines run the tests unattended (Gauntlet passes -unattended)
		InTest.AddInfo(FString::Printf(TEXT("The editor's map has unsaved changes (%s), discarded: the editor runs unattended."), *FString::Join(DirtyPackages, TEXT(", "))));
		return true;
	}
	if (!DirtyPackages.IsEmpty())
	{
		InTest.AddError(FString::Printf(TEXT("The editor's map has unsaved changes (%s): save or discard them first. This test replaces the map without saving it."), *FString::Join(DirtyPackages, TEXT(", "))));
		return false;
	}
	return true;
}

void Tests::Hooks::SetWrittenFormatVersion(int32 InVersion)
{
	GWrittenFormatVersion = InVersion;
}

void Tests::Hooks::OverrideWrittenFormatVersion(int32& InOutFormatVersion)
{
	if (GWrittenFormatVersion != INDEX_NONE)
	{
		InOutFormatVersion = GWrittenFormatVersion;
	}
}

void Tests::Hooks::SetWriterFailure(EWriterFailure InFailure, const FSoftObjectPath& InEntityPath)
{
	GWriterFailure = InFailure;
	GWriterFailureEntity = InEntityPath;
}

bool Tests::Hooks::IsWriterFailureForced(const verse::entity& InEntity, EWriterFailure InStep)
{
	return GWriterFailure == InStep && FSoftObjectPath(&InEntity) == GWriterFailureEntity;
}

Tests::Hooks::FMetaDataUseScopeBypass::FMetaDataUseScopeBypass()
{
	check(IsInGameThread());
	++GMetaDataUseBypassDepth;
}

Tests::Hooks::FMetaDataUseScopeBypass::~FMetaDataUseScopeBypass()
{
	check(IsInGameThread());
	--GMetaDataUseBypassDepth;
}

bool Tests::Hooks::IsMetaDataUseScopeBypassed()
{
	check(IsInGameThread());
	return GMetaDataUseBypassDepth > 0;
}

void Tests::Hooks::SetPayloadMappingUnusable(FName InName, bool bInUnusable)
{
	check(IsInGameThread());
	if (bInUnusable)
	{
		GetUnusableMappings().Add(InName);
	}
	else
	{
		GetUnusableMappings().Remove(InName);
	}
}

void Tests::Hooks::AddForcedPayloadMappingError(FName InName, TArray<FString>& OutErrors)
{
	check(IsInGameThread());
	if (GetUnusableMappings().Contains(InName))
	{
		OutErrors.Add(TEXT("made unusable by a test (Tests::Hooks::SetPayloadMappingUnusable)"));
	}
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA && WITH_DEV_AUTOMATION_TESTS

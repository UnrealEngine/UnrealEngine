// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

// Core
#include "Misc/AutomationTest.h"

// CoreUObject
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

// CharacterEditTools
#include "Tools/CharacterEditToolRegistry.h"

// CharacterEditing
#include "CharacterEditingSubsystem.h"
#include "Tests/CharacterEditingTestTypes.h"
#include "Tests/CharacterEditingTestUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingRegistrationsTest, "CharacterCreationTools.CharacterEditing.Registrations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingRegistrationsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditing::Tests;

	UCharacterEditingSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));
	{
		FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingTestProvider::StaticClass(), TEXT("character-editing-test"));

		TestEqual(TEXT("Tool names come from the registered provider"), Subsystem->GetToolNames(Asset.Get()), TArray<FName>{ UCharacterEditingTestProvider::ToolName });
		TestEqual(TEXT("Skills come from the registration"), Subsystem->GetSkills(Asset.Get()), TArray<FString>{ TEXT("character-editing-test") });
	}

	TestTrue(TEXT("Removing the registration removes its skills"), Subsystem->GetSkills(Asset.Get()).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingSessionTest, "CharacterCreationTools.CharacterEditing.Sessions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditing::Tests;

	UCharacterEditingSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingTestProvider::StaticClass(), TEXT("character-editing-test"));
	TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));

	TestEqual(TEXT("Tool names come from the provider without a session"), Subsystem->GetToolNames(Asset.Get()), TArray<FName>{ UCharacterEditingTestProvider::ToolName });
	TestFalse(TEXT("Listing tool names starts no session"), Subsystem->HasSession(Asset.Get()));
	TestEqual(TEXT("Skills come from the registration"), Subsystem->GetSkills(Asset.Get()), TArray<FString>{ TEXT("character-editing-test") });

	UCharacterEditingTestTool* Tool = Cast<UCharacterEditingTestTool>(Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName));
	if (!TestNotNull(TEXT("GetTool returns the provider's tool"), Tool))
	{
		return false;
	}

	// The subsystem keeps one provider per class across registrations, so earlier tests may already have used it.
	UCharacterEditingTestProvider* Provider = CastChecked<UCharacterEditingTestProvider>(Tool->GetOuter()->GetOuter());
	const int32 CreateCountAfterStart = Provider->CreateCount;
	const int32 ReleaseCountBeforeEnd = Provider->ReleaseCount;
	TestTrue(TEXT("GetTool starts a session"), Subsystem->HasSession(Asset.Get()));
	TestEqual(TEXT("The tool edits the asset"), Tool->GetEditedAsset(), static_cast<UObject*>(Asset.Get()));
	TestEqual(TEXT("A second GetTool reuses the session"), Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName), static_cast<UCharacterEditToolBase*>(Tool));
	TestEqual(TEXT("Tools are created once per session"), Provider->CreateCount, CreateCountAfterStart);

	TestTrue(TEXT("An operation takes the lock"), Tool->StartHeldOperation());
	Tool->FinishHeldOperation();

	Subsystem->ReleaseSession(Asset.Get());
	TestFalse(TEXT("ReleaseSession ends the session"), Subsystem->HasSession(Asset.Get()));
	TestEqual(TEXT("Ending the session releases the tools"), Provider->ReleaseCount, ReleaseCountBeforeEnd + 1);
	TestTrue(TEXT("Released tools are shut down"), Tool->IsShutDown());
	TestNull(TEXT("Released tools are detached from the asset"), Tool->GetEditedAsset());

	UCharacterEditToolBase* NewTool = Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName);
	TestTrue(TEXT("A later GetTool starts a new session with new tools"), NewTool && NewTool != Tool);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingDuplicateToolTest, "CharacterCreationTools.CharacterEditing.DuplicateTool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingDuplicateToolTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditing::Tests;

	UCharacterEditingSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	// Two providers supply a tool under the same name; the scope removes both registrations when it ends.
	FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingTestProvider::StaticClass(), TEXT("character-editing-test"));
	FCharacterEditingRegistration Duplicate;
	Duplicate.AssetClass = UCharacterEditingTestAsset::StaticClass();
	Duplicate.ProviderClass = UCharacterEditingDuplicateTestProvider::StaticClass();
	Subsystem->AddRegistration(Duplicate);

	TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));
	AddExpectedError(TEXT("supplied a second tool named"), EAutomationExpectedErrorFlags::Contains, 1);

	UCharacterEditToolBase* Tool = Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName);
	if (!TestNotNull(TEXT("GetTool returns a tool for the shared name"), Tool))
	{
		return false;
	}
	TestEqual(TEXT("The tool scripts get is the first provider's"), Tool->GetOuter()->GetOuter()->GetClass(), UCharacterEditingTestProvider::StaticClass());
	TestEqual(TEXT("The tool scripts get is attached to the asset's lock"), Tool->GetEditedAsset(), static_cast<UObject*>(Asset.Get()));
	TestEqual(TEXT("The shared name is listed once"), Subsystem->GetToolNames(Asset.Get()), TArray<FName>{ UCharacterEditingTestProvider::ToolName });

	Subsystem->ReleaseSession(Asset.Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingPythonTest, "CharacterCreationTools.CharacterEditing.Python",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingPythonTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditing::Tests;

	UCharacterEditingSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingTestProvider::StaticClass(), TEXT("character-editing-test"));
	TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));

	if (!CheckPythonAvailable(*this))
	{
		return true;
	}

	AddExpectedError(TEXT("has no tool named"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("is busy"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("no longer attached"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("get_tool_names: nothing is registered"), EAutomationExpectedErrorFlags::Contains, 1);
	RunPython(*this, FString::Printf(TEXT(R"PY(
sub = unreal.get_editor_subsystem(unreal.CharacterEditingSubsystem)
asset = unreal.find_object(None, "%s")
assert asset is not None

assert [str(n) for n in sub.get_tool_names(asset)] == ["Test"]
assert list(sub.get_skills(asset)) == ["character-editing-test"]
assert list(sub.get_skills(asset.get_outer())) == [], "an unregistered class has no skills"
assert not sub.has_session(asset), "listing tools starts no session"

search = unreal.CharacterSearchFilter(name="NoSuchCharacterAnywhere", path="/Game")
assert search.name == "NoSuchCharacterAnywhere" and search.path == "/Game"
assert list(sub.find_characters(search)) == []
expect_error("has no tool named", sub.get_tool, asset, "Missing")
expect_error("nothing is registered for assets of class", sub.get_tool_names, asset.get_outer())

tool = sub.get_tool(asset, "Test")
assert sub.has_session(asset)

async def edit_twice():
    await tool.edit()
    await tool.edit()

asyncio.run(edit_twice())
assert asset.edit_count == 2

assert tool.start_held_operation()
expect_error("is busy", tool.edit)
tool.finish_held_operation()
asyncio.run(edit_twice())
assert asset.edit_count == 4

sub.release_session(asset)
assert not sub.has_session(asset)
expect_error("no longer attached", tool.edit)
)PY"), *Asset->GetPathName()));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingRegistrationChangesTest, "CharacterCreationTools.CharacterEditing.RegistrationChanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingRegistrationChangesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditing::Tests;

	UCharacterEditingSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingTestProvider::StaticClass(), TEXT("character-editing-test"));
	TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));

	Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName);
	Subsystem->RemoveRegistrations(UPackage::StaticClass());
	TestTrue(TEXT("Removing registrations for another class leaves the session"), Subsystem->HasSession(Asset.Get()));

	FCharacterEditingRegistration Abstract;
	Abstract.AssetClass = UCharacterEditingTestAsset::StaticClass();
	Abstract.ProviderClass = UCharacterEditingAbstractTestProvider::StaticClass();
	Subsystem->AddRegistration(Abstract);
	TestFalse(TEXT("Adding a registration ends the sessions it affects"), Subsystem->HasSession(Asset.Get()));
	TestEqual(TEXT("Abstract providers' tool names are not listed"), Subsystem->GetToolNames(Asset.Get()), TArray<FName>{ UCharacterEditingTestProvider::ToolName });
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingSessionEdgeCasesTest, "CharacterCreationTools.CharacterEditing.SessionEdgeCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingSessionEdgeCasesTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditing::Tests;

	UCharacterEditingSubsystem* Subsystem = GetSubsystem(*this);
	if (!Subsystem)
	{
		return false;
	}

	// An operation still in flight from an ended session blocks the next session for the same asset.
	{
		FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingKeepAliveTestProvider::StaticClass(), TEXT("character-editing-test"));
		TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));

		UCharacterEditingTestTool* First = Cast<UCharacterEditingTestTool>(Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName));
		if (!TestNotNull(TEXT("The first session's tool"), First) || !TestTrue(TEXT("The first tool starts an operation"), First->StartHeldOperation()))
		{
			return false;
		}
		Subsystem->ReleaseSession(Asset.Get());

		UCharacterEditingTestTool* Second = Cast<UCharacterEditingTestTool>(Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName));
		if (!TestTrue(TEXT("A later session has a new tool"), Second && Second != First))
		{
			First->FinishHeldOperation();
			return false;
		}
		TestFalse(TEXT("The earlier operation still holds the asset's lock"), Second->StartHeldOperation());
		First->FinishHeldOperation();
		TestTrue(TEXT("The lock frees once the earlier operation lands"), Second->StartHeldOperation());
		Second->FinishHeldOperation();
	}

	// A provider that ends the session it is creating tools for gets its tools released, and no tool is returned.
	{
		FScopedRegistration Registration(Subsystem, UCharacterEditingTestAsset::StaticClass(), UCharacterEditingReentrantTestProvider::StaticClass(), TEXT("character-editing-test"));
		TStrongObjectPtr<UCharacterEditingTestAsset> Asset(NewObject<UCharacterEditingTestAsset>(GetTransientPackage()));

		TestNull(TEXT("No tool comes from a session ended while starting"), Subsystem->GetTool(Asset.Get(), UCharacterEditingTestProvider::ToolName));
		TestFalse(TEXT("No session is left behind"), Subsystem->HasSession(Asset.Get()));
		const UCharacterEditingTestTool* Orphan = UCharacterEditingReentrantTestProvider::LastCreatedTool.Get();
		if (TestNotNull(TEXT("The provider created a tool"), Orphan))
		{
			TestTrue(TEXT("The tool was released"), Orphan->IsShutDown());
			TestNull(TEXT("The tool is detached"), Orphan->GetEditedAsset());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditingToolRegistryTest, "CharacterCreationTools.CharacterEditing.ToolRegistry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditingToolRegistryTest::RunTest(const FString& Parameters)
{
	UCharacterEditToolRegistry* Registry = NewObject<UCharacterEditToolRegistry>(GetTransientPackage());
	UCharacterEditingTestTool* Tool = NewObject<UCharacterEditingTestTool>(Registry);
	Tool->ToolName = UCharacterEditingTestProvider::ToolName;

	TestFalse(TEXT("A null tool is refused"), Registry->Register(nullptr));
	TestTrue(TEXT("A named tool registers"), Registry->Register(Tool));
	TestTrue(TEXT("Registering the same tool again succeeds"), Registry->Register(Tool));
	TestFalse(TEXT("Registering the same tool again doesn't shut it down"), Tool->IsShutDown());
	TestEqual(TEXT("The tool is listed once"), Registry->GetRegisteredToolNames(), TArray<FName>{ UCharacterEditingTestProvider::ToolName });

	Registry->ShutdownAll();
	TestTrue(TEXT("ShutdownAll shuts the tool down"), Tool->IsShutDown());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ToolsetRegistry/AgentSkill.h"

#include "Misc/AutomationTest.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"

#include "ToolsetRegistry/ToolsetRegistrySettings.h"

#if WITH_EDITOR
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentSkillSnapshotIdentityTest, "AIAssistant.ToolsetRegistry.SnapshotIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAgentSkillSnapshotIdentityTest::RunTest(const FString& Parameters)
{
	using namespace UE::ToolsetRegistry;
	FScopedAgentSkillSnapshotRestore SnapshotRestore;
	SnapshotRestore.Clear();
	UToolsetRegistrySettings* Settings = GetMutableDefault<UToolsetRegistrySettings>();
	TArray<FString> SavedBlocked = MoveTemp(Settings->AgentSkillBlockedNames);
	TArray<FString> SavedAllowed = MoveTemp(Settings->AgentSkillAllowedNames);
	FPathPermissionList SavedPermissions = UAgentSkillToolset::GetSkillPathPermissionList();
	UAgentSkillToolset::SetSkillPathPermissionList() = FPathPermissionList();
	ON_SCOPE_EXIT
	{
		Settings->AgentSkillBlockedNames = MoveTemp(SavedBlocked);
		Settings->AgentSkillAllowedNames = MoveTemp(SavedAllowed);
		UAgentSkillToolset::SetSkillPathPermissionList() = MoveTemp(SavedPermissions);
	};
	const FString Id(TEXT("skill://IdentityTest/allowed"));
	const FString Variant(TEXT("skill://identitytest/allowed"));
	ReplaceAgentSkillSnapshot({ { Id, TEXT("Original"), TEXT("Original body") } });
	TestEqual(TEXT("Exact URI returns its body"), UAgentSkillToolset::GetSkills({ Id }).FindRef(Id).Instructions, FString(TEXT("Original body")));
	TestTrue(TEXT("Case-variant URI is not an alias"), UAgentSkillToolset::GetSkills({ Variant }).IsEmpty());
	Settings->AgentSkillBlockedNames = { TEXT("/^skill://IdentityTest/allowed$/") };
	TestTrue(TEXT("Canonical blocked URI rejected"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
	TestTrue(TEXT("Case-variant URI cannot bypass blocked-name regex"), UAgentSkillToolset::GetSkills({ Variant }).IsEmpty());
	Settings->AgentSkillBlockedNames.Reset();
	ReplaceAgentSkillSnapshot({ { Id, TEXT("Original"), TEXT("Original body") }, { Variant, TEXT("Variant"), TEXT("Variant body") } });
	TestFalse(TEXT("Ambiguous identity excluded from listing"), UAgentSkillToolset::ListSkills().Contains(Id));
	TestTrue(TEXT("Both ambiguous identities excluded from retrieval"), UAgentSkillToolset::GetSkills({ Id, Variant }).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAgentSkillSnapshotsTest, "AIAssistant.AgentMarkdownSkills.Facade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAgentSkillSnapshotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ToolsetRegistry;
	FScopedAgentSkillSnapshotRestore SnapshotRestore;
	FPathPermissionList SavedPermissions = UAgentSkillToolset::GetSkillPathPermissionList();
	UToolsetRegistrySettings* Settings = GetMutableDefault<UToolsetRegistrySettings>();
	TArray<FString> SavedAllowedNames = Settings->AgentSkillAllowedNames;
	TArray<FString> SavedBlockedNames = Settings->AgentSkillBlockedNames;
	ON_SCOPE_EXIT
	{
		UAgentSkillToolset::SetSkillPathPermissionList() = MoveTemp(SavedPermissions);
		Settings->AgentSkillAllowedNames = MoveTemp(SavedAllowedNames);
		Settings->AgentSkillBlockedNames = MoveTemp(SavedBlockedNames);
	};
	SnapshotRestore.Clear();
	UAgentSkillToolset::SetSkillPathPermissionList() = FPathPermissionList();
	Settings->AgentSkillAllowedNames.Reset();
	Settings->AgentSkillBlockedNames.Reset();
	const FString First(TEXT("skill://Facade/first"));
	int32 PublishRequests = 0;
	SetAgentSkillSnapshotPublisher([&PublishRequests, &First]()
	{
		++PublishRequests;
		ReplaceAgentSkillSnapshot({ { First, TEXT("First"), TEXT("First body") } });
	});
	TestTrue(TEXT("A list before any publication waits for the publisher"), UAgentSkillToolset::ListSkills().Contains(First));
	TestTrue(TEXT("A get after publication reads the published set"), UAgentSkillToolset::GetSkills({ First }).Contains(First));
	ReplaceAgentSkillSnapshot({});
	TestFalse(TEXT("An empty publication is listed as published"), UAgentSkillToolset::ListSkills().Contains(First));
	TestEqual(TEXT("The publisher is asked only while nothing is published"), PublishRequests, 1);
	RemoveAgentSkillSnapshot();
	TestTrue(TEXT("A get after removal waits for the publisher"), UAgentSkillToolset::GetSkills({ First }).Contains(First));
	SetAgentSkillSnapshotPublisher({});
	RemoveAgentSkillSnapshot();
	TestTrue(TEXT("Without a publisher an unpublished set reads as empty"), UAgentSkillToolset::GetSkills({ First }).IsEmpty());
	const FString Id(TEXT("skill://Facade/allowed"));
	const FString Other(TEXT("skill://Facade/denied"));
	const TArray<FAgentSkillSnapshot> Records { { Id, TEXT("Description"), TEXT("Body") }, { Other, TEXT("Other"), TEXT("Other body") } };
	ReplaceAgentSkillSnapshot(Records);
	TestEqual(TEXT("List returns the published description"), UAgentSkillToolset::ListSkills().FindRef(Id), FString(TEXT("Description")));
#if WITH_EDITOR
	UFunction* ListFunction = UAgentSkillToolset::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UAgentSkillToolset, ListSkills));
	const auto ListCall = FObjectFunctionToolCall::Create(GetMutableDefault<UAgentSkillToolset>(), ListFunction, BakeEntryForToolFunction(ListFunction));
	if (!TestTrue(TEXT("Reflected list operation is callable"), ListCall.IsValid())) { return false; }
	auto ListFuture = ListCall->Execute();
	if (!TestTrue(TEXT("List completes synchronously"), ListFuture.IsReady())) { return false; }
	auto Listed = ListFuture.Get();
	if (!TestFalse(TEXT("List call succeeds"), Listed.HasError())) { return false; }
	const auto ListedMap = Listed.GetValue()->AsObject()->GetObjectField(TEXT("returnValue"));
	TestEqual(TEXT("Agent receives exact ID and description in flat map"), ListedMap->GetStringField(Id), FString(TEXT("Description")));
#endif
	TestEqual(TEXT("Get returns the published body"), UAgentSkillToolset::GetSkills({ Id }).FindRef(Id).Instructions, FString(TEXT("Body")));
	ReplaceAgentSkillSnapshot({ Records[1] });
	TestTrue(TEXT("Replacement withdraws a record missing from the new publication"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
	ReplaceAgentSkillSnapshot({ Records[0], Records[0] });
	TestTrue(TEXT("An ID published twice is excluded"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
	ReplaceAgentSkillSnapshot(Records);
	Settings->AgentSkillBlockedNames = { TEXT("Facade") };
	Settings->AgentSkillAllowedNames = { TEXT("Facade") };
	TestFalse(TEXT("Name block wins in list"), UAgentSkillToolset::ListSkills().Contains(Id));
	TestTrue(TEXT("Name block wins in get"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
	Settings->AgentSkillBlockedNames.Reset();
	Settings->AgentSkillAllowedNames = { TEXT("NoMatch") };
	TestTrue(TEXT("Positive name filter applies to URI"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
	Settings->AgentSkillAllowedNames.Reset();
	UAgentSkillToolset::SetSkillPathPermissionList().AddDenyListItem(TEXT("Dynamic"), Id);
	TestFalse(TEXT("Dynamic URI deny hides list without replacement"), UAgentSkillToolset::ListSkills().Contains(Id));
	TestTrue(TEXT("Dynamic URI deny hides get without replacement"), UAgentSkillToolset::GetSkills({ Id }).IsEmpty());
	UAgentSkillToolset::SetSkillPathPermissionList().UnregisterOwner(TEXT("Dynamic"));
	TestTrue(TEXT("Removing dynamic deny restores existing snapshot"), UAgentSkillToolset::GetSkills({ Id }).Contains(Id));
	UAgentSkillToolset::SetSkillPathPermissionList().AddDenyListItem(TEXT("Host"), TEXT("skill://"));
	TestFalse(TEXT("Scheme deny hides a Markdown ID from list"), UAgentSkillToolset::ListSkills().Contains(Id));
	TestTrue(TEXT("Scheme deny hides every Markdown ID from get"), UAgentSkillToolset::GetSkills({ Id, Other }).IsEmpty());
	UAgentSkillToolset::SetSkillPathPermissionList().UnregisterOwner(TEXT("Host"));
	TestTrue(TEXT("Unknown URI returns no class-loading result"), UAgentSkillToolset::GetSkills({ TEXT("skill://Unknown/missing") }).IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

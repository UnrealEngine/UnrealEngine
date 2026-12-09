// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AgentCapability.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AgentCapability::Tests
{
	static bool WriteSkill(const FString& Root, const FString& Bundle, const FString& Name, const FString& Body)
	{
		const FString Directory = FPaths::Combine(Root, TEXT("skills"), Bundle);
		return IFileManager::Get().MakeDirectory(*Directory, true) && FFileHelper::SaveStringToFile(
			FString::Printf(TEXT("---\nname: %s\ndescription: Description %s\n---\n%s"), *Name, *Body, *Body),
			*FPaths::Combine(Directory, TEXT("SKILL.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPluginSkillDiscoveryTest, "AIAssistant.AgentMarkdownSkills.Scanner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPluginSkillDiscoveryTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const FString First = FPaths::Combine(Root, TEXT("a-remapped-root"));
	const FString Second = FPaths::Combine(Root, TEXT("z-root"));
	TestTrue(TEXT("First fixture written"), WriteSkill(First, TEXT("first"), TEXT("first"), TEXT("First body")));
	TestTrue(TEXT("Duplicate fixture written"), WriteSkill(Second, TEXT("first"), TEXT("first"), TEXT("Second body")));
	TestTrue(TEXT("Second valid fixture written"), WriteSkill(First, TEXT("other"), TEXT("other"), TEXT("Other body")));
	TestTrue(TEXT("Mismatch fixture written"), WriteSkill(First, TEXT("mismatch"), TEXT("different"), TEXT("Invalid body")));
	const TArray<FPluginSkillSource> Sources = { { TEXT("Example"), Second }, { TEXT("Example"), First } };
	FPluginSkillScanResult Result = ScanPluginSkills(Sources);
	TestFalse(TEXT("Invalid metadata does not fail a completed scan"), Result.bIncomplete);
	TestEqual(TEXT("Only valid direct bundles"), Result.Capabilities.Num(), 2);
	const FCapability* Skill = Result.Capabilities.FindByPredicate([](const FCapability& Candidate) { return Candidate.Id.Equals(TEXT("skill://Example/first"), ESearchCase::CaseSensitive); });
	if (TestNotNull(TEXT("Stable logical identity"), Skill))
	{
		TestEqual(TEXT("First source body wins"), Skill->Instructions, FString(TEXT("First body")));
		TestEqual(TEXT("First source description wins with body"), Skill->Description, FString(TEXT("Description First body")));
	}

	TestTrue(TEXT("Cancellation publishes no partial body"), ScanPluginSkills(Sources, [] { return true; }).Capabilities.IsEmpty());
	// The front matter is complete and short, so a reader that truncated the body would still yield a valid skill.
	const FString OversizeBundle = FPaths::Combine(First, TEXT("skills"), TEXT("oversize"));
	TestTrue(TEXT("Oversize fixture written"), IFileManager::Get().MakeDirectory(*OversizeBundle, true) && FFileHelper::SaveStringToFile(
		TEXT("---\nname: oversize\ndescription: Oversize body\n---\n") + FString::ChrN(1024 * 1024, 'x'), *FPaths::Combine(OversizeBundle, TEXT("SKILL.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	Result = ScanPluginSkills({ { TEXT("Example"), First } });
	TestFalse(TEXT("Oversize body is not truncated into a skill"), Result.Capabilities.ContainsByPredicate(
		[](const FCapability& Candidate) { return Candidate.Id.EndsWith(TEXT("/oversize")); }));
	TestTrue(TEXT("Oversize file is reported as over the size limit"), Result.Warnings.ContainsByPredicate(
		[](const FString& Warning) { return Warning.Contains(TEXT("exceeds 1 MiB")); }));

	const FString CrowdedRoot = FPaths::Combine(Root, TEXT("crowded-plugin"));
	for (int32 Index = 0; Index <= 1000; ++Index)
	{
		if (!TestTrue(TEXT("Crowded child created"), IFileManager::Get().MakeDirectory(
			*FPaths::Combine(CrowdedRoot, TEXT("skills"), FString::Printf(TEXT("child-%04d"), Index)), true)))
		{
			return false;
		}
	}

	TestTrue(TEXT("Scan reports incomplete when bundle enumeration exceeds its limit"), ScanPluginSkills({ { TEXT("Example"), CrowdedRoot } }).bIncomplete);

	const FString CapitalizedRoot = FPaths::Combine(Root, TEXT("capitalized-plugin"));
	const FString CapitalizedBundle = FPaths::Combine(CapitalizedRoot, TEXT("Skills"), TEXT("capitalized"));
	TestTrue(TEXT("Capitalized fixture written"), IFileManager::Get().MakeDirectory(*CapitalizedBundle, true) && FFileHelper::SaveStringToFile(
		TEXT("---\nname: capitalized\ndescription: Capitalized folder\n---\nBody"), *FPaths::Combine(CapitalizedBundle, TEXT("SKILL.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	const FString NestedBundle = FPaths::Combine(CapitalizedRoot, TEXT("Skills"), TEXT("container"), TEXT("nested"));
	TestTrue(TEXT("Nested fixture written"), IFileManager::Get().MakeDirectory(*NestedBundle, true) && FFileHelper::SaveStringToFile(
		TEXT("---\nname: nested\ndescription: Nested bundle\n---\nBody"), *FPaths::Combine(NestedBundle, TEXT("SKILL.md")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	Result = ScanPluginSkills({ { TEXT("Example"), CapitalizedRoot } });
	TestEqual(TEXT("A capitalized Skills folder is scanned"), Result.Capabilities.Num(), 1);
	TestTrue(TEXT("A directory without a skill file is skipped without a warning"), Result.Warnings.IsEmpty());

	TArray<FPluginSkillSource> ManySources = { { TEXT("Example"), First } };
	for (int32 Index = 0; Index <= 1000; ++Index)
	{
		ManySources.Add({ FString::Printf(TEXT("Empty%d"), Index), FPaths::Combine(Root, FString::Printf(TEXT("no-skills-%04d"), Index)) });
	}

	Result = ScanPluginSkills(ManySources);
	TestFalse(TEXT("Sources without a skills directory do not count toward the source limit"), Result.bIncomplete);
	TestTrue(TEXT("A skill is still found among many sources without skills"), Result.Capabilities.ContainsByPredicate(
		[](const FCapability& Candidate) { return Candidate.Id == TEXT("skill://Example/first"); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPluginSkillCaseCollisionTest, "AIAssistant.AgentMarkdownSkills.CaseCollisions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPluginSkillCaseCollisionTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const FString First = FPaths::Combine(Root, TEXT("first"));
	const FString Second = FPaths::Combine(Root, TEXT("second"));
	if (!TestTrue(TEXT("First fixture"), WriteSkill(First, TEXT("example"), TEXT("example"), TEXT("First"))))
	{
		return false;
	}
	if (!TestTrue(TEXT("Case-distinct fixture"), WriteSkill(Second, TEXT("Example"), TEXT("Example"), TEXT("Second"))))
	{
		return false;
	}
	FPluginSkillScanResult Result = ScanPluginSkills({ { TEXT("Plugin"), First }, { TEXT("Plugin"), Second } });
	TestTrue(TEXT("Neither case-colliding bundle is published"), Result.Capabilities.IsEmpty());
	TestFalse(TEXT("Collision is diagnosed"), Result.Warnings.IsEmpty());
	Result = ScanPluginSkills({ { TEXT("Plugin"), First }, { TEXT("plugin"), First } });
	TestTrue(TEXT("Neither case-colliding plugin identity is published"), Result.Capabilities.IsEmpty());
	if (!TestTrue(TEXT("Case-mismatched metadata fixture"), WriteSkill(First, TEXT("mismatch"), TEXT("Mismatch"), TEXT("Hidden"))))
	{
		return false;
	}
	Result = ScanPluginSkills({ { TEXT("Plugin"), First } });
	TestEqual(TEXT("Metadata must match the directory exactly"), Result.Capabilities.Num(), 1);
	return true;
}
}
#endif

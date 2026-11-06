// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BlueprintDslFlipTestProvider.h"
#include "BlueprintDslToolset.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "UObject/Package.h"

// Unity builds concatenate files; scoping keeps these definitions out of later files.
namespace BlueprintDslFlipTestScope
{

namespace
{
	const TCHAR* const EnableDslCVar = TEXT("BlueprintToolsets.EnableDslToolset");
}

BEGIN_DEFINE_SPEC(FBlueprintDslFlipSpec, "AIAssistant.Toolsets.BlueprintToolsets.BlueprintDslToolset.Flip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter | EAutomationTestFlags::CriticalPriority)
END_DEFINE_SPEC(FBlueprintDslFlipSpec)

void FBlueprintDslFlipSpec::Define()
{
	It(TEXT("registers the C++ DSL toolset exactly when the CVar is on"), [this]()
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(EnableDslCVar);
		if (!TestNotNull(TEXT("the CVar exists"), Variable))
		{
			return;
		}
		check(Variable);
		TestEqual(TEXT("registration follows the CVar"),
			UToolsetRegistry::IsToolsetClassRegistered(UBlueprintDslToolset::StaticClass()), Variable->GetBool());
	});

	It(TEXT("keeps the Python DSL registered next to the C++ one"), [this]()
	{
		// Skipped where the Python toolsets did not load.
		if (!UToolsetRegistry::IsToolsetRegistered(TEXT("editor_toolset.toolsets.blueprint_diff.BlueprintDiffTools")))
		{
			AddInfo(TEXT("Python toolsets are not loaded; skipping"));
			return;
		}
		TestTrue(TEXT("the Python DSL is registered"), UToolsetRegistry::IsToolsetRegistered(TEXT("editor_toolset.toolsets.blueprint.BlueprintDslTools")));
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(EnableDslCVar);
		TestEqual(TEXT("the C++ DSL is registered exactly when the CVar is on"),
			UToolsetRegistry::IsToolsetRegistered(TEXT("BlueprintToolsets.BlueprintDslToolset")), Variable && Variable->GetBool());
	});

	It(TEXT("is hidden from a restricted provider and visible to an unrestricted one"), [this]()
	{
		UBlueprintDslFlipTestPermissionProvider* Provider = NewObject<UBlueprintDslFlipTestPermissionProvider>(GetTransientPackage());
		const UBlueprintDslToolset* Toolset = GetDefault<UBlueprintDslToolset>();

		Provider->bRestricted = false;
		TestFalse(TEXT("visible when unrestricted"), Toolset->IsToolsetHidden_Implementation(Provider));
		Provider->bRestricted = true;
		TestTrue(TEXT("hidden when restricted"), Toolset->IsToolsetHidden_Implementation(Provider));
	});
}

} // namespace BlueprintDslFlipTestScope

#endif // WITH_DEV_AUTOMATION_TESTS

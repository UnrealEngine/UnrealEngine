// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Assembly/CharacterEditAssemblyTool.h"
#include "Containers/Array.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditAssemblyToolRunWithoutCollectionTest,
	"CharacterCreationTools.Assembly.RunWithoutCollection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditAssemblyToolRunWithoutCollectionTest::RunTest(const FString& Parameters)
{
	AddExpectedMessage(TEXT("could not derive a pipeline base class"), EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessage(TEXT("RunPipeline: "), EAutomationExpectedMessageFlags::Contains, 1);

	const TStrongObjectPtr<UCharacterEditAssemblyTool> Tool(NewObject<UCharacterEditAssemblyTool>());
	UCharacterEditAssemblyTool::FInitParams InitParams;
	InitParams.CharacterName = TEXT("RunWithoutCollectionTestCharacter");
	InitParams.ToolName = TEXT("Assembly");
	Tool->Initialize(InitParams);

	FText ExpectedReason;
	const bool bCanRun = Tool->CanRunPipeline(ExpectedReason);
	if (!TestFalse(TEXT("A tool without a Collection reports that it cannot run"), bCanRun))
	{
		return true;
	}

	TOptional<FCharacterAssemblyResult> Result;
	UCharacterEditAssemblyTool::FRunPipelineParams Params;
	Params.UnpackFolderPath = TEXT("/Game/CharacterEditAssemblyToolTests");
	Tool->RunPipeline(Params, UCharacterEditAssemblyTool::FOnRunPipelineComplete::CreateLambda(
		[&Result](const FCharacterAssemblyResult& InResult)
		{
			Result = InResult;
		}));

	if (!TestTrue(TEXT("RunPipeline completes"), Result.IsSet()))
	{
		return true;
	}
	TestFalse(TEXT("The run does not succeed"), Result->bSucceeded);
	TestTrue(TEXT("The result gives the reason the tool cannot run"), !ExpectedReason.IsEmpty() && Result->Errors.Contains(ExpectedReason.ToString()));
	TestTrue(TEXT("The result names no Blueprint and no assets"), Result->Blueprint.IsEmpty() && Result->Assets.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterEditAssemblyToolEngineDestinationTest,
	"CharacterCreationTools.Assembly.EngineDestinationRefused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterEditAssemblyToolEngineDestinationTest::RunTest(const FString& Parameters)
{
	const TArray<TSharedRef<IPlugin>> ContentPlugins = IPluginManager::Get().GetEnabledPluginsWithContent();
	const TSharedRef<IPlugin>* EnginePlugin = ContentPlugins.FindByPredicate([](const TSharedRef<IPlugin>& InPlugin)
	{
		return InPlugin->GetLoadedFrom() == EPluginLoadedFrom::Engine && FPackageName::MountPointExists(InPlugin->GetMountedAssetPath());
	});
	if (!TestNotNull(TEXT("An engine plugin with mounted content is enabled"), EnginePlugin))
	{
		return true;
	}

	const FString EnginePluginDestination = (*EnginePlugin)->GetMountedAssetPath() / TEXT("CharacterEditAssemblyToolTests");
	for (const FString& Destination : { FString(TEXT("/Engine/CharacterEditAssemblyToolTests")), EnginePluginDestination })
	{
		FText Reason;
		const bool bIsValid = UCharacterEditAssemblyTool::IsValidUnpackRoot(EMetaHumanCharacterUnpackPathMode::Absolute, Destination, Reason);
		TestFalse(FString::Printf(TEXT("A destination in engine content is refused: %s"), *Destination), bIsValid);
		TestTrue(FString::Printf(TEXT("The refusal names the destination: %s"), *Destination), Reason.ToString().Contains(Destination));
	}

	TArray<FString> ProjectDestinations = { TEXT("/Game/CharacterEditAssemblyToolTests") };
	const TSharedRef<IPlugin>* ProjectPlugin = ContentPlugins.FindByPredicate([](const TSharedRef<IPlugin>& InPlugin)
	{
		return InPlugin->GetLoadedFrom() == EPluginLoadedFrom::Project && FPackageName::MountPointExists(InPlugin->GetMountedAssetPath());
	});
	if (ProjectPlugin)
	{
		ProjectDestinations.Add((*ProjectPlugin)->GetMountedAssetPath() / TEXT("CharacterEditAssemblyToolTests"));
	}
	else
	{
		AddInfo(TEXT("No project plugin with mounted content is enabled, so only /Game is checked as a project destination."));
	}
	for (const FString& Destination : ProjectDestinations)
	{
		FText Reason;
		const bool bIsValid = UCharacterEditAssemblyTool::IsValidUnpackRoot(EMetaHumanCharacterUnpackPathMode::Absolute, Destination, Reason);
		TestTrue(FString::Printf(TEXT("A destination in the project is accepted: %s (%s)"), *Destination, *Reason.ToString()), bIsValid);
	}
	return true;
}

#endif

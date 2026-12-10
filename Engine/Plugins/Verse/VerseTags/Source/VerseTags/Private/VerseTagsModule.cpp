// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVerseTagsModule.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "VerseTagsLogging.h"
#include "TagRegistrationHandler.h"
#include "HAL/IConsoleManager.h"

#include "VerseTags.Tags.gen.h"
#include "Simulation.Tags.tag_type_info.gen.h"
#include "Simulation.Tags.tag_type_info_container.gen.h"
#include "Simulation.Tags.tag_view.gen.h"

#include "VerseTags.Tags.gen.ipp"
#include "Simulation.Tags.tag_view.gen.ipp"

class FVerseTagsModule : public IVerseTagsModule
{
public:

	/** IModuleInterface implementation */
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

#if WITH_EDITOR
	virtual UTagRegistrationHandler* GetTagRegistrationHandler() override { return TagRegistrationHandler.Get(); }
#endif // #if WITH_EDITOR

private:

#if WITH_EDITOR
	TWeakObjectPtr<UTagRegistrationHandler> TagRegistrationHandler;
#endif // #if WITH_EDITOR
};

void FVerseTagsModule::StartupModule()
{
	VERSETAGS_LOGF(Verbose, "VerseTags: StartupModule");

#if WITH_EDITOR
	ensure(!TagRegistrationHandler.IsValid());
	TagRegistrationHandler = NewObject<UTagRegistrationHandler>(GetTransientPackage(), NAME_None);
	TagRegistrationHandler->AddToRoot();
	TagRegistrationHandler->Initialize();
#endif //#if WITH_EDITOR
}

void FVerseTagsModule::ShutdownModule()
{
	VERSETAGS_LOGF(Verbose, "VerseTags: ShutdownModule");

#if WITH_EDITOR
	// Protect against edge cases where manager may have been destroyed externally (e.g. shutdown executable flow)
	if (TagRegistrationHandler.IsValid())
	{
		TagRegistrationHandler->Shutdown();
		TagRegistrationHandler->RemoveFromRoot();
		TagRegistrationHandler = nullptr;
	}
#endif //#if WITH_EDITOR
}

IVerseTagsModule& IVerseTagsModule::Get()
{
	return FModuleManager::GetModuleChecked<IVerseTagsModule>(TEXT("VerseTags"));
}

#if WITH_EDITOR
UTagRegistrationHandler* IVerseTagsModule::GetTagRegistrationHandler()
{
	return nullptr;
}
#endif //#if WITH_EDITOR

IMPLEMENT_MODULE(FVerseTagsModule, VerseTags)

#if WITH_EDITOR
static FAutoConsoleCommand VerseGatherAndRegisterAllTags(
	TEXT("Verse.Tags.GatherAndRegisterAllTags"),
	TEXT(""),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.Num() != 0)
			{
				UE_LOGF(LogTemp, Warning, "This command does not take any arguments");
				return;
			}

			if (FVerseTagsModule* Module = FModuleManager::GetModulePtr<FVerseTagsModule>("VerseTags"))
			{
				if (UTagRegistrationHandler* TagRegistrationHandler = Module->GetTagRegistrationHandler())
				{
					TagRegistrationHandler->GatherAndRegisterTags();
				}
			}
		})
);
#endif //#if WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleManager.h"
#include "WorkspaceMenuStructureModule.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/SSlateGallery.h"
#include "WorkspaceMenuStructure.h"

#define LOCTEXT_NAMESPACE "TedsStylingModule"


namespace TedsStylingModule::Private
{
	FName SlateGalleryTabName = TEXT("Slate Gallery");
	
	static FAutoConsoleCommand RegisterStylesCommand
		(
			TEXT("TEDS.UI.OpenSlateGallery"),
			TEXT("Display the Slate Gallery displaying all styles in TEDS"),
			FConsoleCommandDelegate::CreateLambda([]()
			{
				FGlobalTabmanager::Get()->TryInvokeTab(SlateGalleryTabName);
			})
		);
}

class FTedsStylingModule : public IModuleInterface, public FGCObject
{
public:
	~FTedsStylingModule() override = default;

	//
	// IModuleInterface
	//
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	//
	// FGCObject
	//
	
	void AddReferencedObjects(FReferenceCollector& Collector) override;
	FString GetReferencerName() const override;
	
	TSharedRef<SDockTab> OpenSlateGallery(const FSpawnTabArgs& Args);
};


TSharedRef<SDockTab> FTedsStylingModule::OpenSlateGallery(const FSpawnTabArgs& Args)
{
	TSharedRef<SDockTab> Tab =  SNew(SDockTab)
		.TabRole(ETabRole::MajorTab);

	Tab->SetContent(SNew(SSlateGallery, Tab, Args.GetOwnerWindow()));

	return Tab;
}

void FTedsStylingModule::StartupModule()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		TedsStylingModule::Private::SlateGalleryTabName,
		FOnSpawnTab::CreateRaw(this, &FTedsStylingModule::OpenSlateGallery))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory())
		.SetDisplayName(LOCTEXT("SlateGalleryTabName", "Slate Gallery"))
		.SetAutoGenerateMenuEntry(false)
		.SetTooltipText(LOCTEXT("SlateGalleryTooltipName", "Opens the Slate Gallery"))
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Debug"));
}

void FTedsStylingModule::ShutdownModule()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TedsStylingModule::Private::SlateGalleryTabName);
	}
}

void FTedsStylingModule::AddReferencedObjects(FReferenceCollector& Collector)
{
	
}

FString FTedsStylingModule::GetReferencerName() const
{
	return TEXT("TEDS: Editor Data Storage Styling Module");
}

IMPLEMENT_MODULE(FTedsStylingModule, TedsStyling)

#undef LOCTEXT_NAMESPACE
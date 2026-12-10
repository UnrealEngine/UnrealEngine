// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimParityPoseReplay.h"
#include "AnimParityTraceModule.h"
#include "AnimParityTrack.h"
#include "Features/IModularFeatures.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "SAnimParitySetupPanel.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "AnimParityEditor"

namespace UE::AnimParity::Editor
{

namespace Private
{
	const FName SetupTabName("AnimParitySetup");

	TSharedRef<SDockTab> SpawnSetupTab(const FSpawnTabArgs& InArgs, TSharedRef<FAnimParityScrubState> InScrubState)
	{
		return SNew(SDockTab)
			.TabRole(ETabRole::NomadTab)
			[
				SNew(SAnimParitySetupPanel, InScrubState)
			];
	}
}

class FAnimParityEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
		IModularFeatures::Get().RegisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &TrackCreator);
		IModularFeatures::Get().RegisterModularFeature(IRewindDebuggerExtension::ModularFeatureName, &PoseReplay);

		static const FName IconStyleName("ClassIcon.SkeletalMeshComponent");
		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(Private::SetupTabName, FOnSpawnTab::CreateStatic(&Private::SpawnSetupTab, ScrubState))
			.SetDisplayName(LOCTEXT("SetupTabTitle", "Anim Parity"))
			.SetTooltipText(LOCTEXT("SetupTabTooltip", "Compare two animation systems on any actor in the running play session."))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetDeveloperToolsDebugCategory())
			.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), IconStyleName));
	}

	virtual void ShutdownModule() override
	{
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(Private::SetupTabName);
		}
		IModularFeatures::Get().UnregisterModularFeature(IRewindDebuggerExtension::ModularFeatureName, &PoseReplay);
		IModularFeatures::Get().UnregisterModularFeature(RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, &TrackCreator);
		IModularFeatures::Get().UnregisterModularFeature(TraceServices::ModuleFeatureName, &TraceModule);
	}

private:
	// Shared by the bone table, which writes the selection, and the scrub drawing, which reads it.
	TSharedRef<FAnimParityScrubState> ScrubState = MakeShared<FAnimParityScrubState>();
	FAnimParityTraceModule TraceModule;
	FAnimParityTrackCreator TrackCreator{ ScrubState };
	FAnimParityPoseReplay PoseReplay{ ScrubState };
};

} // namespace UE::AnimParity::Editor

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::AnimParity::Editor::FAnimParityEditorModule, AnimParityEditor)

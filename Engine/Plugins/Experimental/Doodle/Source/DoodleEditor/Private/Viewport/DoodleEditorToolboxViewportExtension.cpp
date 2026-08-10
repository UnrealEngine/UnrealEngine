// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorToolboxViewportExtension.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorSettings.h"
#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorToolboxNames.h"
#include "ImageCore.h"
#include "Misc/DoodleEditorCaptureFunctions.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

// Entry name for the viewport scene capture
const FLazyName ViewportCaptureEntryName = "DoodleEditor.ViewportCapture";

} // Anonymous namespace
} // Private

void FToolboxViewportExtension::Startup()
{
	AddToolboxExtension();
}

void FToolboxViewportExtension::ShutDown()
{
	RemoveToolboxExtension();
}

void FToolboxViewportExtension::AddToolboxExtension()
{
	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ensure(ToolMenus))
	{
		return;
	}

	UToolMenu* const Toolbox = ToolMenus->ExtendMenu(ToolboxName);
	if (!Toolbox)
	{
		return;
	}

	FToolMenuSection& Section = Toolbox->FindOrAddSection(MiscSectionName);
	Section.AddDynamicEntry(Private::ViewportCaptureEntryName, FNewToolMenuSectionDelegate::CreateSPLambda(this,
		[this](FToolMenuSection& InSection)
		{
			const UDoodleEditorToolboxContext* const Context = InSection.FindContext<UDoodleEditorToolboxContext>();

			// Only extend if the context was created for viewport toolbar
			if (Context && Context->FindCanvasContext<UUnrealEdViewportToolbarContext>())
			{
				const TSharedPtr<FUICommandInfo>& Capture = FEditorCommands::Get().CaptureScene;

				// TODO: If hotkeys are needed, make a command list to append to the doodle command list
				InSection.AddEntry(FToolMenuEntry::InitToolBarButton(Capture->GetCommandName()
					, FUIAction(
						FExecuteAction::CreateLambda([ContextWeak = TWeakObjectPtr<const UDoodleEditorToolboxContext>(Context)]()
						{
							const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>();
							check(Settings);
							CaptureScene(ContextWeak.Get(),
								[Settings](FImageView InSceneImage)
								{
									ExportSceneImage(InSceneImage,
										{
											.bOutputAsset    = Settings->ShouldCaptureOutputAsset(),
											.bOutputPng      = Settings->ShouldCaptureOutputPng(),
											.OutputAssetPath = Settings->GetCaptureAssetOutputPath(),
											.OutputPngPath   = Settings->GetCapturePngOutputPath(),
										});
								},
								{
									.bIncludeContext = Settings->ShouldIncludeContextInCapture(),
								});
						}),
						FCanExecuteAction::CreateLambda([]()
						{
							const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>();
							return Settings && (Settings->ShouldCaptureOutputAsset() || Settings->ShouldCaptureOutputPng());
						}))
					, Capture->GetLabel()
					, Capture->GetDescription()
					, Capture->GetIcon()));
			}
		}));
}

void FToolboxViewportExtension::RemoveToolboxExtension()
{
	if (UToolMenus* const ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->RemoveEntry(ToolboxName, MiscSectionName, Private::ViewportCaptureEntryName);
	}
}

} // UE::Doodle

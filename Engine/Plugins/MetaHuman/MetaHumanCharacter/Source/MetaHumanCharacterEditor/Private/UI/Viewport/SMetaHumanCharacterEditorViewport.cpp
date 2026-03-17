// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorViewport.h"

#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanCharacterEditorLog.h"
#include "SMetaHumanCharacterEditorViewportToolBar.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorSettings.h"

#include "EditorViewportCommands.h"
#include "BufferVisualizationMenuCommands.h"
#include "NaniteVisualizationMenuCommands.h"
#include "LumenVisualizationMenuCommands.h"
#include "SubstrateVisualizationMenuCommands.h"
#include "VirtualShadowMapVisualizationMenuCommands.h"
#include "GroomVisualizationMenuCommands.h"
#include "GroomVisualizationData.h"
#include "VirtualTextureVisualizationMenuCommands.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SSlider.h"
#include "SViewportToolBar.h"
#include "SEditorViewportToolBarButton.h"
#include "UI/Viewport/SMetaHumanCharacterEditorViewportAnimationBar.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ToolMenus.h"
#include "RenderUtils.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorViewport"

TSharedPtr<SWidget> SMetaHumanCharacterEditorViewport::BuildViewportToolbar()
{
	// Register the viewport toolbar if another viewport hasn't already (it's shared).
	const FName ViewportToolbarName = "MetaHumanCharacterEditorViewport.ViewportToolbar";

	if (!UToolMenus::Get()->IsMenuRegistered(ViewportToolbarName))
	{
		UToolMenu* const ViewportToolbarMenu = UToolMenus::Get()->RegisterMenu(
			ViewportToolbarName, NAME_None /* parent */, EMultiBoxType::SlimHorizontalToolBar
		);

		//ViewportToolbarMenu->SetStyleSet(&FLevelEditorStyle::Get());
		ViewportToolbarMenu->StyleName = "ViewportToolbar";
		ViewportToolbarMenu->bSeparateSections = false;

		// Add the left-aligned part of the viewport toolbar.
		{
			FToolMenuSection& LeftSection = ViewportToolbarMenu->AddSection("Left");
		}

		// Add the right-aligned part of the viewport toolbar.
		{
		// TODO: Switch to AddSubmenu calls because we don't need dynamic entries for no reason
			FToolMenuSection& RightSection = ViewportToolbarMenu->AddSection("Right");
			RightSection.Alignment = EToolMenuSectionAlign::Last;
			RightSection.AddEntry(CreatePreviewMaterialSubmenu());
			RightSection.AddEntry(CreateEnvironmentSubmenu());
			RightSection.AddEntry(CreateCameraSelectionSubmenu());
			RightSection.AddEntry(CreateLODSubmenu());
			RightSection.AddEntry(CreateRenderingQualitySubmenu());
			RightSection.AddEntry(CreateViewModesSubmenu());
			RightSection.AddEntry(CreateDebugSubmenu());
			RightSection.AddEntry(CreateViewportOverlayToggle());
		}
	}

	FToolMenuContext ViewportToolbarContext;
	{
		ViewportToolbarContext.AppendCommandList(GetCommandList());

		// Add the UnrealEd viewport toolbar context.
		{
			UUnrealEdViewportToolbarContext* const ContextObject = NewObject<UUnrealEdViewportToolbarContext>();
			ContextObject->Viewport = SharedThis(this);
			ViewportToolbarContext.AddObject(ContextObject);
		}
	}

	return UToolMenus::Get()->GenerateWidget(ViewportToolbarName, ViewportToolbarContext);
}

TSharedRef<FMetaHumanCharacterViewportClient> SMetaHumanCharacterEditorViewport::GetMetaHumanCharacterEditorViewportClient() const
{
	return StaticCastSharedPtr<FMetaHumanCharacterViewportClient>(Client).ToSharedRef();
}

void SMetaHumanCharacterEditorViewport::BindCommands()
{
 	const FMetaHumanCharacterEditorViewportToolbarCommands& Commands = FMetaHumanCharacterEditorViewportToolbarCommands::Get();

	CommandList->MapAction(
		Commands.FocusFace,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Face),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsCameraFrameChecked, EMetaHumanCharacterCameraFrame::Face)
	);
	CommandList->MapAction(
		Commands.FocusBody,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Body),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsCameraFrameChecked, EMetaHumanCharacterCameraFrame::Body)
	);
	CommandList->MapAction(
		Commands.FocusFar,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Far),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsCameraFrameChecked, EMetaHumanCharacterCameraFrame::Far)
	);
	CommandList->MapAction(
		Commands.FocusHands,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Hands),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsCameraFrameChecked, EMetaHumanCharacterCameraFrame::Hands)
	);
	CommandList->MapAction(
		Commands.FocusFeet,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Feet),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsCameraFrameChecked, EMetaHumanCharacterCameraFrame::Feet)
	);


	SAssetEditorViewport::BindCommands();

	TSharedRef<FEditorViewportClient> ClientRef = Client.ToSharedRef();
	FBufferVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	FNaniteVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	FLumenVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	if (Substrate::IsSubstrateEnabled())
	{
		FSubstrateVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	}
	if (IsGroomEnabled())
	{
		FGroomVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	}
	FVirtualShadowMapVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	if (GetDefault<UMetaHumanCharacterEditorSettings>()->ShouldUseVirtualTextures())
	{
		FVirtualTextureVisualizationMenuCommands::Get().BindCommands(*CommandList, ClientRef);
	}
}


void SMetaHumanCharacterEditorViewport::FocusOnFrame(EMetaHumanCharacterCameraFrame FrameToFocus)
{
	GetMetaHumanCharacterEditorViewportClient()->FocusOnSelectedFrame(FrameToFocus, /*bInRotate*/ true);
}



bool SMetaHumanCharacterEditorViewport::IsCameraFrameChecked(EMetaHumanCharacterCameraFrame Frame) const
{
	if (UMetaHumanCharacter* Character = GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
	{
		return Character->ViewportSettings.CameraFrame == Frame;
	}

	return false;
}

#undef LOCTEXT_NAMESPACE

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
		Commands.PerspectiveProjection,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::SetProjectionPerspective),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Perspective)
	);

	CommandList->MapAction(
		Commands.OrthographicProjection,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::SetProjectionOrthographic),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Orthographic)
	);

	CommandList->MapAction(
		Commands.FocusFace,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Face),
		FCanExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Perspective)
	);
	CommandList->MapAction(
		Commands.FocusBody,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Body),
		FCanExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Perspective)
	);
	CommandList->MapAction(
		Commands.FocusFar,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Far),
		FCanExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Perspective)
	);
	CommandList->MapAction(
		Commands.FocusHands,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Hands),
		FCanExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Perspective)
	);
	CommandList->MapAction(
		Commands.FocusFeet,
		FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::FocusOnFrame, EMetaHumanCharacterCameraFrame::Feet),
		FCanExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Perspective)
	);

	auto MapOrtho = [&](TSharedPtr<FUICommandInfo> Cmd, EMetaHumanCharacterCameraOrthoView View)
		{
			CommandList->MapAction(
				Cmd,
				FExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::SetOrthoView, View),
				FCanExecuteAction::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsProjectionChecked, EMetaHumanCharacterProjectionMode::Orthographic),
				FIsActionChecked::CreateSP(this, &SMetaHumanCharacterEditorViewport::IsOrthoViewChecked, View)
			);
		};

	MapOrtho(Commands.OrthoTop, EMetaHumanCharacterCameraOrthoView::Top);
	MapOrtho(Commands.OrthoBottom, EMetaHumanCharacterCameraOrthoView::Bottom);
	MapOrtho(Commands.OrthoLeft, EMetaHumanCharacterCameraOrthoView::Left);
	MapOrtho(Commands.OrthoRight, EMetaHumanCharacterCameraOrthoView::Right);
	MapOrtho(Commands.OrthoFront, EMetaHumanCharacterCameraOrthoView::Front);
	MapOrtho(Commands.OrthoBack, EMetaHumanCharacterCameraOrthoView::Back);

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

void SMetaHumanCharacterEditorViewport::SetProjectionPerspective()
{
	GetMetaHumanCharacterEditorViewportClient()->SwitchProjection(EMetaHumanCharacterProjectionMode::Perspective);
}

void SMetaHumanCharacterEditorViewport::SetProjectionOrthographic()
{
	GetMetaHumanCharacterEditorViewportClient()->SwitchProjection(EMetaHumanCharacterProjectionMode::Orthographic);
}

void SMetaHumanCharacterEditorViewport::FocusOnFrame(EMetaHumanCharacterCameraFrame FrameToFocus)
{
	GetMetaHumanCharacterEditorViewportClient()->FocusOnSelectedFrame(FrameToFocus, /*bInRotate*/ true);
}

void SMetaHumanCharacterEditorViewport::SetOrthoView(EMetaHumanCharacterCameraOrthoView OrthoView)
{
	GetMetaHumanCharacterEditorViewportClient()->SetOrthoView(OrthoView);
}

bool SMetaHumanCharacterEditorViewport::IsProjectionChecked(EMetaHumanCharacterProjectionMode Mode) const
{
	if (UMetaHumanCharacter* Character = GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
	{
		return Character->ViewportSettings.CameraMode == Mode;
	}

	return false;
}

bool SMetaHumanCharacterEditorViewport::IsOrthoViewChecked(EMetaHumanCharacterCameraOrthoView View) const
{
	if (UMetaHumanCharacter* Character = GetMetaHumanCharacterEditorViewportClient()->WeakCharacter.Get())
	{
		return Character->ViewportSettings.OrthoView == View;
	}

	return false;
}

#undef LOCTEXT_NAMESPACE

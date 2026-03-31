// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorViewport.h"

#include "Brushes/SlateNoResource.h"
#include "BufferVisualizationMenuCommands.h"
#include "EditorViewportCommands.h"
#include "Engine/TextureRenderTarget2D.h"
#include "LumenVisualizationMenuCommands.h"
#include "GroomVisualizationMenuCommands.h"
#include "GroomVisualizationData.h"
#include "MetaHumanCharacterEditorViewportClient.h"
#include "MetaHumanCharacterEditorLog.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActor.h"
#include "MetaHumanCharacterEditorCommands.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "NaniteVisualizationMenuCommands.h"
#include "SEditorViewportToolBarButton.h"
#include "SMetaHumanCharacterEditorViewportToolBar.h"
#include "SMetaHumanOverlayWidget.h"
#include "STrackerImageViewer.h"
#include "SViewportToolBar.h"
#include "SubstrateVisualizationMenuCommands.h"
#include "RenderUtils.h"
#include "ToolMenus.h"
#include "UI/Viewport/SMetaHumanCharacterEditorViewportAnimationBar.h"
#include "UI/Viewport/SMetaHumanCharacterEditor2DViewportOverlay.h"
#include "UI/Widgets/SMetaHumanCharacterEditorTileView.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "VirtualShadowMapVisualizationMenuCommands.h"
#include "VirtualTextureVisualizationMenuCommands.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorViewport"

void SMetaHumanCharacterEditorViewport::Construct(const FArguments& InArgs, const FAssetEditorViewportConstructionArgs& InViewportConstructionArgs)
{
	TSharedPtr<FMetaHumanCharacterViewportClient> ViewportClient = StaticCastSharedPtr<FMetaHumanCharacterViewportClient>(InArgs._EditorViewportClient);
	check(ViewportClient.IsValid());

	TrackerImageViewerBrush = MakeShared<FSlateBrush>();

	// Needs to be created before the call to SetEditorViewportWidget
	SAssignNew(TrackerImageViewer, SMetaHumanOverlayWidget<STrackerImageViewer>)
		.ShouldDrawCurves(true)
		.ShouldDrawPoints(this, &SMetaHumanCharacterEditorViewport::ShouldDrawTrackingPoints);

	const bool bManagedTextures = false;
	TrackerImageViewer->Setup(bManagedTextures);
	TrackerImageViewer->OnInvalidate().AddLambda([this]
		{
			if (Client.IsValid())
			{
				Client->Invalidate();
			}
		});
	TrackerImageViewer->SetNavigationMode(EABImageNavigationMode::TwoD);
	TrackerImageViewer->SetVisibility(EVisibility::Hidden);

	// Give the viewport client a reference to the viewport as we
	// can't pass it in the constructor due to restrictions on FBaseAssetToolkit
	ViewportClient->SetViewportWidget(SharedThis(this));

	SAssetEditorViewport::Construct(SAssetEditorViewport::FArguments()
		.EditorViewportClient(InArgs._EditorViewportClient),
		InViewportConstructionArgs);
}

TSharedRef<FMetaHumanCharacterViewportClient> SMetaHumanCharacterEditorViewport::GetMetaHumanCharacterEditorViewportClient() const
{
	return StaticCastSharedPtr<FMetaHumanCharacterViewportClient>(Client).ToSharedRef();
}

TSharedRef<SMetaHumanOverlayWidget<STrackerImageViewer>> SMetaHumanCharacterEditorViewport::GetTrackerImageViewer() const
{
	return TrackerImageViewer.ToSharedRef();
}

void SMetaHumanCharacterEditorViewport::SetTrackerImageTexture(UTextureRenderTarget2D* InTexture)
{
	if (TrackerImageViewer.IsValid() && TrackerImageViewerBrush.IsValid() && InTexture)
	{
		const FIntPoint TextureSize(InTexture->SizeX, InTexture->SizeY);

		TrackerImageViewerBrush->SetResourceObject(InTexture);
		TrackerImageViewerBrush->ImageSize = FVector2D(InTexture->SizeX, InTexture->SizeY);
		TrackerImageViewerBrush->DrawAs = ESlateBrushDrawType::Image;

		TrackerImageViewer->SetTextures(InTexture, nullptr);
		TrackerImageViewer->SetTrackerImageSize(TextureSize);
	}
}

void SMetaHumanCharacterEditorViewport::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SAssetEditorViewport::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);

	if (ViewportWidget.IsValid())
	{
		const FGeometry& ViewportWidgetGeometry = ViewportWidget->GetCachedGeometry();
		if (ViewportWidgetGeometry != CurrentViewportGeometry)
		{
			bool UpdateGeometry = ViewportWidgetGeometry.GetLocalSize() != CurrentViewportGeometry.GetLocalSize();
			CurrentViewportGeometry = ViewportWidgetGeometry;

			const FVector2D& ViewportSize = ViewportWidgetGeometry.GetLocalSize();
			if (UpdateGeometry && ViewportSize != FVector2D::ZeroVector)
			{
				GetTrackerImageViewer()->ResetView();
			}

			OnViewportSizeChangedDelegate.ExecuteIfBound(ViewportSize);
		}
	}
}

void SMetaHumanCharacterEditorViewport::PopulateViewportOverlays(TSharedRef<SOverlay> InOverlay)
{
	InOverlay->AddSlot()
		[
			TrackerImageViewer.ToSharedRef()
		];

	InOverlay->AddSlot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(32.f)
		[
			SNew(SMetaHumanCharacterEditor2DViewportOverlay)
			.ImageBrush(this, &SMetaHumanCharacterEditorViewport::GetTrackerImageBrush)
			.OnMouseButtonDown(this, &SMetaHumanCharacterEditorViewport::On2DViewportModeOverlayClicked)
			.Visibility(this, &SMetaHumanCharacterEditorViewport::Get2DViewportModeOverlayVisibility)
		];
}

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
			LeftSection.Alignment = EToolMenuSectionAlign::First;
			LeftSection.AddEntry(Create3DViewToggle());
			LeftSection.AddEntry(Create2DViewFacialTracingToggle());
			LeftSection.AddEntry(Create2DViewOverlayVisibilityToggle());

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

const FSlateBrush* SMetaHumanCharacterEditorViewport::GetTrackerImageBrush() const
{
	return TrackerImageViewerBrush.Get();
}

EVisibility SMetaHumanCharacterEditorViewport::Get2DViewportModeOverlayVisibility() const
{
	const bool bIsVisible = 
		bIs2DViewOverlayEnabled &&
		TrackerImageViewer.IsValid() && 
		TrackerImageViewer->ContainsData() &&
		TrackerImageViewer->GetVisibility() == EVisibility::Hidden;

	return bIsVisible ? EVisibility::Visible : EVisibility::Hidden;
}

FReply SMetaHumanCharacterEditorViewport::On2DViewportModeOverlayClicked(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) const
{
	if (TrackerImageViewer.IsValid() && TrackerImageViewer->GetVisibility() == EVisibility::Hidden)
	{
		TrackerImageViewer->SetVisibility(EVisibility::Visible);
		TrackerImageViewer->ResetView();

		constexpr bool bIsTrackerVisible = true;
		OnTrackerImageVisibilityChangedDelegate.ExecuteIfBound(bIsTrackerVisible);
	}

	return FReply::Handled();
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

bool SMetaHumanCharacterEditorViewport::ShouldDrawTrackingPoints() const
{
	return OnShouldDrawTrackingPointsDelegate.IsBound() && OnShouldDrawTrackingPointsDelegate.Execute();
}

bool SMetaHumanCharacterEditorViewport::IsViewportModeVisible() const
{
	return IsViewportModeVisibleAttribute.IsSet() && IsViewportModeVisibleAttribute.IsBound() && IsViewportModeVisibleAttribute.Get();
}

#undef LOCTEXT_NAMESPACE

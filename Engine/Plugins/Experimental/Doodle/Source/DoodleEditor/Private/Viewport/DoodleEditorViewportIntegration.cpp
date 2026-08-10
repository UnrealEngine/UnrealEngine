// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorViewportIntegration.h"
#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "DoodleEditorCommands.h"
#include "DoodleView.h"
#include "EditorViewportClient.h"
#include "Engine/EngineTypes.h"
#include "SEditorViewport.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "Widgets/SDoodleEditorCanvas.h"

#define LOCTEXT_NAMESPACE "DoodleEditorViewportIntegration"

namespace UE::Doodle
{
namespace Private
{
namespace
{

// Section name to add to the toolbar
const FLazyName ViewportDoodleSectionName = "DoodleSection";
const FLazyName ViewportDoodleEntryName = "DoodleEntry";

// Determines the size mode to use for the given viewport
ESizeMode GetViewportSizeMode(TWeakPtr<SEditorViewport> InViewportWeak)
{
	// TODO: Not yet covering the case when axis constraint is changed by bUseControllingActorViewInfo and ControllingActorAspectRatioAxisConstraint.
	// Also, other Viewports might have different axis constraint rules. But there's no generic way of knowing the axis constraint each SEditorViewport is using.
	const EAspectRatioAxisConstraint AxisConstraint = GetDefault<ULevelEditorViewportSettings>()->AspectRatioAxisConstraint;

	switch (AxisConstraint)
	{
	case AspectRatio_MaintainYFOV:
		return ESizeMode::FitHeight;

	case AspectRatio_MaintainXFOV:
		return ESizeMode::FitWidth;

	case AspectRatio_MajorAxisFOV:
		if (const TSharedPtr<SEditorViewport> Viewport = InViewportWeak.Pin())
		{
			if (const TSharedPtr<FEditorViewportClient> ViewportClient = Viewport->GetViewportClient())
			{
				FIntPoint ViewportOrigin = FIntPoint::ZeroValue;
				FIntPoint ViewportSize = FIntPoint::ZeroValue;

				ViewportClient->GetViewportDimensions(ViewportOrigin, ViewportSize);

				return ViewportSize.X > ViewportSize.Y
					? ESizeMode::FitWidth
					: ESizeMode::FitHeight;
			}
		}
		return ESizeMode::FitWidth;

	default:
		break;
	}

	ensureMsgf(0, TEXT("Unable to determine the Doodle Canvas size mode. Is there an unhandled AspectRatioAxisConstraint entry?"));
	return ESizeMode::Fit;
}

} // Anonymous namespace
} // Private

void FEditorViewportIntegration::AddExtension(FName InViewportToolbarName)
{
	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ensure(ToolMenus))
	{
		return;
	}

	UToolMenu* const ViewportToolbar = ToolMenus->ExtendMenu(InViewportToolbarName);
	if (!ViewportToolbar)
	{
		return;
	}

	FToolMenuSection& Section = ViewportToolbar->FindOrAddSection(Private::ViewportDoodleSectionName, LOCTEXT("SectionLabel", "Doodle"));
	Section.Alignment = EToolMenuSectionAlign::Last;
	Section.InsertPosition = FToolMenuInsert("Right", EToolMenuInsertType::Before);

	Section.AddDynamicEntry(Private::ViewportDoodleEntryName, FNewToolMenuSectionDelegate::CreateSPLambda(this,
		[this](FToolMenuSection& InSection)
		{
			if (UUnrealEdViewportToolbarContext* Context = InSection.FindContext<UUnrealEdViewportToolbarContext>())
			{
				FToolMenuEntry& Entry = InSection.AddMenuEntryWithCommandList(FEditorCommands::Get().ToggleOpenDoodleCanvas, MakeCommandList(Context));
				Entry.ToolBarData.LabelOverride = FText();
				Entry.StyleNameOverride = "ViewportToolbar.Raised";
			}
		}));
}

void FEditorViewportIntegration::RemoveExtension(FName InViewportToolbarName)
{
	if (UToolMenus* const ToolMenus = UToolMenus::TryGet())
	{
		if (UToolMenu* const ViewportToolbar = ToolMenus->ExtendMenu(InViewportToolbarName))
		{
			ViewportToolbar->RemoveSection(Private::ViewportDoodleSectionName);
		}
	}
}

void FEditorViewportIntegration::CloseAllActiveCanvases()
{
	const TArray<FActiveCanvas> ActiveCanvasesCopy = ActiveCanvases;
	for (const FActiveCanvas& ActiveCanvas : ActiveCanvasesCopy)
	{
		if (TSharedPtr<SEditorCanvas> CanvasWidget = ActiveCanvas.CanvasWeak.Pin())
		{
			CloseCanvas(ActiveCanvas.ViewportContext, CanvasWidget.ToSharedRef());	
		}
	}
	ActiveCanvases.Empty();
}

TSharedRef<FUICommandList> FEditorViewportIntegration::MakeCommandList(UUnrealEdViewportToolbarContext* InContext)
{
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();

	CommandList->MapAction(FEditorCommands::Get().ToggleOpenDoodleCanvas
		, FExecuteAction::CreateSP(this, &FEditorViewportIntegration::ToggleOpenCanvas, TWeakObjectPtr<UUnrealEdViewportToolbarContext>(InContext))
		, FCanExecuteAction()
		, FIsActionChecked::CreateSPLambda(this, [this, Context=FObjectKey(InContext)]()->bool
			{
				return !!FindActiveCanvas(Context);
			}));

	return CommandList;
}

void FEditorViewportIntegration::ToggleOpenCanvas(TWeakObjectPtr<UUnrealEdViewportToolbarContext> InContextWeak)
{
	UUnrealEdViewportToolbarContext* const Context = InContextWeak.Get();
	if (!Context)
	{
		return;
	}

	CleanupStaleActiveCanvases();

	if (const FActiveCanvas* ActiveCanvas = FindActiveCanvas(Context))
	{
		if (TSharedPtr<SEditorCanvas> CanvasWidget = ActiveCanvas->CanvasWeak.Pin())
		{
			CloseCanvas(ActiveCanvas->ViewportContext, CanvasWidget.ToSharedRef());
		}
	}
	else if (const TSharedPtr<SEditorViewport> Viewport = Context->Viewport.Pin())
	{
		const TSharedRef<SEditorCanvas> Canvas = SNew(SEditorCanvas)
			.ContextObjects({ Context })
			.SizeMode_Static(&Private::GetViewportSizeMode, TWeakPtr<SEditorViewport>(Viewport))
			.OnRequestExit(TDelegate<void(TSharedRef<SEditorCanvas>)>::CreateSPLambda(this,
				[this, ContextKey=FObjectKey(Context)](TSharedRef<SEditorCanvas> InCanvas)
				{
					CloseCanvas(ContextKey, InCanvas);
				}));

		ActiveCanvases.Add({
			.ViewportContext = Context,
			.ViewportWeak = Viewport,
			.CanvasWeak = Canvas,
		});

		constexpr int32 ZOrder = INDEX_NONE;
		Viewport->AddOverlayWidget(Canvas, ZOrder);
	}
}

const FEditorViewportIntegration::FActiveCanvas* FEditorViewportIntegration::FindActiveCanvas(FObjectKey InContext) const
{
	return Algo::FindBy(ActiveCanvases, InContext, &FActiveCanvas::ViewportContext);
}

void FEditorViewportIntegration::CloseCanvas(FObjectKey InContext, TSharedRef<SEditorCanvas> InCanvas)
{
	const int32 ActiveCanvasIndex = Algo::IndexOfBy(ActiveCanvases, InContext, &FActiveCanvas::ViewportContext);
	if (ActiveCanvasIndex == INDEX_NONE)
	{
		return;
	}

	const FActiveCanvas& ActiveCanvas = ActiveCanvases[ActiveCanvasIndex];
	ensure(ActiveCanvas.CanvasWeak.HasSameObject(&InCanvas.Get()));

	if (TSharedPtr<SEditorViewport> EditorViewport = ActiveCanvas.ViewportWeak.Pin())
	{
		EditorViewport->RemoveOverlayWidget(InCanvas);
	}

	ActiveCanvases.RemoveAt(ActiveCanvasIndex);
}

void FEditorViewportIntegration::CleanupStaleActiveCanvases()
{
	ActiveCanvases.RemoveAll(
		[](const FActiveCanvas& InActiveCanvas)
		{
			return !InActiveCanvas.ViewportWeak.IsValid() || !InActiveCanvas.CanvasWeak.IsValid();
		});
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorViewportIntegration.h"
#include "Algo/Contains.h"
#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorViewportCanvasContext.h"
#include "DoodleView.h"
#include "EditorViewportClient.h"
#include "Engine/EngineTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "SEditorViewport.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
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

// Viewport toolbars that should not be extended with the doodle entry
const FLazyName DisallowedViewportToolbarNames[] =
{
	"LevelEditor.PIEViewportToolbar",
	"MaterialEditor.ViewportToolbar",
};

// Returns true if the given toolbar menu name is a viewport toolbar that is allowed.
bool IsAllowedViewportToolbar(FName InMenuName, const FToolMenuContext& InMenuContext)
{
	if (Algo::ContainsBy(DisallowedViewportToolbarNames, InMenuName, &FLazyName::Resolve))
	{
		return false;
	}

	if (!InMenuContext.FindContext<UUnrealEdViewportToolbarContext>())
	{
		return false;
	}

	const UToolMenu* const Menu = UToolMenus::Get()->FindMenu(InMenuName);
	return Menu && (Menu->MenuType == EMultiBoxType::ToolBar || Menu->MenuType == EMultiBoxType::SlimHorizontalToolBar);
}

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

void FEditorViewportIntegration::Register()
{
	UToolMenus* const ToolMenus = UToolMenus::Get();
	if (!ensure(ToolMenus) || PreGenerateWidgetHandle.IsValid())
	{
		return;
	}

	PreGenerateWidgetHandle = ToolMenus->OnPreGenerateWidget.AddSP(this, &FEditorViewportIntegration::OnPreGenerateMenuWidget);
}

void FEditorViewportIntegration::Unregister()
{
	if (UToolMenus* const ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->OnPreGenerateWidget.Remove(PreGenerateWidgetHandle);
	}
	PreGenerateWidgetHandle.Reset();

	for (const FName& ToolbarName : ExtendedToolbarNames)
	{
		RemoveExtension(ToolbarName);
	}
	ExtendedToolbarNames.Empty();
}

void FEditorViewportIntegration::OnPreGenerateMenuWidget(const FName InMenuName, const FToolMenuContext& InMenuContext)
{
	if (ExtendedToolbarNames.Contains(InMenuName) || !Private::IsAllowedViewportToolbar(InMenuName, InMenuContext))
	{
		return;
	}

	AddExtension(InMenuName);
	ExtendedToolbarNames.Add(InMenuName);
}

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
			CloseCanvas(ActiveCanvas.ViewportWeak.Pin(), CanvasWidget.ToSharedRef());
		}
	}
	ActiveCanvases.Empty();
	OwnedContexts.Empty();
}

TSharedPtr<SEditorCanvas> FEditorViewportIntegration::FindCanvas(TSharedPtr<const SEditorViewport> InEditorViewport) const
{
	if (const FActiveCanvas* ActiveCanvas = FindActiveCanvas(InEditorViewport))
	{
		return ActiveCanvas->CanvasWeak.Pin();
	}
	return nullptr;
}

TSharedPtr<SEditorCanvas> FEditorViewportIntegration::OpenCanvas(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (!InEditorViewport.IsValid())
	{
		return nullptr;
	}

	CleanupStaleActiveCanvases();

	if (const FActiveCanvas* ActiveCanvas = FindActiveCanvas(InEditorViewport))
	{
		return ActiveCanvas->CanvasWeak.Pin();
	}

	// Make a viewport context this integration owns to open the canvas
	UUnrealEdViewportToolbarContext* const Context = UE::UnrealEd::CreateViewportToolbarDefaultContext(InEditorViewport);
	check(Context);
	OwnedContexts.Add(Context);
	return OpenCanvas(InEditorViewport.ToSharedRef(), Context);
}

TSharedRef<FUICommandList> FEditorViewportIntegration::MakeCommandList(UUnrealEdViewportToolbarContext* InContext)
{
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();

	CommandList->MapAction(FEditorCommands::Get().ToggleOpenDoodleCanvas
		, FExecuteAction::CreateSP(this, &FEditorViewportIntegration::ToggleOpenCanvas, TWeakObjectPtr<UUnrealEdViewportToolbarContext>(InContext))
		, FCanExecuteAction()
		, FIsActionChecked::CreateSPLambda(this,
			[this, ViewportWeak=InContext->Viewport]()->bool
			{
				return !!FindActiveCanvas(ViewportWeak.Pin());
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

	const TSharedPtr<SEditorViewport> Viewport = Context->Viewport.Pin();
	if (!Viewport.IsValid())
	{
		return;
	}

	if (const FActiveCanvas* ActiveCanvas = FindActiveCanvas(Viewport))
	{
		if (TSharedPtr<SEditorCanvas> CanvasWidget = ActiveCanvas->CanvasWeak.Pin())
		{
			CloseCanvas(ActiveCanvas->ViewportWeak.Pin(), CanvasWidget.ToSharedRef());
		}
	}
	else
	{
		OpenCanvas(Viewport.ToSharedRef(), Context);
	}
}

TSharedRef<SEditorCanvas> FEditorViewportIntegration::OpenCanvas(TSharedRef<SEditorViewport> InEditorViewport, UUnrealEdViewportToolbarContext* InContext)
{
	const TSharedRef<SEditorCanvas> Canvas = SNew(SEditorCanvas)
		.CanvasContext(MakeShared<FViewportCanvasContext>(InContext))
		.SizeMode_Static(&Private::GetViewportSizeMode, TWeakPtr<SEditorViewport>(InEditorViewport))
		.OnRequestExit(TDelegate<void(TSharedRef<SEditorCanvas>)>::CreateSPLambda(this,
			[this, ViewportWeak=InContext->Viewport](TSharedRef<SEditorCanvas> InCanvas)
			{
				CloseCanvas(ViewportWeak.Pin(), InCanvas);
			}));

	ActiveCanvases.Add({
		.ViewportWeak = InEditorViewport,
		.CanvasWeak = Canvas,
	});

	constexpr int32 ZOrder = INDEX_NONE;
	InEditorViewport->AddOverlayWidget(Canvas, ZOrder);

	// Manually set keyboard focus. Otherwise, the user has to click on the canvas for keyboard shortcuts to work
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	SlateApplication.SetUserFocus(SlateApplication.GetUserIndexForKeyboard(), Canvas, EFocusCause::SetDirectly);

	return Canvas;
}

const FEditorViewportIntegration::FActiveCanvas* FEditorViewportIntegration::FindActiveCanvas(TSharedPtr<const SEditorViewport> InEditorViewport) const
{
	if (!InEditorViewport.IsValid())
	{
		return nullptr;
	}
	return Algo::FindBy(ActiveCanvases, InEditorViewport, &FActiveCanvas::ViewportWeak);
}

void FEditorViewportIntegration::CloseCanvas(TSharedPtr<SEditorViewport> InEditorViewport, TSharedRef<SEditorCanvas> InCanvas)
{
	if (!InEditorViewport.IsValid())
	{
		return;
	}

	const int32 ActiveCanvasIndex = Algo::IndexOfBy(ActiveCanvases, InEditorViewport, &FActiveCanvas::ViewportWeak);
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
	RemoveUnreferencedOwnedContexts();
}

void FEditorViewportIntegration::CleanupStaleActiveCanvases()
{
	ActiveCanvases.RemoveAll(
		[](const FActiveCanvas& InActiveCanvas)
		{
			return !InActiveCanvas.ViewportWeak.IsValid() || !InActiveCanvas.CanvasWeak.IsValid();
		});

	RemoveUnreferencedOwnedContexts();
}

void FEditorViewportIntegration::RemoveUnreferencedOwnedContexts()
{
	OwnedContexts.RemoveAll(
		[this](UUnrealEdViewportToolbarContext* InContext)
		{
			return !InContext || !FindActiveCanvas(InContext->Viewport.Pin());
		});
}

FString FEditorViewportIntegration::GetReferencerName() const
{
	return TEXT("UE::Doodle::FEditorViewportIntegration");
}

void FEditorViewportIntegration::AddReferencedObjects(FReferenceCollector& InCollector)
{
	InCollector.AddReferencedObjects(OwnedContexts);
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE

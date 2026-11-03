// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorViewportIntegration.h"
#include "Algo/Contains.h"
#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorViewportContext.h"
#include "Framework/Application/SlateApplication.h"
#include "SEditorViewport.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "Widgets/SDoodleEditorOverlay.h"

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

void FEditorViewportIntegration::CloseAllActiveOverlays()
{
	const TArray<FActiveOverlay> ActiveOverlaysCopy = ActiveOverlays;
	for (const FActiveOverlay& ActiveOverlay : ActiveOverlaysCopy)
	{
		if (TSharedPtr<SEditorOverlay> OverlayWidget = ActiveOverlay.OverlayWeak.Pin())
		{
			CloseOverlay(ActiveOverlay.ViewportWeak.Pin(), OverlayWidget.ToSharedRef());
		}
	}
	ActiveOverlays.Empty();
}

TSharedPtr<SEditorOverlay> FEditorViewportIntegration::FindOverlay(TSharedPtr<const SEditorViewport> InEditorViewport) const
{
	if (const FActiveOverlay* ActiveOverlay = FindActiveOverlay(InEditorViewport))
	{
		return ActiveOverlay->OverlayWeak.Pin();
	}
	return nullptr;
}

TSharedPtr<SEditorOverlay> FEditorViewportIntegration::OpenOverlay(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (!InEditorViewport.IsValid())
	{
		return nullptr;
	}

	CleanupStaleActiveOverlays();

	if (const FActiveOverlay* ActiveOverlay = FindActiveOverlay(InEditorViewport))
	{
		return ActiveOverlay->OverlayWeak.Pin();
	}

	// Make a viewport context to open the overlay with
	UUnrealEdViewportToolbarContext* const Context = UE::UnrealEd::CreateViewportToolbarDefaultContext(InEditorViewport);
	check(Context);
	return OpenOverlay(InEditorViewport.ToSharedRef(), Context);
}

TSharedRef<FUICommandList> FEditorViewportIntegration::MakeCommandList(UUnrealEdViewportToolbarContext* InContext)
{
	TSharedRef<FUICommandList> CommandList = MakeShared<FUICommandList>();

	CommandList->MapAction(FEditorCommands::Get().ToggleOpenDoodleCanvas
		, FExecuteAction::CreateSP(this, &FEditorViewportIntegration::ToggleOpenOverlay, TWeakObjectPtr<UUnrealEdViewportToolbarContext>(InContext))
		, FCanExecuteAction()
		, FIsActionChecked::CreateSPLambda(this,
			[this, ViewportWeak=InContext->Viewport]()->bool
			{
				return !!FindActiveOverlay(ViewportWeak.Pin());
			}));

	return CommandList;
}

void FEditorViewportIntegration::ToggleOpenOverlay(TWeakObjectPtr<UUnrealEdViewportToolbarContext> InContextWeak)
{
	UUnrealEdViewportToolbarContext* const Context = InContextWeak.Get();
	if (!Context)
	{
		return;
	}
	CleanupStaleActiveOverlays();

	const TSharedPtr<SEditorViewport> Viewport = Context->Viewport.Pin();
	if (!Viewport.IsValid())
	{
		return;
	}

	if (const FActiveOverlay* ActiveOverlay = FindActiveOverlay(Viewport))
	{
		if (TSharedPtr<SEditorOverlay> OverlayWidget = ActiveOverlay->OverlayWeak.Pin())
		{
			CloseOverlay(ActiveOverlay->ViewportWeak.Pin(), OverlayWidget.ToSharedRef());
		}
	}
	else
	{
		OpenOverlay(Viewport.ToSharedRef(), Context);
	}
}

TSharedRef<SEditorOverlay> FEditorViewportIntegration::OpenOverlay(TSharedRef<SEditorViewport> InEditorViewport, UUnrealEdViewportToolbarContext* InContext)
{
	const TSharedRef<SEditorOverlay> Overlay = SNew(SEditorOverlay)
		.Context(MakeShared<FViewportContext>(InContext))
		.OnRequestExit(TDelegate<void(TSharedRef<SEditorOverlay>)>::CreateSPLambda(this,
			[this, ViewportWeak=InContext->Viewport](TSharedRef<SEditorOverlay> InOverlay)
			{
				CloseOverlay(ViewportWeak.Pin(), InOverlay);
			}));

	ActiveOverlays.Add({
		.ViewportWeak = InEditorViewport,
		.OverlayWeak = Overlay,
	});

	constexpr int32 ZOrder = INDEX_NONE;
	InEditorViewport->AddOverlayWidget(Overlay, ZOrder);

	// Manually set keyboard focus. Otherwise, the user has to click on the overlay for keyboard shortcuts to work
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	SlateApplication.SetUserFocus(SlateApplication.GetUserIndexForKeyboard(), Overlay, EFocusCause::SetDirectly);

	return Overlay;
}

const FEditorViewportIntegration::FActiveOverlay* FEditorViewportIntegration::FindActiveOverlay(TSharedPtr<const SEditorViewport> InEditorViewport) const
{
	if (!InEditorViewport.IsValid())
	{
		return nullptr;
	}
	return Algo::FindBy(ActiveOverlays, InEditorViewport, &FActiveOverlay::ViewportWeak);
}

void FEditorViewportIntegration::CloseOverlay(TSharedPtr<SEditorViewport> InEditorViewport, TSharedRef<SEditorOverlay> InOverlay)
{
	if (!InEditorViewport.IsValid())
	{
		return;
	}

	const int32 ActiveOverlayIndex = Algo::IndexOfBy(ActiveOverlays, InEditorViewport, &FActiveOverlay::ViewportWeak);
	if (ActiveOverlayIndex == INDEX_NONE)
	{
		return;
	}

	const FActiveOverlay& ActiveOverlay = ActiveOverlays[ActiveOverlayIndex];
	ensure(ActiveOverlay.OverlayWeak.HasSameObject(&InOverlay.Get()));

	if (TSharedPtr<SEditorViewport> EditorViewport = ActiveOverlay.ViewportWeak.Pin())
	{
		EditorViewport->RemoveOverlayWidget(InOverlay);
	}

	ActiveOverlays.RemoveAt(ActiveOverlayIndex);
}

void FEditorViewportIntegration::CleanupStaleActiveOverlays()
{
	ActiveOverlays.RemoveAll(
		[](const FActiveOverlay& InActiveOverlay)
		{
			return !InActiveOverlay.ViewportWeak.IsValid() || !InActiveOverlay.OverlayWeak.IsValid();
		});
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleEditorViewportIntegration.h"
#include "Algo/Contains.h"
#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "Containers/Ticker.h"
#include "DoodleEditorCommands.h"
#include "DoodleEditorFunctions.h"
#include "DoodleEditorSettings.h"
#include "DoodleEditorToggleOverlayButton.h"
#include "DoodleEditorViewportContext.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "Modes/DoodleEditorContext.h"
#include "SEditorViewport.h"
#include "Templates/UnrealTemplate.h"
#include "ToolMenus.h"
#include "UObject/UObjectGlobals.h"
#include "Viewport/DoodleEditorViewportFunctions.h"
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

// Returns the Z order of the doodle overlay among the other widgets over an editor viewport, or INDEX_NONE if the editor settings can't be found.
int32 GetViewportOverlayZOrder()
{
	if (const UDoodleEditorSettings* const Settings = GetDefault<UDoodleEditorSettings>())
	{
		return Settings->GetViewportOverlayZOrder();
	}
	return INDEX_NONE;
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

	if (UDoodleEditorSettings* Settings = GetMutableDefault<UDoodleEditorSettings>())
	{
		ViewportOverlayZOrderChangedHandle = Settings->OnViewportOverlayZOrderChanged().AddSP(this, &FEditorViewportIntegration::OnViewportOverlayZOrderChanged);
	}
}

void FEditorViewportIntegration::Unregister()
{
	if (UToolMenus* const ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->OnPreGenerateWidget.Remove(PreGenerateWidgetHandle);
	}
	PreGenerateWidgetHandle.Reset();

	if (UObjectInitialized())
	{
		if (UDoodleEditorSettings* Settings = GetMutableDefault<UDoodleEditorSettings>())
		{
			Settings->OnViewportOverlayZOrderChanged().Remove(ViewportOverlayZOrderChangedHandle);
		}
	}
	ViewportOverlayZOrderChangedHandle.Reset();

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
				AddToggleOverlayButton(InSection, MakeToggleOverlayButtonArgs(Context));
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
	// An OnClosed delegate could open an overlay that this would then stop tracking
	const TGuardValue<bool> ClosingAllGuard(bIsClosingAllOverlays, true);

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

void FEditorViewportIntegration::SetOverlayHost(TSharedPtr<SEditorViewport> InEditorViewport, FViewportOverlayArgs InArgs)
{
	if (!InEditorViewport.IsValid() || !ensure(InArgs.Context.IsValid()))
	{
		return;
	}

	ClearOverlayHost(InEditorViewport);
	CleanupStaleActiveOverlays();

	OverlayHosts.Add({
		.ViewportWeak = InEditorViewport,
		.Context = InArgs.Context.ToSharedRef(),
		.OnClosed = MoveTemp(InArgs.OnClosed),
	});
}

void FEditorViewportIntegration::ClearOverlayHost(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (!InEditorViewport.IsValid())
	{
		return;
	}

	OverlayHosts.RemoveAll(
		[&InEditorViewport](const FOverlayHost& InOverlayHost)
		{
			return InOverlayHost.ViewportWeak == InEditorViewport;
		});
}

TSharedPtr<SEditorOverlay> FEditorViewportIntegration::OpenOverlay(TSharedPtr<SEditorViewport> InEditorViewport)
{
	FViewportOverlayArgs Args;
	if (const FOverlayHost* const OverlayHost = FindOverlayHost(InEditorViewport))
	{
		Args.Context = OverlayHost->Context;
		Args.OnClosed = OverlayHost->OnClosed;
	}
	return OpenOverlay(MoveTemp(InEditorViewport), MoveTemp(Args));
}

TSharedPtr<SEditorOverlay> FEditorViewportIntegration::OpenOverlay(TSharedPtr<SEditorViewport> InEditorViewport, FViewportOverlayArgs InArgs)
{
	if (!InEditorViewport.IsValid() || bIsClosingAllOverlays)
	{
		return nullptr;
	}

	CleanupStaleActiveOverlays();

	if (const FActiveOverlay* ActiveOverlay = FindActiveOverlay(InEditorViewport))
	{
		return ActiveOverlay->OverlayWeak.Pin();
	}

	const TSharedRef<SEditorViewport> EditorViewport = InEditorViewport.ToSharedRef();
	const TSharedRef<IEditorContext> Context = InArgs.Context.IsValid()
		? InArgs.Context.ToSharedRef()
		: MakeViewportEditorContext(EditorViewport);
	return OpenOverlay(EditorViewport, Context, MoveTemp(InArgs.OnClosed));
}

bool FEditorViewportIntegration::CloseOverlay(TSharedPtr<SEditorViewport> InEditorViewport)
{
	const FActiveOverlay* const ActiveOverlay = FindActiveOverlay(InEditorViewport);
	const TSharedPtr<SEditorOverlay> Overlay = ActiveOverlay ? ActiveOverlay->OverlayWeak.Pin() : nullptr;
	if (!Overlay.IsValid())
	{
		return false;
	}

	CloseOverlay(InEditorViewport, Overlay.ToSharedRef());
	return true;
}

FToggleOverlayButtonArgs FEditorViewportIntegration::MakeToggleOverlayButtonArgs(UUnrealEdViewportToolbarContext* InContext)
{
	const TWeakPtr<SEditorViewport> ViewportWeak = InContext->Viewport;
	const TSharedRef<const IEditorContext> ViewportContext = MakeShared<FViewportContext>(InContext);

	return
		{
			.ToggleAction = FUIAction(
				FExecuteAction::CreateSP(this, &FEditorViewportIntegration::ToggleOpenOverlay, TWeakObjectPtr<UUnrealEdViewportToolbarContext>(InContext))
				, FCanExecuteAction()
				, FIsActionChecked::CreateSPLambda(this,
					[this, ViewportWeak]()->bool
					{
						return !!FindActiveOverlay(ViewportWeak.Pin());
					})),
			// The modes the button offers are those of the host the overlay has, or opens with
			.GetContext = TDelegate<TSharedPtr<const IEditorContext>()>::CreateSPLambda(this,
				[this, ViewportWeak, ViewportContext]()->TSharedPtr<const IEditorContext>
				{
					const TSharedPtr<SEditorViewport> Viewport = ViewportWeak.Pin();
					if (const TSharedPtr<SEditorOverlay> Overlay = FindOverlay(Viewport))
					{
						return Overlay->GetOverlayContext();
					}
					if (const FOverlayHost* const OverlayHost = FindOverlayHost(Viewport))
					{
						return OverlayHost->Context;
					}
					return ViewportContext;
				}),
			.GetOpenOverlay = TDelegate<TSharedPtr<SEditorOverlay>()>::CreateSPLambda(this,
				[this, ViewportWeak]
				{
					return FindOverlay(ViewportWeak.Pin());
				}),
		};
}

void FEditorViewportIntegration::ToggleOpenOverlay(TWeakObjectPtr<UUnrealEdViewportToolbarContext> InContextWeak)
{
	UUnrealEdViewportToolbarContext* const Context = InContextWeak.Get();
	if (!Context || bIsClosingAllOverlays)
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
	else if (const FOverlayHost* const OverlayHost = FindOverlayHost(Viewport))
	{
		OpenOverlay(Viewport.ToSharedRef(), OverlayHost->Context, OverlayHost->OnClosed);
	}
	else
	{
		OpenOverlay(Viewport.ToSharedRef(), MakeShared<FViewportContext>(Context), FSimpleDelegate());
	}
}

TSharedRef<SEditorOverlay> FEditorViewportIntegration::OpenOverlay(TSharedRef<SEditorViewport> InEditorViewport, TSharedRef<IEditorContext> InContext, FSimpleDelegate InOnClosed)
{
	const TSharedRef<SEditorOverlay> Overlay = SNew(SEditorOverlay)
		.Context(InContext)
		.OnRequestExit(TDelegate<void(TSharedRef<SEditorOverlay>)>::CreateSPLambda(this,
			[this, ViewportWeak = TWeakPtr<SEditorViewport>(InEditorViewport)](TSharedRef<SEditorOverlay> InOverlay)
			{
				CloseOverlay(ViewportWeak.Pin(), InOverlay);
			}));

	ActiveOverlays.Add({
		.ViewportWeak = InEditorViewport,
		.OverlayWeak = Overlay,
		.OnClosed = MoveTemp(InOnClosed),
	});

	InEditorViewport->AddOverlayWidget(Overlay, Private::GetViewportOverlayZOrder());

	if (const TSharedPtr<FUICommandList> ViewportCommandList = InEditorViewport->GetCommandList())
	{
		ViewportCommandList->MapAction(FEditorCommands::Get().CycleMode, FExecuteAction::CreateSP(Overlay, &SEditorOverlay::CycleMode));
		ViewportCommandList->MapAction(FEditorCommands::Get().Exit, FExecuteAction::CreateSPLambda(this,
			[this, ViewportWeak = TWeakPtr<SEditorViewport>(InEditorViewport), OverlayWeak = TWeakPtr<SEditorOverlay>(Overlay)]()
			{
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSPLambda(this,
					[this, ViewportWeak, OverlayWeak](float)
					{
						if (const TSharedPtr<SEditorOverlay> PinnedOverlay = OverlayWeak.Pin())
						{
							CloseOverlay(ViewportWeak.Pin(), PinnedOverlay.ToSharedRef());
						}
						return false;
					}));
			}));
	}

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

const FEditorViewportIntegration::FOverlayHost* FEditorViewportIntegration::FindOverlayHost(TSharedPtr<const SEditorViewport> InEditorViewport) const
{
	if (!InEditorViewport.IsValid())
	{
		return nullptr;
	}
	return Algo::FindBy(OverlayHosts, InEditorViewport, &FOverlayHost::ViewportWeak);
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
	// A late request from an overlay that was already replaced must not close its replacement
	if (!ActiveOverlay.OverlayWeak.HasSameObject(&InOverlay.Get()))
	{
		return;
	}

	if (TSharedPtr<SEditorViewport> EditorViewport = ActiveOverlay.ViewportWeak.Pin())
	{
		if (const TSharedPtr<FUICommandList> ViewportCommandList = EditorViewport->GetCommandList())
		{
			ViewportCommandList->UnmapAction(FEditorCommands::Get().CycleMode);
			ViewportCommandList->UnmapAction(FEditorCommands::Get().Exit);
		}
		EditorViewport->RemoveOverlayWidget(InOverlay);
	}

	// The delegate can open or close overlays, so it runs once the overlay is no longer active
	const FSimpleDelegate OnClosed = ActiveOverlay.OnClosed;
	ActiveOverlays.RemoveAt(ActiveOverlayIndex);
	OnClosed.ExecuteIfBound();
}

void FEditorViewportIntegration::CleanupStaleActiveOverlays()
{
	ActiveOverlays.RemoveAll(
		[](const FActiveOverlay& InActiveOverlay)
		{
			return !InActiveOverlay.ViewportWeak.IsValid() || !InActiveOverlay.OverlayWeak.IsValid();
		});

	OverlayHosts.RemoveAll(
		[](const FOverlayHost& InOverlayHost)
		{
			return !InOverlayHost.ViewportWeak.IsValid();
		});
}

void FEditorViewportIntegration::OnViewportOverlayZOrderChanged()
{
	CleanupStaleActiveOverlays();

	const int32 ZOrder = Private::GetViewportOverlayZOrder();
	for (const FActiveOverlay& ActiveOverlay : ActiveOverlays)
	{
		const TSharedPtr<SEditorViewport> Viewport = ActiveOverlay.ViewportWeak.Pin();
		const TSharedPtr<SEditorOverlay> Overlay = ActiveOverlay.OverlayWeak.Pin();
		if (Viewport.IsValid() && Overlay.IsValid())
		{
			Viewport->RemoveOverlayWidget(Overlay.ToSharedRef());
			Viewport->AddOverlayWidget(Overlay.ToSharedRef(), ZOrder);
		}
	}
}

} // UE::Doodle

#undef LOCTEXT_NAMESPACE

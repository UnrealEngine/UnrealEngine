// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationViewportUI.h"
#include "SUnrealCanvasSpatialAnnotationPanel.h"

#include "LevelEditorMenuContext.h"
#include "SLevelViewport.h"
#include "ToolMenu.h"
#include "ToolMenuEntry.h"
#include "ToolMenuSection.h"
#include "ToolMenus.h"
#include "Styling/AppStyle.h"
#include "Internationalization/Text.h"
#include "UObject/UObjectBase.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SMenuAnchor.h"

#define LOCTEXT_NAMESPACE "UnrealCanvasSpatialAnnotation"

namespace UnrealCanvasSpatialAnnotation
{
	namespace
	{
		const FName GMenuOwner(TEXT("UnrealCanvasSpatialAnnotationViewportUI"));

		class SAnnotationPanelHost;

		TSharedRef<SUnrealCanvasSpatialAnnotationPanel> GetOrCreatePanel(const TSharedPtr<SLevelViewport>& Viewport);
		bool IsPanelRequestedFrom(const TSharedPtr<SLevelViewport>& Viewport, const SAnnotationPanelHost* Host);

		/** Popup, not a viewport overlay: SViewport always clips, and there that overlay is only the image. */
		class SAnnotationPanelHost : public SCompoundWidget
		{
		public:
			SLATE_BEGIN_ARGS(SAnnotationPanelHost) {}
				SLATE_ARGUMENT(TWeakPtr<SLevelViewport>, Viewport)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				WeakViewport = InArgs._Viewport;
				SetCanTick(true);

				ChildSlot
				[
					SAssignNew(Anchor, SMenuAnchor)
					.Placement(MenuPlacement_BelowAnchor)
					.Method(EPopupMethod::UseCurrentWindow)
					// Off the menu stack, or the first click into the scene to select an actor dismisses it.
					.UseApplicationMenuStack(false)
					// Window-fitting would shift the popup before our own transform, doubling it up.
					.FitInWindow(false)
					.OnGetMenuContent(this, &SAnnotationPanelHost::MakeMenuContent)
				];
			}

			void Close()
			{
				Anchor->SetIsOpen(false, /*bFocusMenu*/ false);
			}

			/** Follows the registry instead of mirroring it, so a superseded host retires itself. */
			virtual void Tick(const FGeometry&, const double, const float) override
			{
				const bool bWantOpen = IsPanelRequestedFrom(WeakViewport.Pin(), this);
				if (Anchor->IsOpen() != bWantOpen)
				{
					Anchor->SetIsOpen(bWantOpen, /*bFocusMenu*/ false);
				}
			}

		private:
			TSharedRef<SWidget> MakeMenuContent()
			{
				TSharedRef<SUnrealCanvasSpatialAnnotationPanel> PanelRef = GetOrCreatePanel(WeakViewport.Pin());
				// Weak, so the registry stays the panel's only owner.
				Panel = PanelRef;
				return SNew(SBox)
					.RenderTransform(this, &SAnnotationPanelHost::GetPanelOffset)
					[
						PanelRef
					];
			}

			/** Moves the popup, never resizes it: capping the width re-wraps the buttons and clips the
			    fixed-width swatch row, which cannot shrink. */
			TOptional<FSlateRenderTransform> GetPanelOffset() const
			{
				TSharedPtr<SLevelViewport> Viewport = WeakViewport.Pin();
				TSharedPtr<SUnrealCanvasSpatialAnnotationPanel> PinnedPanel = Panel.Pin();
				const FGeometry& SelfGeometry = GetTickSpaceGeometry();
				// Tick runs before the frame's geometry is stored, so ours is empty on the opening frame.
				if (!Viewport.IsValid() || !PinnedPanel.IsValid() || SelfGeometry.GetLocalSize().IsNearlyZero())
				{
					return TOptional<FSlateRenderTransform>();
				}

				const FGeometry& ViewportGeometry = Viewport->GetTickSpaceGeometry();
				const float SelfLeft = SelfGeometry.GetAbsolutePosition().X;
				const float Scale = FMath::Max(SelfGeometry.Scale, UE_KINDA_SMALL_NUMBER);
				const float PanelWidth = PinnedPanel->GetDesiredSize().X;
				const float ViewportLeft = (ViewportGeometry.GetAbsolutePosition().X - SelfLeft) / Scale;
				const float ViewportWidth = ViewportGeometry.GetAbsoluteSize().X / Scale;
				const float Centred = ViewportLeft + (ViewportWidth - PanelWidth) * 0.5f;

				// The popup lives in the window, and nothing outside its client rect renders or is reachable.
				TSharedPtr<SWindow> Window = Anchor->GetMenuWindow();
				if (!Window.IsValid())
				{
					return FSlateRenderTransform(FVector2D(FMath::Max(Centred, ViewportLeft), 0.f));
				}
				const FSlateRect WindowRect = Window->GetClientRectInScreen();
				const float WindowLeft = (WindowRect.Left - SelfLeft) / Scale;
				const float WindowRight = (WindowRect.Right - SelfLeft) / Scale;

				return FSlateRenderTransform(FVector2D(
					FMath::Clamp(Centred, WindowLeft, FMath::Max(WindowLeft, WindowRight - PanelWidth)), 0.f));
			}

			TSharedPtr<SMenuAnchor> Anchor;
			TWeakPtr<SUnrealCanvasSpatialAnnotationPanel> Panel;
			TWeakPtr<SLevelViewport> WeakViewport;
		};

		/** Owns the panel and its open state per viewport; the toolbar hosts are rebuilt under them. */
		class FViewportPanelRegistry
		{
		public:
			/** No sweep: FindEntry sweeps before every write, and this runs for every host every frame. */
			bool IsActive(const TSharedPtr<SLevelViewport>& Viewport) const
			{
				const FEntry* Entry = Entries.Find(Viewport.Get());
				return Entry && Entry->bOpen;
			}

			bool IsActiveFrom(const TSharedPtr<SLevelViewport>& Viewport, const SAnnotationPanelHost* Host) const
			{
				const FEntry* Entry = Entries.Find(Viewport.Get());
				return Entry && Entry->bOpen && Entry->Host.Pin().Get() == Host;
			}

			void Toggle(const TSharedPtr<SLevelViewport>& Viewport)
			{
				if (FEntry* Entry = FindEntry(Viewport))
				{
					Entry->bOpen = !Entry->bOpen;
				}
			}

			TSharedRef<SWidget> MakeHost(const TSharedPtr<SLevelViewport>& Viewport)
			{
				FEntry* Entry = FindEntry(Viewport);
				check(Entry);
				// Recording the new host retires the old one: it stops matching IsActiveFrom and closes.
				TSharedRef<SAnnotationPanelHost> Host =
					SNew(SAnnotationPanelHost).Viewport(Viewport.ToWeakPtr());
				Entry->Host = Host;
				return Host;
			}

			TSharedRef<SUnrealCanvasSpatialAnnotationPanel> FindOrAddPanel(const TSharedPtr<SLevelViewport>& Viewport)
			{
				FEntry* Entry = FindEntry(Viewport);
				check(Entry);
				if (!Entry->Panel.IsValid())
				{
					Entry->Panel = SNew(SUnrealCanvasSpatialAnnotationPanel).Viewport(Viewport.ToWeakPtr());
				}
				return Entry->Panel.ToSharedRef();
			}

			void ShutdownAll()
			{
				for (TPair<const SLevelViewport*, FEntry>& Pair : Entries)
				{
					if (TSharedPtr<SAnnotationPanelHost> Host = Pair.Value.Host.Pin())
					{
						Host->Close();
					}
				}
				Entries.Empty();
			}

		private:
			struct FEntry
			{
				TWeakPtr<SLevelViewport> WeakViewport;
				TSharedPtr<SUnrealCanvasSpatialAnnotationPanel> Panel;
				TWeakPtr<SAnnotationPanelHost> Host;
				bool bOpen = false;
			};

			FEntry* FindEntry(const TSharedPtr<SLevelViewport>& Viewport)
			{
				SweepExpired();
				if (!Viewport.IsValid())
				{
					return nullptr;
				}
				FEntry& Entry = Entries.FindOrAdd(Viewport.Get());
				Entry.WeakViewport = Viewport.ToWeakPtr();
				return &Entry;
			}

			/** TWeakPtr keys break TMap -- expired ones all compare equal but keep their old hash. */
			void SweepExpired() const
			{
				for (auto It = Entries.CreateIterator(); It; ++It)
				{
					if (!It.Value().WeakViewport.IsValid())
					{
						It.RemoveCurrent();
					}
				}
			}

			mutable TMap<const SLevelViewport*, FEntry> Entries;
		};

		FViewportPanelRegistry& GetRegistry()
		{
			static FViewportPanelRegistry Registry;
			return Registry;
		}

		TSharedRef<SUnrealCanvasSpatialAnnotationPanel> GetOrCreatePanel(const TSharedPtr<SLevelViewport>& Viewport)
		{
			return GetRegistry().FindOrAddPanel(Viewport);
		}

		bool IsPanelRequestedFrom(const TSharedPtr<SLevelViewport>& Viewport, const SAnnotationPanelHost* Host)
		{
			return GetRegistry().IsActiveFrom(Viewport, Host);
		}

		void PopulateEntry(FToolMenuSection& Section)
		{
			FToolMenuOwnerScoped EntryOwnerScope(GMenuOwner);

			TSharedPtr<SLevelViewport> Viewport = ULevelViewportContext::GetLevelViewport(Section);
			if (!Viewport.IsValid())
			{
				return;
			}

			TWeakPtr<SLevelViewport> WeakViewport = Viewport;

			FToolUIAction Action;
			Action.ExecuteAction = FToolMenuExecuteAction::CreateLambda(
				[WeakViewport](const FToolMenuContext&)
				{
					GetRegistry().Toggle(WeakViewport.Pin());
				});
			Action.GetActionCheckState = FToolMenuGetActionCheckState::CreateLambda(
				[WeakViewport](const FToolMenuContext&) -> ECheckBoxState
				{
					return GetRegistry().IsActive(WeakViewport.Pin())
						? ECheckBoxState::Checked
						: ECheckBoxState::Unchecked;
				});

			FToolMenuEntry Entry = FToolMenuEntry::InitToolBarButton(
				"UnrealCanvas3DAnnotationToggle",
				Action,
				LOCTEXT("AnnotateLabel", "3D Annotation"),
				LOCTEXT("AnnotateTip",   "Show the 3D annotation placement panel on this viewport"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Color"),
				EUserInterfaceActionType::ToggleButton);

			Section.AddEntry(Entry);

			FToolMenuEntry HostEntry = FToolMenuEntry::InitWidget(
				"UnrealCanvas3DAnnotationPanelHost",
				GetRegistry().MakeHost(Viewport),
				FText::GetEmpty(),
				/*bNoIndent*/ true,
				/*bSearchable*/ false,
				/*bNoPadding*/ true);
			// Clipped into the overflow menu, the panel would inherit that menu's dismiss-on-outside-click.
			HostEntry.ToolBarData.ResizeParams.AllowClipping = false;

			Section.AddEntry(HostEntry);
		}

		void RegisterMenusInternal()
		{
			FToolMenuOwnerScoped OwnerScope(GMenuOwner);

			UToolMenu* ViewportToolbar = UToolMenus::Get()->ExtendMenu("LevelEditor.ViewportToolbar");
			if (!ViewportToolbar)
			{
				return;
			}

			FToolMenuSection& Section = ViewportToolbar->FindOrAddSection("Left");
			Section.AddEntry(FToolMenuEntry::InitDynamicEntry(
				"UnrealCanvas3DAnnotation",
				FNewToolMenuSectionDelegate::CreateStatic(&PopulateEntry)));
		}
	}

	void RegisterViewportToolbar()
	{
		UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateStatic(&RegisterMenusInternal));
	}

	void ShutdownViewportToolbar()
	{
		GetRegistry().ShutdownAll();
		if (UObjectInitialized())
		{
			UToolMenus::UnregisterOwner(GMenuOwner);
		}
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationLabels.h"
#include "UnrealCanvasSpatialAnnotationOps.h"
#include "UnrealCanvasSpatialAnnotationComponent.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/Canvas.h"
#include "Engine/Font.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "BatchedElements.h"
#include "Debug/DebugDrawService.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SViewport.h"
#include "Slate/SceneViewport.h"
// SceneView->Family->RenderTarget is dereferenced below, so both full definitions are needed.
#include "SceneView.h"
#include "LevelEditorViewport.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "UnrealClient.h"

namespace UnrealCanvasSpatialAnnotation
{
	namespace
	{
		bool            GLabelsVisible = true;
		FDelegateHandle GLabelHandle;

		// UDebugDrawService draws no hit proxies, so the last draw's rects ARE the hit surface.
		struct FLabelHitBox
		{
			TWeakObjectPtr<UUnrealCanvasSpatialAnnotationComponent> Component;
			FBox2D                                            Box = FBox2D(ForceInit);
		};

		// Per render target, or a second viewport's draw would win. Persist until the next draw.
		TMap<const FRenderTarget*, TArray<FLabelHitBox>> GLabelHitBoxesByTarget;

		// Labels only draw under Editor; without this their rects outlive them.
		bool ViewportDrawsLabels(const FLevelEditorViewportClient& Client)
		{
			FEngineShowFlags Flags = Client.EngineShowFlags;
			EngineShowFlagOverride(ESFIM_Editor, Client.GetViewMode(), Flags, /*bCanDisableTonemapper*/ false);
			return Flags.Editor != 0;
		}

		// Click position -> device pixels. From the event: GetMouseX/Y is a cache editors never clear.
		TOptional<FVector2D> ViewportPixelFromEvent(
			const FSceneViewport& SceneViewport, const FPointerEvent& MouseEvent, const SWidget* LeafUnderCursor)
		{
			const TSharedPtr<SViewport> Widget = SceneViewport.GetViewportWidget().Pin();
			if (!Widget.IsValid())
			{
				return {};
			}
			const FGeometry& Geometry = Widget->GetCachedGeometry();
			const FVector2f  ScreenPos = MouseEvent.GetScreenSpacePosition();
			if (!Geometry.IsUnderLocation(ScreenPos))
			{
				return {};
			}

			// Overlays are CHILDREN of the SViewport, so only the leaf test proves the click hit the scene.
			if (LeafUnderCursor != Widget.Get())
			{
				return {};
			}
			const FVector2D LocalPos  = FVector2D(Geometry.AbsoluteToLocal(ScreenPos));
			const FVector2D LocalSize = FVector2D(Geometry.GetLocalSize());
			const FIntPoint SizeXY    = SceneViewport.GetSizeXY();
			if (LocalSize.X <= 0.f || LocalSize.Y <= 0.f || SizeXY.X <= 0 || SizeXY.Y <= 0)
			{
				return {};
			}
			return FVector2D(
				LocalPos.X / LocalSize.X * static_cast<double>(SizeXY.X),
				LocalPos.Y / LocalSize.Y * static_cast<double>(SizeXY.Y));
		}

		// Selects an annotation from its label. Sees every editor click, so it declines fast.
		class FLabelClickProcessor : public IInputProcessor
		{
		public:
			virtual void Tick(const float, FSlateApplication& SlateApp, TSharedRef<ICursor>) override
			{
				// The release does not always reach us, and a stuck flag would swallow an unrelated later click.
				if (bConsumedPress && !SlateApp.GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
				{
					bConsumedPress = false;
				}
			}

			virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
			{
				if (!GLabelsVisible || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton
					|| !GEditor || GLabelHitBoxesByTarget.IsEmpty())
				{
					return false;
				}
				// Ctrl/Shift extend the selection and Alt orbits or drag-duplicates - the editor's.
				if (MouseEvent.IsControlDown() || MouseEvent.IsShiftDown()
					|| MouseEvent.IsAltDown() || MouseEvent.IsCommandDown())
				{
					return false;
				}
				// PIE keeps the show flag set, so labels still cache boxes over a running game.
				if (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor)
				{
					return false;
				}
				// We run ahead of Slate's routing, so geometry alone cannot see a menu over the viewport.
				if (SlateApp.AnyMenusVisible())
				{
					return false;
				}

				// Resolved once: this walks the whole Slate hit-test grid.
				const FWidgetPath WidgetsUnderCursor = SlateApp.LocateWindowUnderMouse(
					MouseEvent.GetScreenSpacePosition(), SlateApp.GetInteractiveTopLevelWindows());
				if (!WidgetsUnderCursor.IsValid() || WidgetsUnderCursor.Widgets.Num() == 0)
				{
					return false;
				}
				const SWidget* LeafUnderCursor = &WidgetsUnderCursor.Widgets.Last().Widget.Get();

				// Not GetActiveViewport(): that is the focused viewport, not the one being clicked.
				for (FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
				{
					FViewport* Viewport = Client ? Client->Viewport : nullptr;
					// Gates the downcast: a high-res screenshot swaps in an FDummyViewport.
					if (!Viewport || !Viewport->IsSlateViewport() || !ViewportDrawsLabels(*Client))
					{
						continue;
					}
					const TOptional<FVector2D> PixelPos =
						ViewportPixelFromEvent(static_cast<FSceneViewport&>(*Viewport), MouseEvent, LeafUnderCursor);
					if (!PixelPos.IsSet())
					{
						continue;
					}
					UUnrealCanvasSpatialAnnotationComponent* Component = HitTestLabelAt(Viewport, PixelPos.GetValue());
					AActor* Owner = Component ? Component->GetOwner() : nullptr;
					if (!Owner)
					{
						return false;
					}
					// Only when the selection would change, or a double-click adds an inert undo step.
					const bool bAlreadySole = GEditor->GetSelectedActorCount() == 1
						&& GEditor->GetSelectedActors()
						&& GEditor->GetSelectedActors()->IsSelected(Owner);
					if (!bAlreadySole)
					{
						const FScopedTransaction Transaction(
							NSLOCTEXT("UnrealCanvasSpatialAnnotation", "SelectByLabel", "Select Annotation By Label"));
						GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
						GEditor->SelectActor(Owner, /*bInSelected*/ true, /*bNotify*/ true);
					}
					// Swallow the release too - an unpaired IE_Released confuses the viewport client.
					bConsumedPress = true;
					return true;
				}
				return false;
			}

			virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent& MouseEvent) override
			{
				if (!bConsumedPress || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
				{
					return false;
				}
				bConsumedPress = false;
				return true;
			}

			// The second press of a double-click lands here; the selection is already correct.
			virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override
			{
				return HandleMouseButtonDownEvent(SlateApp, MouseEvent);
			}

			virtual const TCHAR* GetDebugName() const override { return TEXT("UnrealCanvasAnnotationLabelClick"); }

		private:
			bool bConsumedPress = false;
		};

		TSharedPtr<FLabelClickProcessor> GLabelClickProcessor;

		void DrawLabels(UCanvas* Canvas, APlayerController*)
		{
			// The VIEW FAMILY's target, not this debug canvas's, or the click side never matches.
			const FRenderTarget* HitTarget = Canvas && Canvas->SceneView && Canvas->SceneView->Family
				? Canvas->SceneView->Family->RenderTarget
				: nullptr;

			// Dropped before any early-out, and republished only if non-empty, so no rect outlives its draw.
			TArray<FLabelHitBox> HitBoxes;
			if (HitTarget)
			{
				// Prune on a new target only: nothing else drops entries for retired viewports.
				const bool bNewTarget = !GLabelHitBoxesByTarget.Contains(HitTarget);
				GLabelHitBoxesByTarget.Remove(HitTarget);
				if (bNewTarget && GLabelHitBoxesByTarget.Num() > 0 && GEditor)
				{
					TSet<const FRenderTarget*> LiveTargets;
					for (const FLevelEditorViewportClient* Client : GEditor->GetLevelViewportClients())
					{
						if (Client && Client->Viewport)
						{
							LiveTargets.Add(static_cast<const FRenderTarget*>(Client->Viewport));
						}
					}
					for (auto It = GLabelHitBoxesByTarget.CreateIterator(); It; ++It)
					{
						if (!LiveTargets.Contains(It.Key()))
						{
							It.RemoveCurrent();
						}
					}
				}
			}
			ON_SCOPE_EXIT
			{
				if (HitTarget && HitBoxes.Num() > 0)
				{
					GLabelHitBoxesByTarget.Add(HitTarget, MoveTemp(HitBoxes));
				}
			};

			if (!GLabelsVisible || !Canvas)
			{
				return;
			}
			UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (!World)
			{
				return;
			}
			UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
			const float CanvasDPIScale = Canvas->Canvas ? Canvas->Canvas->GetDPIScale() : 1.f;

			// Project() is relative to the view rect, but the debug canvas rasterizes into the whole
			// viewport; FEditorViewportClient omits the origin push FGameViewportClient does.
			FVector2D ViewOffset = FVector2D::ZeroVector;
			if (const FSceneView* View = Canvas->SceneView)
			{
				if (CanvasDPIScale > 0.f)
				{
					// UnscaledViewRect is device pixels; canvas coordinates are logical.
					ViewOffset = FVector2D(View->UnscaledViewRect.Min) / CanvasDPIScale;
				}
			}
			const FBox2D ViewRect(ViewOffset, ViewOffset + FVector2D(Canvas->ClipX, Canvas->ClipY));

			TArray<UUnrealCanvasSpatialAnnotationComponent*> AnnotationComponents;
			CollectAnnotations(World, AnnotationComponents);

			if (!Font)
			{
				return;
			}

			auto AccentOf = [](const FLinearColor& InColor)
			{
				const float Max = FMath::Max3(InColor.R, InColor.G, InColor.B);
				const FLinearColor Base = (Max > KINDA_SMALL_NUMBER) ? (InColor / Max) : FLinearColor::White;
				return FLinearColor(Base.R, Base.G, Base.B, 1.f);
			};

			for (UUnrealCanvasSpatialAnnotationComponent* AnnotationComponent : AnnotationComponents)
			{
				AActor* Owner = AnnotationComponent ? AnnotationComponent->GetOwner() : nullptr;
				if (!Owner)
				{
					continue;
				}

				if (!AnnotationComponent->bShowLabel)
				{
					continue;
				}

				const int32 GroupIdx = static_cast<int32>(AnnotationComponent->Group);
				if (GroupIdx >= 0 && GroupIdx < UnrealCanvasAnnotationGroups::Count && !GroupState().Visible[GroupIdx])
				{
					continue;
				}

				const FBox    WorldBox = Owner->GetComponentsBoundingBox(true);
				const FVector BoxMin = WorldBox.Min;
				const FVector BoxMax = WorldBox.Max;
				const FVector Corners[8] = {
					FVector(BoxMin.X, BoxMin.Y, BoxMin.Z), FVector(BoxMax.X, BoxMin.Y, BoxMin.Z),
					FVector(BoxMin.X, BoxMax.Y, BoxMin.Z), FVector(BoxMax.X, BoxMax.Y, BoxMin.Z),
					FVector(BoxMin.X, BoxMin.Y, BoxMax.Z), FVector(BoxMax.X, BoxMin.Y, BoxMax.Z),
					FVector(BoxMin.X, BoxMax.Y, BoxMax.Z), FVector(BoxMax.X, BoxMax.Y, BoxMax.Z),
				};
				FBox2D ScreenRect(ForceInit);
				bool   bAnyInFront = false;
				for (const FVector& Corner : Corners)
				{
					const FVector Projected = Canvas->Project(Corner);
					if (Projected.Z <= 0.0)
					{
						continue;
					}
					const FVector2D ScreenPos = ViewOffset + FVector2D(Projected.X, Projected.Y);
					if (!bAnyInFront) { ScreenRect = FBox2D(ScreenPos, ScreenPos); bAnyInFront = true; }
					else              { ScreenRect += ScreenPos; }
				}
				if (!bAnyInFront)
				{
					continue;
				}

				if (!ScreenRect.Intersect(ViewRect))
				{
					continue;
				}

				const FLinearColor Accent = AccentOf(AnnotationComponent->Color);
				FVector2D Anchor = ScreenRect.Overlap(ViewRect).GetCenter();
				constexpr float ViewMargin = 8.f;
				Anchor.X = FMath::Clamp(Anchor.X, ViewRect.Min.X + ViewMargin, ViewRect.Max.X - ViewMargin);
				Anchor.Y = FMath::Clamp(Anchor.Y, ViewRect.Min.Y + ViewMargin, ViewRect.Max.Y - ViewMargin);

				const FString LabelStr = AnnotationComponent->Prompt.IsEmpty()
					? FString::Printf(TEXT("#%d"), AnnotationComponent->ObjectId)
					: FString::Printf(TEXT("#%d   %s"), AnnotationComponent->ObjectId, *AnnotationComponent->Prompt);

				float TextW = 0.f, TextH = 0.f;
				Canvas->TextSize(Font, LabelStr, TextW, TextH);

				constexpr float Pad     = 6.f;
				constexpr float AccentW = 4.f;
				const FVector2D BoxSize(TextW + Pad * 2.f + AccentW + 4.f, TextH + Pad * 2.f);

				// Clamping the anchor is not enough: the box sits off it, so flip to whichever side
				// fits or it lands in a letterbox bar (top/bottom or, for a narrow camera, left/right).
				constexpr float LeaderGap = 24.f;
				const bool bBoxBelow = (Anchor.Y - LeaderGap - BoxSize.Y) < ViewRect.Min.Y
					&& (Anchor.Y + LeaderGap + BoxSize.Y) <= ViewRect.Max.Y;
				const bool bBoxLeft = (Anchor.X + LeaderGap + BoxSize.X) > ViewRect.Max.X
					&& (Anchor.X - LeaderGap - BoxSize.X) >= ViewRect.Min.X;
				const FVector2D BoxPos(
					bBoxLeft  ? Anchor.X - LeaderGap - BoxSize.X : Anchor.X + LeaderGap,
					bBoxBelow ? Anchor.Y + LeaderGap             : Anchor.Y - LeaderGap - BoxSize.Y);
				const FVector2D LeaderOrigin(
					bBoxLeft  ? BoxPos.X + BoxSize.X : BoxPos.X,
					bBoxBelow ? BoxPos.Y             : BoxPos.Y + BoxSize.Y);

				FCanvasLineItem Leader(LeaderOrigin, Anchor);
				Leader.SetColor(FLinearColor(1.f, 1.f, 1.f, 0.55f));
				Leader.LineThickness = 1.25f;
				Canvas->DrawItem(Leader);

				const FVector2D DotSize(8.f, 8.f);
				FCanvasTileItem Dot(Anchor - DotSize * 0.5f, DotSize, Accent);
				Dot.BlendMode = SE_BLEND_AlphaBlend;
				Canvas->DrawItem(Dot);

				FCanvasTileItem Shadow(BoxPos + FVector2D(1.5f, 1.5f), BoxSize, FLinearColor(0.f, 0.f, 0.f, 0.35f));
				Shadow.BlendMode = SE_BLEND_AlphaBlend;
				Canvas->DrawItem(Shadow);

				FCanvasTileItem Background(BoxPos, BoxSize, FLinearColor(0.015f, 0.017f, 0.022f, 0.82f));
				Background.BlendMode = SE_BLEND_AlphaBlend;
				Canvas->DrawItem(Background);

				FCanvasTileItem AccentBar(BoxPos, FVector2D(AccentW, BoxSize.Y), Accent);
				AccentBar.BlendMode = SE_BLEND_AlphaBlend;
				Canvas->DrawItem(AccentBar);

				FCanvasTextItem Text(
					FVector2D(BoxPos.X + AccentW + Pad, BoxPos.Y + Pad),
					FText::FromString(LabelStr), Font, FLinearColor(0.96f, 0.96f, 0.98f));
				Text.EnableShadow(FLinearColor(0.f, 0.f, 0.f, 0.9f));
				Canvas->DrawItem(Text);

				// Draw order for topmost-first hit testing; DEVICE pixels to match the click side.
				HitBoxes.Add({
					AnnotationComponent,
					FBox2D(BoxPos * CanvasDPIScale, (BoxPos + BoxSize) * CanvasDPIScale) });
			}
		}
	}

	void RegisterLabelDrawing()
	{
		if (!GLabelHandle.IsValid())
		{
			GLabelHandle = UDebugDrawService::Register(
				TEXT("Editor"),
				FDebugDrawDelegate::CreateStatic(&DrawLabels));
		}
	}

	void RegisterLabelClickHandling()
	{
		if (GLabelClickProcessor.IsValid() || !FSlateApplication::IsInitialized())
		{
			return;
		}
		GLabelClickProcessor = MakeShared<FLabelClickProcessor>();
		FSlateApplication::Get().RegisterInputPreProcessor(GLabelClickProcessor);
	}

	void UnregisterLabelDrawing()
	{
		if (GLabelHandle.IsValid())
		{
			UDebugDrawService::Unregister(GLabelHandle);
			GLabelHandle.Reset();
		}
		if (GLabelClickProcessor.IsValid())
		{
			if (FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().UnregisterInputPreProcessor(GLabelClickProcessor);
			}
			GLabelClickProcessor.Reset();
		}
		GLabelHitBoxesByTarget.Empty();
	}

	UUnrealCanvasSpatialAnnotationComponent* HitTestLabelAt(const FRenderTarget* RenderTarget, FVector2D PixelPos)
	{
		if (!GLabelsVisible || !RenderTarget)
		{
			return nullptr;
		}
		const TArray<FLabelHitBox>* HitBoxes = GLabelHitBoxesByTarget.Find(RenderTarget);
		if (!HitBoxes)
		{
			return nullptr;
		}
		for (int32 Index = HitBoxes->Num() - 1; Index >= 0; --Index)
		{
			const FLabelHitBox& Hit = (*HitBoxes)[Index];
			if (Hit.Box.bIsValid && Hit.Box.IsInside(PixelPos))
			{
				if (UUnrealCanvasSpatialAnnotationComponent* Component = Hit.Component.Get())
				{
					return Component;
				}
			}
		}
		return nullptr;
	}

	void SetLabelsVisible(bool bVisible) { GLabelsVisible = bVisible; }
	bool AreLabelsVisible()              { return GLabelsVisible; }
}

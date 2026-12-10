// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ColorScopesVisualization.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "PostProcess/ColorGradingScopes.h"
#include "PostProcess/DisplayComposite.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "UnrealEngine.h"

namespace UE::Renderer::ColorScopes::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		/** Where the scopes go, relative to the view rect. */
		struct FScopeLayout
		{
			FIntRect Parade;
			FIntRect VectorScope;
			FIntRect Histogram;

			explicit FScopeLayout(FIntPoint ViewSize)
			{
				const int32 MinViewSize = FMath::Min(ViewSize.X, ViewSize.Y);

				const int32 ParadeWidth = MinViewSize / 2;
				const FIntPoint ParadeSize(ParadeWidth, (ViewSize.Y * ParadeWidth) / FMath::Max(ViewSize.X, 1));
				Parade = FIntRect(ViewSize - ParadeSize, ViewSize);

				const int32 VectorScopeWidth = MinViewSize / 3;
				VectorScope = FIntRect(FIntPoint(0, ViewSize.Y - VectorScopeWidth), FIntPoint(VectorScopeWidth, ViewSize.Y));

				const int32 HistogramWidth = MinViewSize / 3;
				Histogram = FIntRect(FIntPoint(ViewSize.X - HistogramWidth, 0), FIntPoint(ViewSize.X, HistogramWidth / 2));
			}
		};

		void DrawParadeScale(FCanvas& Canvas, const FIntRect& Rect, const FColorParadeDrawParameters& Parameters)
		{
			UFont* Font = GEngine->GetMonospaceFont();

			int32 CharWidth = 0;
			int32 CharHeight = 0;
			StringSize(Font, CharWidth, CharHeight, TEXT("-0.00 "));
			const FVector2f TickLabelSize = FVector2f(CharWidth * 1.2f, CharHeight); // Monospace, only character count matters

			const FVector2f Origin(Rect.Min);
			Canvas.DrawTile(Origin.X - TickLabelSize.X, Origin.Y, TickLabelSize.X, Rect.Height(), 0, 0, 0, 0, FLinearColor::Black, nullptr, false);

			constexpr int32 NumTicks = 13;
			for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
			{
				const float Progress = float(TickIndex) / (NumTicks - 1);
				const float TickValue = FMath::Lerp(Parameters.MinValue, Parameters.MaxValue, Progress);
				const float Y = Origin.Y + (1.0f - Progress) * Rect.Height();

				FCanvasLineItem Line(FVector2D(Origin.X, Y), FVector2D(Origin.X + 5.0f, Y));
				Line.SetColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.2f));
				Canvas.DrawItem(Line);

				float LabelY = Y - TickLabelSize.Y / 2;
				if (TickIndex == 0)
				{
					LabelY = Y - TickLabelSize.Y;
				}
				else if (TickIndex == NumTicks - 1)
				{
					LabelY = Y;
				}
				Canvas.DrawShadowedString(Origin.X - TickLabelSize.X, LabelY, *FString::Printf(TEXT("% 0.2f"), TickValue), Font, FLinearColor::White);
			}
		}

		void DrawVectorScopeTicks(FCanvas& Canvas, const FIntRect& Rect)
		{
			const FVector2D ChartRadius = FVector2D(Rect.Size()) / 2;
			const FVector2D Center = FVector2D(Rect.Min) + ChartRadius;

			constexpr int32 NumTicks = 72;
			for (int32 TickIndex = 0; TickIndex < NumTicks; ++TickIndex)
			{
				const float Progress = float(TickIndex) / (NumTicks - 1);
				const FVector2D Start(FMath::Sin(Progress * 2.0f * PI), FMath::Cos(Progress * 2.0f * PI));
				const bool bIsEven = (TickIndex & 1) == 0;
				const FVector2D End = Start * (bIsEven ? 0.98f : 0.95f);

				FCanvasLineItem Line(Center + Start * ChartRadius, Center + End * ChartRadius);
				Line.SetColor(FLinearColor(0.3f, 0.3f, 0.3f));
				Canvas.DrawItem(Line);
			}
		}

		void DrawHistogramGrid(FCanvas& Canvas, const FIntRect& Rect)
		{
			for (const float YNorm : { 1.0f / 3, 2.0f / 3 })
			{
				const float Y = Rect.Min.Y + int32(YNorm * Rect.Height());
				FCanvasLineItem Line(FVector2D(Rect.Min.X, Y), FVector2D(Rect.Max.X, Y));
				Line.SetColor(FLinearColor(1.0f, 1.0f, 1.0f, 0.2f));
				Canvas.DrawItem(Line);
			}
		}

		class FColorScopesViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				if (!Renderer.ViewFamily.EngineShowFlags.As<FVisualizeShowFlags>().VisualizeColorGrading)
				{
					return false;
				}

				ViewRequests.SetNum(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					ViewRequests[ViewIndex].Parade = AddViewRequest(Renderer, ViewIndex, ParadeEndpoint);
					ViewRequests[ViewIndex].VectorScope = AddViewRequest(Renderer, ViewIndex, VectorScopeEndpoint);
					ViewRequests[ViewIndex].Histogram = AddViewRequest(Renderer, ViewIndex, HistogramEndpoint);
				}
				return true;
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override
			{
				if (!ViewRequests.IsValidIndex(ViewIndex))
				{
					return;
				}

				RDG_EVENT_SCOPE(GraphBuilder, "ColorScopesVisualization");

				const FViewInfo& View = Renderer.Views[ViewIndex];
				const FScopeLayout Layout(Output.ViewRect.Size());
				const FScopeRequests& ScopeRequests = ViewRequests[ViewIndex];

				auto DrawScope = [&](const Requests::FPendingResponse* Response, const FIntRect& Rect)
				{
					const FScreenPassTexture Scope = GetTexture(Response, ScopeOutput);
					if (!Scope.IsValid() || Rect.Area() <= 0)
					{
						return false;
					}

					FScreenPassRenderTarget ScopeTarget = Output;
					ScopeTarget.ViewRect = Rect + Output.ViewRect.Min;
					AddDisplayCompositePass(GraphBuilder, View, Scope, ScopeTarget, OutputEncoding, EDisplayCompositeFlags::Opaque);
					return true;
				};

				const Requests::FPendingResponse* ParadeResponse = GetResponse(Renderer, ScopeRequests.Parade);
				const FColorParadeDrawParameters* ParadeData = ParadeResponse ? ParadeResponse->Data.GetPtr<FColorParadeDrawParameters>() : nullptr;
				TOptional<FColorParadeDrawParameters> ParadeScale;
				if (ParadeData && DrawScope(ParadeResponse, Layout.Parade))
				{
					ParadeScale = *ParadeData;
				}
				const bool bVectorScope = DrawScope(GetResponse(Renderer, ScopeRequests.VectorScope), Layout.VectorScope);
				const bool bHistogram = DrawScope(GetResponse(Renderer, ScopeRequests.Histogram), Layout.Histogram);

				TArray<FString, TInlineAllocator<3>> Failures;
				for (const TSharedPtr<const Requests::FRequest>& Request : { ScopeRequests.Parade, ScopeRequests.VectorScope, ScopeRequests.Histogram })
				{
					FString Failure = GetResponseFailure(Renderer, Request);
					if (!Failure.IsEmpty())
					{
						Failures.Add(MoveTemp(Failure));
					}
				}

				if (!ParadeScale && !bVectorScope && !bHistogram && Failures.IsEmpty())
				{
					return;
				}

				AddDrawViewCanvasPass(GraphBuilder, RDG_EVENT_NAME("Scales"), View, Output, [Layout, ParadeScale, bVectorScope, bHistogram, Failures](FCanvas& Canvas)
				{
					// In the top left corner, which the scopes leave free.
					UFont* Font = GEngine->GetSmallFont();
					float Y = 10.0f;
					for (const FString& Failure : Failures)
					{
						Canvas.DrawShadowedString(10.0f, Y, *Failure, Font, FLinearColor(1.0f, 0.3f, 0.3f));
						Y += Font->GetMaxCharHeight();
					}

					if (ParadeScale)
					{
						DrawParadeScale(Canvas, Layout.Parade, *ParadeScale);
					}
					if (bVectorScope)
					{
						DrawVectorScopeTicks(Canvas, Layout.VectorScope);
					}
					if (bHistogram)
					{
						DrawHistogramGrid(Canvas, Layout.Histogram);
					}
				});
			}

		private:
			struct FScopeRequests
			{
				TSharedPtr<const Requests::FRequest> Parade;
				TSharedPtr<const Requests::FRequest> VectorScope;
				TSharedPtr<const Requests::FRequest> Histogram;
			};

			/** Per view. */
			TArray<FScopeRequests, TInlineAllocator<1>> ViewRequests;
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FColorScopesViewModeCompositor>();
	}
}

#else // UE_WITH_RENDER_VISUALIZATION

namespace UE::Renderer::ColorScopes::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION

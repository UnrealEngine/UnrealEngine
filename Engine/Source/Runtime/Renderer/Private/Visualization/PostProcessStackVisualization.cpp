// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostProcessStackVisualization.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "Interfaces/Interface_PostProcessVolume.h"
#include "RenderTargetViewModeCompositor.h"

#if UE_WITH_RENDER_VISUALIZATION && DEBUG_POST_PROCESS_VOLUME_ENABLE

#include "CanvasTypes.h"
#include "RenderGraphBuilder.h"
#include "SceneRendering.h"
#include "UnrealEngine.h"

namespace UE::Renderer::PostProcessStack::ViewModes
{
	using namespace UE::Renderer::ViewModes;

	namespace
	{
		void AddDebugInfoPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output)
		{
			AddDrawViewCanvasPass(GraphBuilder, RDG_EVENT_NAME("PostProcessStack"), View, Output, [&View](FCanvas& Canvas)
			{
				const UFont* Font = GetStatsFont();
				const FLinearColor TextColor = FLinearColor::White;
				const FLinearColor GrayTextColor = FLinearColor::Gray;
				const FLinearColor GreenTextColor = FLinearColor::Green;
				const bool bHasDebugProperty = View.PostProcessDebugPropertyName != NAME_None;

				const float LineHeight = 20.0f;
				const float NameColumnWidth = 256.0f;
				const float ColumnWidth = 96.0f;
				const float ValueOffset = 32.0f;
				// Laid out in DPI-independent units, scaled by the DPI scale like other on-screen text.
				const float DPIScale = Canvas.GetDPIScale();
				Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * FCanvas::CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

				const float StartX = float(Canvas.GetViewRect().Width()) / DPIScale * 0.1f;
				float PrintX = StartX;
				float PrintY = float(Canvas.GetViewRect().Height()) / DPIScale * 0.2f;

				const FString Title = FString::Printf(TEXT("Post-processing volume debug (count = %i)"), View.FinalPostProcessDebugInfo.Num());
				Canvas.DrawShadowedString(PrintX, PrintY, *Title, Font, GreenTextColor);
				PrintY += LineHeight * 1.5f;

				Canvas.DrawShadowedString(PrintX, PrintY, TEXT("Name"), Font, GrayTextColor);
				PrintX += NameColumnWidth;
				for (const TCHAR* Header : { TEXT("IsEnabled"), TEXT("Priority"), TEXT("CurrentWeight"), TEXT("bIsUnbound") })
				{
					Canvas.DrawShadowedString(PrintX, PrintY, Header, Font, GrayTextColor);
					PrintX += ColumnWidth;
				}
				if (bHasDebugProperty)
				{
					Canvas.DrawShadowedString(PrintX, PrintY, *View.PostProcessDebugPropertyName.ToString(), Font, GrayTextColor);
				}
				PrintY += LineHeight;

				// Listed in reverse blend order.
				for (int32 Index = View.FinalPostProcessDebugInfo.Num() - 1; Index >= 0; --Index)
				{
					const FPostProcessSettingsDebugInfo& DebugInfo = View.FinalPostProcessDebugInfo[Index];
					PrintX = StartX;

					// Clamp the name to a reasonable length.
					Canvas.DrawShadowedString(PrintX, PrintY, *DebugInfo.Name.Left(40), Font, TextColor);
					PrintX += NameColumnWidth;

					Canvas.DrawShadowedString(PrintX + ValueOffset, PrintY, DebugInfo.bIsEnabled ? TEXT("1") : TEXT("0"), Font, TextColor);
					PrintX += ColumnWidth;

					Canvas.DrawShadowedString(PrintX, PrintY, *FString::Printf(TEXT("%.3f"), DebugInfo.Priority), Font, TextColor);
					PrintX += ColumnWidth;

					Canvas.DrawShadowedString(PrintX + ValueOffset, PrintY, *FString::Printf(TEXT("%3.3f"), DebugInfo.CurrentBlendWeight), Font, TextColor);
					PrintX += ColumnWidth;

					Canvas.DrawShadowedString(PrintX + ValueOffset, PrintY, DebugInfo.bIsUnbound ? TEXT("1") : TEXT("0"), Font, TextColor);
					PrintX += ColumnWidth;

					if (bHasDebugProperty)
					{
						Canvas.DrawShadowedString(PrintX, PrintY, *DebugInfo.DebugPropertyValue.Left(256), Font, TextColor);
					}

					Canvas.DrawShadowedString(StartX, PrintY + 3.0f, TEXT("______________________________________________________________________________________________________________"), Font, TextColor);
					PrintY += LineHeight;
				}

				if (!bHasDebugProperty)
				{
					PrintY += LineHeight;
					Canvas.DrawShadowedString(StartX, PrintY, TEXT("Use r.PostProcessing.Debug.Property <SomePropertyName> to visualize property values"), Font, GrayTextColor);
				}
			});
		}

		class FPostProcessStackViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
				// The game thread gathers the data into the views, so there's nothing to request.
				return Renderer.ViewFamily.EngineShowFlags.As<FVisualizeShowFlags>().VisualizePostProcessStack;
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding) const override
			{
				AddDebugInfoPass(GraphBuilder, Renderer.Views[ViewIndex], Output);
			}
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return MakeUnique<FPostProcessStackViewModeCompositor>();
	}
}

#else // UE_WITH_RENDER_VISUALIZATION && DEBUG_POST_PROCESS_VOLUME_ENABLE

namespace UE::Renderer::PostProcessStack::ViewModes
{
	TUniquePtr<UE::Renderer::ViewModes::IRenderTargetViewModeCompositor> CreateRenderTargetCompositor()
	{
		return nullptr;
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION && DEBUG_POST_PROCESS_VOLUME_ENABLE

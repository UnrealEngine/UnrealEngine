// Copyright Epic Games, Inc. All Rights Reserved.

#include "VirtualShadowMaps/VirtualShadowMapVisualization.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"
#include "GlobalShader.h"
#include "HAL/IConsoleManager.h"
#include "PostProcess/DisplayComposite.h"
#include "PostProcess/PostProcessEndpoints.h"
#include "RenderBroker.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingVisualizationUtils.h"
#include "RenderTargetViewModeCompositor.h"
#include "SceneRendering.h"
#include "ShaderPrintParameters.h"
#include "SystemTextures.h"
#include "UnrealEngine.h"
#include "VisualizationData/VisualizationDataShared.h"
#include "VirtualShadowMapDefinitions.h"
#include "VirtualShadowMapVisualizationData.h"
#include "VirtualShadowMaps/VirtualShadowMapArray.h"
#include "VirtualShadowMaps/VirtualShadowMapEndpoints.h"
#include "VirtualShadowMaps/VirtualShadowMapShaders.h"

#define LOCTEXT_NAMESPACE "VirtualShadowMapVisualization"

#if VSM_ENABLE_VISUALIZATION

// See VirtualShadowMapProjection.cpp
extern int32 GVisualizeCachedPagesOnly;

static TAutoConsoleVariable<int32> CVarVisualizeLayout(
	TEXT("r.Shadow.Virtual.Visualize.Layout"),
	0,
	TEXT("Overlay layout when virtual shadow map visualization is enabled:\n")
	TEXT("  0: Full screen\n")
	TEXT("  1: Thumbnail\n")
	TEXT("  2: Split screen"),
	ECVF_RenderThreadSafe
);

class FDesaturatePS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FDesaturatePS);
	SHADER_USE_PARAMETER_STRUCT(FDesaturatePS, FGlobalShader);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, InputTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState, InputSampler)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()
};
IMPLEMENT_GLOBAL_SHADER(FDesaturatePS, "/Engine/Private/VirtualShadowMaps/Desaturate.usf", "DesaturatePS", SF_Pixel);

/** Draws the Shadow.Virtual.Stats buffer with ShaderPrint. */
class FVirtualSmPrintStatsCS : public FVirtualShadowMapPageManagementShader
{
	DECLARE_GLOBAL_SHADER(FVirtualSmPrintStatsCS);
	SHADER_USE_PARAMETER_STRUCT(FVirtualSmPrintStatsCS, FVirtualShadowMapPageManagementShader)

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_INCLUDE(ShaderPrint::FShaderParameters, ShaderPrintStruct)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, InStatsBuffer)
		SHADER_PARAMETER(int32, ShowStatsValue)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return FVirtualShadowMapPageManagementShader::ShouldCompilePermutation(Parameters) && ShaderPrint::IsSupported(Parameters.Platform);
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FVirtualShadowMapPageManagementShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		ShaderPrint::ModifyCompilationEnvironment(Parameters, OutEnvironment);
		// Disable optimizations as shader print causes long compile times
		OutEnvironment.CompilerFlags.Add(CFLAG_SkipOptimizations);
	}
};
IMPLEMENT_GLOBAL_SHADER(FVirtualSmPrintStatsCS, "/Engine/Private/VirtualShadowMaps/VirtualShadowMapPrintStats.usf", "PrintVirtualSmStatsCS", SF_Compute);

#endif // VSM_ENABLE_VISUALIZATION

namespace UE::Renderer::VirtualShadowMap::ViewModes
{
	using UE::Renderer::ViewModes::IRenderTargetViewModeCompositor;

	namespace
	{
#if VSM_ENABLE_VISUALIZATION
		using FVisualizationEndpoint = FVirtualShadowMapArray::FVisualizationEndpoint;

		const FVisualizationEndpoint* FindEndpoint(int32 ModeID)
		{
			for (const FVisualizationEndpoint& Endpoint : FVirtualShadowMapArray::GetVisualizationEndpoints())
			{
				if (Endpoint.ModeID == ModeID)
				{
					return &Endpoint;
				}
			}
			return nullptr;
		}

		/** The view's visualization mode: VIRTUAL_SHADOW_MAP_VISUALIZE_*, or INDEX_NONE. */
		int32 GetModeID(const FViewInfo& View)
		{
			if (!View.Family->EngineShowFlags.VisualizeVirtualShadowMap)
			{
				return INDEX_NONE;
			}

			FVirtualShadowMapVisualizationData& VisualizationData = GetVirtualShadowMapVisualizationData();
			VisualizationData.Update(View.CurrentVirtualShadowMapVisualizationMode);
			return VisualizationData.IsActive() ? VisualizationData.GetActiveModeID() : INDEX_NONE;
		}

		FString GetModeDisplayName(int32 ModeID)
		{
			const FVirtualShadowMapVisualizationData& VisualizationData = GetVirtualShadowMapVisualizationData();
			return VisualizationData.GetModeDisplayName(VisualizationData.GetModeName(ModeID)).ToString();
		}

		void AddDesaturatePass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassTexture& Input, const FScreenPassRenderTarget& Output)
		{
			TShaderMapRef<FScreenPassVS> VertexShader(View.ShaderMap);
			TShaderMapRef<FDesaturatePS> PixelShader(View.ShaderMap);

			FDesaturatePS::FParameters* Parameters = GraphBuilder.AllocParameters<FDesaturatePS::FParameters>();
			Parameters->InputTexture = Input.Texture;
			Parameters->InputSampler = TStaticSamplerState<SF_Bilinear, AM_Clamp, AM_Clamp, AM_Clamp>::GetRHI();
			Parameters->RenderTargets[0] = Output.GetRenderTargetBinding();
			AddDrawScreenPass(GraphBuilder, RDG_EVENT_NAME("Desaturate"), View, FScreenPassTextureViewport(Output), FScreenPassTextureViewport(Input), VertexShader, PixelShader, Parameters);
		}

		/**
		 * Adds a request for a view to the renderer's broker, without a response pool: only answered in the render's graph.
		 * Scale applies to the primary output.
		 */
		TSharedRef<const Requests::FRequest> AddViewRequest(FSceneRenderer& Renderer, int32 ViewIndex, FName Endpoint, float Scale = 1.0f)
		{
			TSharedRef<Requests::FRequest> Request = MakeShared<Requests::FRequest>();
			Request->Endpoint = Endpoint;
			Request->Context = Renderer.ViewFamily.RenderContext;
			Request->ViewIndex = ViewIndex;
			Request->AcceptedAccess = ERenderEndpointAccess::Internal;
			if (Scale != 1.0f)
			{
				Request->OutputTransforms.Add(NAME_None, Requests::FOutputTransform{ .MaxScale = Scale });
			}
			Request->CreateDefaultResponsePool(0);
			Renderer.RenderBroker->AddRequest(Request);
			return Request;
		}

		/**
		 * The pending response to a request, or null if there's no request, or it wasn't answered or failed.
		 * Limited counts as failed: its outputs follow another request's output transform, which may crop or scale them.
		 */
		const Requests::FPendingResponse* GetResponse(const FSceneRenderer& Renderer, const TSharedPtr<const Requests::FRequest>& Request)
		{
			if (!Request)
			{
				return nullptr;
			}

			const Requests::FPendingResponse* Response = Renderer.RenderBroker->GetPendingResponse(*Request);
			const bool bIsServed = Response && !Requests::IsError(Response->ResultCode) && Response->ResultCode != Requests::EResultCode::Limited;
			return bIsServed ? Response : nullptr;
		}

		/** The texture of a response with a single texture output, or an invalid texture. */
		FScreenPassTexture GetTexture(const Requests::FPendingResponse* Response)
		{
			if (!Response || Response->Textures.IsEmpty())
			{
				return FScreenPassTexture();
			}

			const Requests::FPendingResponseTexture& Texture = Response->Textures[0];
			return FScreenPassTexture(Texture.Texture, Texture.Transform.Viewport);
		}

		struct FVisualizationTexture
		{
			int32 ModeID;
			FScreenPassTexture Texture;
		};

		/** All overview visualizations, in tiles over the image. */
		void ComposeOverview(
			FRDGBuilder& GraphBuilder,
			const FViewInfo& View,
			const FScreenPassRenderTarget& Output,
			EDisplayColorEncoding OutputEncoding,
			TConstArrayView<FVisualizationTexture> Tiles)
		{
			if (Tiles.IsEmpty())
			{
				return;
			}

			RDG_EVENT_SCOPE(GraphBuilder, "VirtualShadowMapsOverview");

			// Two rows: top row (first half of entries) and bottom row (second half).
			const FIntRect OutputRect = Output.ViewRect;
			const int32 NumEntries = Tiles.Num();
			const int32 HalfCount = (NumEntries + 1) / 2;
			const int32 TilesPerRow = FMath::Max(1, HalfCount);
			const int32 TileMargin = 8;
			const int32 AvailableWidth = OutputRect.Width() - TileMargin * (TilesPerRow + 1);
			const int32 TileWidth = FMath::Max(1, AvailableWidth / TilesPerRow);
			// Tiles are sized to preserve aspect ratio, with a small amount of top/bottom padding
			const int32 TileHeight = FMath::Max(1, (TileWidth * OutputRect.Height()) / OutputRect.Width());

			struct FTileLabel
			{
				FString Label;
				FIntPoint Location;
			};
			TArray<FTileLabel, TInlineAllocator<8>> TileLabels;

			for (int32 TileIndex = 0; TileIndex < Tiles.Num(); ++TileIndex)
			{
				const bool bBottomRow = TileIndex >= HalfCount;
				const int32 ColumnIndex = bBottomRow ? (TileIndex - HalfCount) : TileIndex;

				FIntRect TileRect;
				TileRect.Min.X = OutputRect.Min.X + TileMargin + ColumnIndex * (TileWidth + TileMargin);
				TileRect.Min.Y = bBottomRow ? (OutputRect.Max.Y - TileMargin - TileHeight) : (OutputRect.Min.Y + TileMargin);
				TileRect.Max = TileRect.Min + FIntPoint(TileWidth, TileHeight);

				// Opaque black behind the tile, so transparent pixels in the visualization don't let the scene bleed through.
				AddClearRenderTargetPass(GraphBuilder, Output.Texture, FLinearColor::Black, TileRect);
				AddDisplayCompositePass(GraphBuilder, View, Tiles[TileIndex].Texture, FScreenPassRenderTarget(Output.Texture, TileRect, ERenderTargetLoadAction::ELoad),
					OutputEncoding, EDisplayCompositeFlags::StraightAlpha | EDisplayCompositeFlags::SRGB);

				TileLabels.Add({ GetModeDisplayName(Tiles[TileIndex].ModeID), FIntPoint(TileRect.Min.X + 8, TileRect.Max.Y - 19) });
			}

			AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("VSMOverviewLabels"), View, Output, [TileLabels = MoveTemp(TileLabels)](FCanvas& Canvas)
			{
				const float DPIScale = Canvas.GetDPIScale();
				Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

				const FLinearColor LabelColor(1, 1, 0);
				for (const FTileLabel& TileLabel : TileLabels)
				{
					Canvas.DrawShadowedString(TileLabel.Location.X / DPIScale, TileLabel.Location.Y / DPIScale, *TileLabel.Label, GetStatsFont(), LabelColor);
				}
			});
		}

		/**
		 * A single visualization over the desaturated scene, or next to it, with its legend. The authoring overlay is layered
		 * over the visualization.
		 */
		void ComposeSingle(
			FRDGBuilder& GraphBuilder,
			const FViewInfo& View,
			const FScreenPassRenderTarget& Output,
			EDisplayColorEncoding OutputEncoding,
			int32 ModeID,
			const Requests::FPendingResponse* VisualizationResponse,
			const FScreenPassTexture& SceneColor,
			const FScreenPassTexture& AuthoringOverlay)
		{
			FScreenPassTexture Visualization = GetTexture(VisualizationResponse);
			if (!Visualization.IsValid())
			{
				return;
			}

			RDG_EVENT_SCOPE(GraphBuilder, "VirtualShadowMapsVisualization");

			// See CVarVisualizeLayout documentation
			const int32 VisualizeLayout = CVarVisualizeLayout.GetValueOnRenderThread();
			FScreenPassRenderTarget VisualizationOutput(Output.Texture, Output.ViewRect, ERenderTargetLoadAction::ELoad);
			if (VisualizeLayout == 1)		// Thumbnail
			{
				VisualizationOutput.ViewRect.Max = VisualizationOutput.ViewRect.Min + Output.ViewRect.Size() / 3;
			}
			else if (VisualizeLayout == 2)	// Split screen
			{
				Visualization.ViewRect.Max.X = Visualization.ViewRect.Min.X + Visualization.ViewRect.Width() / 2;
				VisualizationOutput.ViewRect.Max.X = VisualizationOutput.ViewRect.Min.X + VisualizationOutput.ViewRect.Width() / 2;
			}

			if (VisualizeLayout == 0)
			{
				// Blend with the desaturated scene, under the authoring overlay.
				if (SceneColor.IsValid())
				{
					AddDesaturatePass(GraphBuilder, View, SceneColor, Output);
				}

				AddDisplayCompositePass(GraphBuilder, View, Visualization, VisualizationOutput, OutputEncoding, EDisplayCompositeFlags::StraightAlpha | EDisplayCompositeFlags::SRGB);

				if (AuthoringOverlay.IsValid())
				{
					AddDisplayCompositePass(GraphBuilder, View, AuthoringOverlay, Output, OutputEncoding);
				}
			}
			else
			{
				// On a black background, next to the image.
				AddDisplayCompositePass(GraphBuilder, View, Visualization, VisualizationOutput, OutputEncoding, EDisplayCompositeFlags::Opaque | EDisplayCompositeFlags::SRGB);
			}

			const FVirtualShadowMapVisualizationResponseData* Data = VisualizationResponse->Data.GetPtr<FVirtualShadowMapVisualizationResponseData>();
			const bool bSingleLight = Data && !Data->LightName.IsEmpty();

			FString HeaderLabel = GetVirtualShadowMapVisualizationData().GetModeName(ModeID).ToString();
			if (bSingleLight)
			{
				HeaderLabel = FString::Printf(TEXT("%s (%s)"), *HeaderLabel, *Data->LightName);
			}

			TArray<FVisualizationDataLegendEntry, SceneRenderingAllocator> LegendEntries;
			if (ModeID == VIRTUAL_SHADOW_MAP_VISUALIZE_SHADOW_FACTOR)
			{
				LegendEntries.Emplace(FVisualizationDataLegendEntry{ LOCTEXT("VisualizeShadowFactorLit", "Lit"), FLinearColor(1, 1, 0) });
				LegendEntries.Emplace(FVisualizationDataLegendEntry{ LOCTEXT("VisualizeShadowFactorShadow", "Shadow"), FLinearColor(0, 0, 1) });
			}
			else if (ModeID == VIRTUAL_SHADOW_MAP_VISUALIZE_CACHED_PAGE)
			{
				if (bSingleLight || GVisualizeCachedPagesOnly)
				{
					LegendEntries.Emplace(FVisualizationDataLegendEntry{ LOCTEXT("VisualizeShadowCacheCached", "Cached"), FLinearColor(0, 1, 0) });
				}
				if (!GVisualizeCachedPagesOnly)
				{
					LegendEntries.Emplace(FVisualizationDataLegendEntry{ LOCTEXT("VisualizeShadowCacheAll", "All Invalidated"), FLinearColor(1, 0, 0) });
					LegendEntries.Emplace(FVisualizationDataLegendEntry{ LOCTEXT("VisualizeShadowCacheDynamic", "Dynamic Invalidated"), FLinearColor(0, 0, 1) });
					LegendEntries.Emplace(FVisualizationDataLegendEntry{ LOCTEXT("VisualizeShadowCacheForce", "Force cached"), FLinearColor(0.75, 1, 0) });
				}
			}

			const FVector2f LegendAnchorPosition(VisualizationOutput.ViewRect.Min.X + 8, VisualizationOutput.ViewRect.Max.Y - 100);
			const FVector2f LegendSize(100.0f, 30.0f);
			AddLegendCanvasPass(GraphBuilder, View, Output, HeaderLabel, LegendAnchorPosition, LegendSize, LegendEntries);
		}

		/** The Nanite clusters per light, in a box at the bottom left. */
		void AddNPFDiagnosticsPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, TArray<FString> Messages)
		{
			AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("NPFDiagnostics"), View, Output, [Messages = MoveTemp(Messages)](FCanvas& Canvas)
			{
				const float DPIScale = Canvas.GetDPIScale();
				Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(Canvas.GetViewRect().Width(), Canvas.GetViewRect().Height())));

				const UFont* Font = GEngine->GetMonospaceFont();
				const int32 FontSize = 8;

				auto MakeTextItem = [Font, FontSize](FVector2D Position, FStringView Text, const FLinearColor& Color, const FLinearColor& OutlineColor)
				{
					FCanvasTextStringViewItem TextItem(Position, Text, Font, Color);
					TextItem.bOutlined = true;
					TextItem.OutlineColor = OutlineColor;
					TextItem.SlateFontInfo = Font->GetLegacySlateFontInfo();
					TextItem.SlateFontInfo->Size = FontSize;
					return TextItem;
				};

				FVector2D MessageBoxSize;
				{
					FIntPoint MessageBoxCharacters(0, Messages.Num());
					for (const FString& Message : Messages)
					{
						MessageBoxCharacters.X = FMath::Max(MessageBoxCharacters.X, Message.Len());
					}

					// Measure a character by drawing it transparent.
					FCanvasTextStringViewItem MeasureItem = MakeTextItem(FVector2D::ZeroVector, TEXT("A"), FLinearColor::Transparent, FLinearColor::Transparent);
					Canvas.DrawItem(MeasureItem);
					MessageBoxSize = MeasureItem.DrawnSize * FVector2D(MessageBoxCharacters) + FVector2D(10, 10);
				}

				const int32 BaselineX = 10;
				int32 BaselineY = Canvas.GetViewRect().Height() - (Canvas.GetViewRect().Height() / 3);
				BaselineY = FMath::Min(BaselineY, Canvas.GetViewRect().Height() - int32(MessageBoxSize.Y + 10));

				Canvas.DrawTile(BaselineX / DPIScale, BaselineY / DPIScale, MessageBoxSize.X / DPIScale, MessageBoxSize.Y / DPIScale, 0, 0, 0, 0, FLinearColor(0.1f, 0.1f, 0.1f, 0.4f));

				double Y = 0;
				for (const FString& Message : Messages)
				{
					FCanvasTextStringViewItem TextItem = MakeTextItem(FVector2D(BaselineX / DPIScale, (BaselineY + Y) / DPIScale), Message, FLinearColor::White, FLinearColor::Black);
					Canvas.DrawItem(TextItem);
					Y += TextItem.DrawnSize.Y;
				}
			});
		}

		void ComposeStats(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, const Requests::FPendingResponse* StatsResponse)
		{
			const EVSMStatSection::Type Sections = FVirtualShadowMap::GetEnabledStatSections();
			FRDGBufferRef Stats = StatsResponse && !StatsResponse->Buffers.IsEmpty() ? StatsResponse->Buffers[0].Buffer : nullptr;
			if (!Stats || Sections == EVSMStatSection::None)
			{
				return;
			}

			RDG_EVENT_SCOPE(GraphBuilder, "VirtualShadowMapsStats");

			if (ShaderPrint::IsSupported(View.GetShaderPlatform()))
			{
				static const FLazyName ContextName(TEXT("VirtualShadowMapStats"));

				// The histogram is drawn with triangles.
				ShaderPrint::RequestSpaceForTriangles(8192);

				const FShaderPrintData& ShaderPrintData = ShaderPrint::GetOrCreateShaderPrintData(GraphBuilder, View, ContextName);
				if (ShaderPrint::IsEnabled(ShaderPrintData))
				{
					FVirtualSmPrintStatsCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FVirtualSmPrintStatsCS::FParameters>();
					ShaderPrint::SetParameters(GraphBuilder, ShaderPrintData, PassParameters->ShaderPrintStruct);
					PassParameters->InStatsBuffer = GraphBuilder.CreateSRV(Stats);
					PassParameters->ShowStatsValue = int32(Sections);

					FComputeShaderUtils::AddPass(
						GraphBuilder,
						RDG_EVENT_NAME("VSM Print Stats"),
						View.ShaderMap->GetShader<FVirtualSmPrintStatsCS>(),
						PassParameters,
						FIntVector(1, 1, 1));

					// The stats are screen space: a depth texture is only needed to bind.
					ShaderPrint::DrawView(GraphBuilder, View, ContextName, Output, FScreenPassTexture(GSystemTextures.GetDepthDummy(GraphBuilder)));
				}
			}

			if (Sections & EVSMStatSection::Clusters)
			{
				const FVirtualShadowMapStatsResponseData* Data = StatsResponse->Data.GetPtr<FVirtualShadowMapStatsResponseData>();
				if (Data && !Data->NPFDiagnosticMessages.IsEmpty())
				{
					AddNPFDiagnosticsPass(GraphBuilder, View, Output, Data->NPFDiagnosticMessages);
				}
			}
		}
#endif // VSM_ENABLE_VISUALIZATION

		class FVirtualShadowMapViewModeCompositor final : public IRenderTargetViewModeCompositor
		{
		public:
			virtual bool AddRequests(FSceneRenderer& Renderer) override
			{
#if VSM_ENABLE_VISUALIZATION
				bool bHasRequests = false;
				ViewRequests.SetNum(Renderer.Views.Num());
				for (int32 ViewIndex = 0; ViewIndex < Renderer.Views.Num(); ++ViewIndex)
				{
					FViewRequests& Requested = ViewRequests[ViewIndex];

					// The stats were printed in the first view.
					if (ViewIndex == 0 && FVirtualShadowMap::GetEnabledStatSections() != EVSMStatSection::None)
					{
						Requested.Stats = AddViewRequest(Renderer, ViewIndex, Endpoints::Stats);
						bHasRequests = true;
					}

					Requested.ModeID = GetModeID(Renderer.Views[ViewIndex]);
					if (Requested.ModeID == INDEX_NONE)
					{
						continue;
					}

					if (Requested.ModeID == VIRTUAL_SHADOW_MAP_VISUALIZE_OVERVIEW)
					{
						// The tiles are small, so the visualizations don't need to be produced at full resolution.
						const float OverviewScale = 0.4f;
						for (int32 OverviewModeID : GetVirtualShadowMapVisualizationData().GetOverviewModeIDs())
						{
							if (const FVisualizationEndpoint* Endpoint = FindEndpoint(OverviewModeID))
							{
								Requested.Visualizations.Add({ OverviewModeID, AddViewRequest(Renderer, ViewIndex, Endpoint->Offer.EndpointName, OverviewScale) });
							}
						}
					}
					else if (const FVisualizationEndpoint* Endpoint = FindEndpoint(Requested.ModeID))
					{
						Requested.Visualizations.Add({ Requested.ModeID, AddViewRequest(Renderer, ViewIndex, Endpoint->Offer.EndpointName) });
					}

					// The scene color tells the encoding of the image to composite onto, and with the authoring overlay, layers the single visualizations.
					Requested.SceneColor = AddViewRequest(Renderer, ViewIndex, PostProcess::Endpoints::SceneColor);
					if (Requested.ModeID != VIRTUAL_SHADOW_MAP_VISUALIZE_OVERVIEW)
					{
						Requested.AuthoringOverlay = AddViewRequest(Renderer, ViewIndex, PostProcess::Endpoints::AuthoringOverlay);
					}
					bHasRequests = true;
				}
				return bHasRequests;
#else
				return false;
#endif
			}

			virtual void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FScreenPassRenderTarget& Output) const override
			{
#if VSM_ENABLE_VISUALIZATION
				const FViewInfo& View = Renderer.Views[ViewIndex];
				const FViewRequests& Requested = ViewRequests[ViewIndex];

				if (Requested.ModeID != INDEX_NONE)
				{
					// Scene color is encoded like the image it ends up in.
					const Requests::FPendingResponse* SceneColorResponse = GetResponse(Renderer, Requested.SceneColor);
					const FSceneColorResponseData* SceneColorData = SceneColorResponse ? SceneColorResponse->Data.GetPtr<FSceneColorResponseData>() : nullptr;
					const EDisplayColorEncoding OutputEncoding = SceneColorData ? SceneColorData->Encoding : EDisplayColorEncoding::OutputDevice;

					if (Requested.ModeID == VIRTUAL_SHADOW_MAP_VISUALIZE_OVERVIEW)
					{
						TArray<FVisualizationTexture, TInlineAllocator<8>> Tiles;
						for (const FVisualizationRequest& Visualization : Requested.Visualizations)
						{
							const FScreenPassTexture Texture = GetTexture(GetResponse(Renderer, Visualization.Request));
							if (Texture.IsValid())
							{
								Tiles.Add({ Visualization.ModeID, Texture });
							}
						}
						ComposeOverview(GraphBuilder, View, Output, OutputEncoding, Tiles);
					}
					else if (!Requested.Visualizations.IsEmpty())
					{
						ComposeSingle(
							GraphBuilder,
							View,
							Output,
							OutputEncoding,
							Requested.ModeID,
							GetResponse(Renderer, Requested.Visualizations[0].Request),
							GetTexture(SceneColorResponse),
							GetTexture(GetResponse(Renderer, Requested.AuthoringOverlay)));
					}
				}

				ComposeStats(GraphBuilder, View, Output, GetResponse(Renderer, Requested.Stats));
#endif
			}

		private:
#if VSM_ENABLE_VISUALIZATION
			struct FVisualizationRequest
			{
				int32 ModeID;
				TSharedRef<const Requests::FRequest> Request;
			};

			struct FViewRequests
			{
				/** VIRTUAL_SHADOW_MAP_VISUALIZE_*, or INDEX_NONE. */
				int32 ModeID = INDEX_NONE;

				/** The overview visualizations in tile order, or the single one. */
				TArray<FVisualizationRequest, TInlineAllocator<8>> Visualizations;

				TSharedPtr<const Requests::FRequest> SceneColor;
				TSharedPtr<const Requests::FRequest> AuthoringOverlay;
				TSharedPtr<const Requests::FRequest> Stats;
			};

			/** Per view. */
			TArray<FViewRequests, TInlineAllocator<1>> ViewRequests;
#endif
		};
	}

	TUniquePtr<IRenderTargetViewModeCompositor> CreateRenderTargetViewModeCompositor()
	{
		return MakeUnique<FVirtualShadowMapViewModeCompositor>();
	}
}

#undef LOCTEXT_NAMESPACE

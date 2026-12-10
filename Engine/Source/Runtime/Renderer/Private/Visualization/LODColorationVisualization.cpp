// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LODColorationVisualization.h"
#include "DebugViewModeVisualizationInternal.h"

#if UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES

#include "UnrealEngine.h"
#include "DebugViewModeRendering.h"
#include "SceneRendering.h"

namespace UE::Private
{
static void DrawLODBox(FCanvas& Canvas, int32 PosX, int32 PosY, int32 SizeX, int32 SizeY, const FLinearColor& Color, int32 LODValue)
{
	// the color coded tile
	Canvas.DrawTile(PosX, PosY, SizeX, SizeY, 0, 0, 1, 1, Color);

	// and the lil number label that goes on it
	const UFont* StatsFont = GetStatsFont();
	const FString LODString = FString::FromInt(LODValue);
	int32 TextSizeX = 0, TextSizeY = 0;
	StringSize(StatsFont, TextSizeX, TextSizeY, LODString);
	Canvas.DrawShadowedText(
		PosX + (SizeX / 2) - (TextSizeX / 2), 
		PosY + (SizeY / 2) - (TextSizeY / 2), 
		FText::FromString(LODString), 
		StatsFont, 
		FLinearColor(0.7f, 0.7f, 0.7f));
}
} //! namespace

/** Draws the legend of the LOD coloration debug view mode with this LOD source over the output. */
static void AddLODColorationLegendPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FScreenPassRenderTarget& Output, EDebugViewLODSource LODSource)
{
	TArrayView<const FLinearColor> Colors;
	if (const TArray<FLinearColor>* LODColors = GetDebugViewLODColors(LODSource))
	{
		Colors = *LODColors;
	}

	FString Title;
	FString LeftLabel;
	FString RightLabel;
	switch (LODSource)
	{
	case EDebugViewLODSource::StreamingTextureDeficit:
		Title = TEXT("Streaming Texture Deficit (Wanted - Resident)");
		LeftLabel = TEXT("Fully Streamed");
		RightLabel = TEXT("Starved");
		break;
	case EDebugViewLODSource::StreamingTextureResidency:
		Title = TEXT("Streaming Texture Residency (Max - Resident)");
		LeftLabel = TEXT("All Mips Loaded");
		RightLabel = TEXT("Most Mips Missing");
		break;
	case EDebugViewLODSource::StreamingMeshLODDeficit:
		Title = TEXT("Streaming Mesh LOD Deficit (Wanted - Resident)");
		LeftLabel = TEXT("Fully Streamed");
		RightLabel = TEXT("Starved");
		break;
	case EDebugViewLODSource::StreamingMeshLODResidency:
		Title = TEXT("Streaming Mesh LOD Residency (Max - Resident)");
		LeftLabel = TEXT("All LODs Loaded");
		RightLabel = TEXT("Most LODs Missing");
		break;
	default:
		break;
	}

	AddDrawCanvasPass(GraphBuilder, RDG_EVENT_NAME("LODColorationLegend"), View, FScreenPassRenderTarget(Output, ERenderTargetLoadAction::ELoad),
		[Colors, Title = MoveTemp(Title), LeftLabel = MoveTemp(LeftLabel), RightLabel = MoveTemp(RightLabel)](FCanvas& Canvas)
	{
		// The canvas viewport is the output view rect, so the legend is placed relative to it, in DPI-scaled units.
		const FIntRect& CanvasViewRect = Canvas.GetViewRect();
		const float DPIScale = Canvas.GetDPIScale();
		Canvas.SetBaseTransform(FMatrix(FScaleMatrix(DPIScale) * Canvas.CalcBaseTransform2D(CanvasViewRect.Width(), CanvasViewRect.Height())));
		const FIntRect OutputViewRect(FIntPoint::ZeroValue, FIntPoint(FMath::FloorToInt32(CanvasViewRect.Width() / DPIScale), FMath::FloorToInt32(CanvasViewRect.Height() / DPIScale)));

		const int32 NumColors = Colors.Num();
		const UFont* StatsFont = GetStatsFont();

		// some named variables make size calculations easy to follow
		const int32 BorderWidth = 2;
		const int32 OffsetFromViewBottom = 50;
		const int32 SectionWidth = 50;
		const int32 LegendHeight = 20;

		// figuring out size + placement
		const int32 LegendWidth = SectionWidth * NumColors;
		const int32 LegendHalfWidth = LegendWidth / 2;

		const int32 LegendPosX = OutputViewRect.Min.X + (OutputViewRect.Width() / 2) - LegendHalfWidth;
		const int32 LegendPosY = OutputViewRect.Max.Y - OffsetFromViewBottom;

		// draw title above the legend bar
		if (!Title.IsEmpty())
		{
			int32 TitleSizeX = 0, TitleSizeY = 0;
			StringSize(StatsFont, TitleSizeX, TitleSizeY, Title);
			Canvas.DrawShadowedText(
				LegendPosX + LegendHalfWidth - TitleSizeX * 0.5f,
				LegendPosY - TitleSizeY - 4.0f,
				FText::FromString(Title),
				StatsFont,
				FLinearColor::White);
		}

		// draw a thin black border around our legend
		Canvas.DrawTile(LegendPosX - BorderWidth, LegendPosY - BorderWidth, LegendWidth + BorderWidth*2, LegendHeight + BorderWidth*2, 0, 0, 1, 1, FLinearColor::Black);

		// and then the color coded boxes with their associated LOD number
		for (int32 i = 0; i < NumColors; ++i)
		{
			UE::Private::DrawLODBox(Canvas, LegendPosX + (SectionWidth * i), LegendPosY, SectionWidth, LegendHeight, Colors[i], i);
		}

		// draw endpoint labels below the legend bar
		const float LabelY = LegendPosY + LegendHeight + 4.0f;
		if (!LeftLabel.IsEmpty())
		{
			Canvas.DrawShadowedText(
				LegendPosX,
				LabelY,
				FText::FromString(LeftLabel),
				StatsFont,
				FLinearColor::White);
		}
		if (!RightLabel.IsEmpty())
		{
			int32 RightSizeX = 0, RightSizeY = 0;
			StringSize(StatsFont, RightSizeX, RightSizeY, RightLabel);
			Canvas.DrawShadowedText(
				LegendPosX + LegendWidth - RightSizeX,
				LabelY,
				FText::FromString(RightLabel),
				StatsFont,
				FLinearColor::White);
		}
	});
}

namespace UE::Renderer::DebugViewModes::LODColoration
{
	using Private::FEndpointMode;

	TConstArrayView<FEndpointMode> GetEndpointModes()
	{
		static const FEndpointMode EndpointModes[] =
		{
			{
				.Mode = DVSM_LODColoration,
				.LODSource = EDebugViewLODSource::LOD,
				.Endpoint = LODColorationEndpoint,
				.Output = ColorEndpointOutput,
				.Description = INVTEXT(
					"The LOD each mesh is drawn with.\n"
					"Color: RGBA16F at render resolution:\n"
					" RGB: linear color LODColorationColors[LOD] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive\n"
					" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
					"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
					"Not Nanite geometry, which is black.\n"
					"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
			},
			{
				.Mode = DVSM_LODColoration,
				.LODSource = EDebugViewLODSource::HLOD,
				.Endpoint = HLODColorationEndpoint,
				.Output = ColorEndpointOutput,
				.Description = INVTEXT(
					"The HLOD level each mesh is drawn with.\n"
					"Color: RGBA16F at render resolution:\n"
					" RGB: linear color HLODColorationColors[Index] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
					"      Index: 0 not part of an HLOD, 1 part of an HLOD but drawn outside of it, 2 + N HLOD level N\n"
					" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
					"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
					"Not Nanite geometry, which is black.\n"
					"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
			},
			{
				.Mode = DVSM_StreamingDeficit,
				.LODSource = EDebugViewLODSource::StreamingTextureDeficit,
				.Endpoint = StreamingTextureDeficitEndpoint,
				.Output = ColorEndpointOutput,
				.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
				.Description = INVTEXT(
					"How many mips the textures of each material are missing, relative to the mips the texture streamer wants.\n"
					"Color: RGBA16F at render resolution:\n"
					" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
					"      Deficit: the largest number of wanted mips not resident, over the material's streamed textures\n"
					" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
					"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
					"Nanite geometry is colored by the same deficit, without the base color.\n"
					"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
			},
			{
				.Mode = DVSM_StreamingDeficit,
				.LODSource = EDebugViewLODSource::StreamingTextureResidency,
				.Endpoint = StreamingTextureResidencyEndpoint,
				.Output = ColorEndpointOutput,
				.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
				.Description = INVTEXT(
					"How many mips the textures of each material are missing, relative to all their mips.\n"
					"Color: RGBA16F at render resolution:\n"
					" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
					"      Deficit: the largest number of mips not resident, over the material's streamed textures\n"
					" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
					"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
					"Nanite geometry is colored by the same deficit, without the base color.\n"
					"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
			},
			{
				.Mode = DVSM_StreamingDeficit,
				.LODSource = EDebugViewLODSource::StreamingMeshLODDeficit,
				.Endpoint = StreamingMeshLODDeficitEndpoint,
				.Output = ColorEndpointOutput,
				.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
				.Description = INVTEXT(
					"How many LODs each mesh is missing, relative to the LODs the mesh streamer wants.\n"
					"Color: RGBA16F at render resolution:\n"
					" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
					"      Deficit: the number of wanted LODs not resident\n"
					" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
					"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
					"Nanite geometry is colored by the same deficit, without the base color.\n"
					"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
			},
			{
				.Mode = DVSM_StreamingDeficit,
				.LODSource = EDebugViewLODSource::StreamingMeshLODResidency,
				.Endpoint = StreamingMeshLODResidencyEndpoint,
				.Output = ColorEndpointOutput,
				.NaniteMode = Nanite::EDebugViewMode::StreamingDeficit,
				.Description = INVTEXT(
					"How many LODs each mesh is missing, relative to all its LODs.\n"
					"Color: RGBA16F at render resolution:\n"
					" RGB: linear color StreamingDeficitColors[min(Deficit, 7)] of the engine ini, times 0.05 + 0.95 x luminance of the material's base color + emissive.\n"
					"      Deficit: the number of LODs not resident\n"
					" A: material opacity (additive materials: 0.05 + 0.95 x emissive luminance)\n"
					"Translucent draws blend over the color behind them. Black where nothing is drawn.\n"
					"Nanite geometry is colored by the same deficit, without the base color.\n"
					"Not with ray traced overlays or mobile multi-view, not in shipping builds."),
			},
		};
		return EndpointModes;
	}

	void Compose(FRDGBuilder& GraphBuilder, const FSceneRenderer& Renderer, int32 ViewIndex, const FEndpointMode& EndpointMode,
		const FScreenPassTexture& DebugView, const FScreenPassTexture& AuthoringOverlay, const FScreenPassRenderTarget& Output, EDisplayColorEncoding OutputEncoding)
	{
		const FViewInfo& View = Renderer.Views[ViewIndex];
		Private::AddColorLayersPass(GraphBuilder, View, DebugView, AuthoringOverlay, Output, OutputEncoding);
		AddLODColorationLegendPass(GraphBuilder, View, Output, EndpointMode.LODSource);
	}
}

#endif // UE_WITH_RENDER_VISUALIZATION && WITH_DEBUG_VIEW_MODES

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintViewportSettings.h"
#include "ShowFlags/VisualizeShowFlags.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "EditorViewportClient.h"
#include "Engine/Texture.h"
#include "MeshPaintMode.h"
#include "MeshPaintStrokeToolBase.h"
#include "MeshPaintVisualize.h"
#include "MeshPaintWorldChannel.h"
#include "MeshPaintingToolsetTypes.h"

namespace UE::MeshPaintEditorMode
{
	void SetViewportColorMode(EMeshPaintDataColorViewMode InColorViewMode, FEditorViewportClient* InViewportClient, UInteractiveTool const* InActiveTool)
	{
		if (!InViewportClient->IsPerspective())
		{
			return;
		}

		// show flags forced on during vertex color modes
		if (InColorViewMode == EMeshPaintDataColorViewMode::Normal)
		{
			if (InViewportClient->EngineShowFlags.As<FPrimitiveShowFlags>().VertexColors)
			{
				// Clear the flags relevant to vertex color modes
				InViewportClient->EngineShowFlags.AsMutable<FPrimitiveShowFlags>().SetVertexColors(false);
				InViewportClient->CurrentNaniteVisualizationMode = NAME_None;

				// Restore the vertex color mode flags that were set when we last entered vertex color mode
				ApplyViewMode(InViewportClient->GetViewMode(), InViewportClient->IsPerspective(), InViewportClient->EngineShowFlags);

				MeshPaintVisualize::SetPaintMode(EMeshPaintVisualizePaintMode::VertexColor);
				MeshPaintVisualize::SetShowMode(EMeshPaintVisualizeShowMode::ShowAll);
				MeshPaintVisualize::SetChannelMode(EVertexColorViewMode::Color);
				MeshPaintVisualize::SetTextureAsset(nullptr);
			}
			return;
		}

		InViewportClient->EngineShowFlags.AsMutable<FPrimitiveShowFlags>().SetVertexColors(true);

		MeshPaintVisualize::SetShowMode(EMeshPaintVisualizeShowMode::ShowSelected);

		switch (InColorViewMode)
		{
		case EMeshPaintDataColorViewMode::RGB:
			MeshPaintVisualize::SetChannelMode(EVertexColorViewMode::Color);
			break;
		case EMeshPaintDataColorViewMode::Alpha:
			MeshPaintVisualize::SetChannelMode(EVertexColorViewMode::Alpha);
			break;
		case EMeshPaintDataColorViewMode::Red:
			MeshPaintVisualize::SetChannelMode(EVertexColorViewMode::Red);
			break;
		case EMeshPaintDataColorViewMode::Green:
			MeshPaintVisualize::SetChannelMode(EVertexColorViewMode::Green);
			break;
		case EMeshPaintDataColorViewMode::Blue:
			MeshPaintVisualize::SetChannelMode(EVertexColorViewMode::Blue);
			break;
		}

		// Without a paint tool, what the palette paints is shown, vertex colors outside the mode.
		FMeshPaintViewportVisualization Visualization;
		if (UMeshPaintStrokeToolBase const* StrokeTool = Cast<UMeshPaintStrokeToolBase>(InActiveTool))
		{
			StrokeTool->GetViewportVisualization(Visualization);
		}
		else if (UMeshPaintMode const* MeshPaintMode = UMeshPaintMode::GetMeshPaintMode())
		{
			UMeshPaintMode::GetPaletteViewportVisualization(MeshPaintMode->GetCurrentPaletteName(), Visualization);
		}

		static FName NAME_VertexColor("VertexColor");
		static FName NAME_MeshPaintTexture("MeshPaintTexture");

		// A world channel shows on every surface, projected from world XY, in the channels it writes.
		if (Visualization.WorldChannel.IsSet())
		{
			UE::MeshPaintingCore::FMeshPaintWorldChannelMapping const& Mapping = Visualization.WorldChannel.GetValue();
			const int32 NumChannels = (Mapping.bWriteRed ? 1 : 0) + (Mapping.bWriteGreen ? 1 : 0) + (Mapping.bWriteBlue ? 1 : 0) + (Mapping.bWriteAlpha ? 1 : 0);
			EVertexColorViewMode::Type ChannelMode = EVertexColorViewMode::Color;
			if (NumChannels == 1)
			{
				ChannelMode = Mapping.bWriteRed ? EVertexColorViewMode::Red : Mapping.bWriteGreen ? EVertexColorViewMode::Green : Mapping.bWriteBlue ? EVertexColorViewMode::Blue : EVertexColorViewMode::Alpha;
			}

			const bool bShown = Visualization.Texture != nullptr;
			MeshPaintVisualize::SetShowMode(EMeshPaintVisualizeShowMode::ShowAll);
			MeshPaintVisualize::SetChannelMode(ChannelMode);
			MeshPaintVisualize::SetPaintMode(EMeshPaintVisualizePaintMode::WorldChannel);
			MeshPaintVisualize::SetWorldChannelProjection(
				FVector4f(1.0f / (float)Mapping.UVToWorldScale.X, 1.0f / (float)Mapping.UVToWorldScale.Y, (float)Mapping.WorldToUVBias.X, (float)Mapping.WorldToUVBias.Y),
				FVector4f((float)Mapping.ClampUVMin.X, (float)Mapping.ClampUVMin.Y, (float)Mapping.ClampUVMax.X, (float)Mapping.ClampUVMax.Y));
			MeshPaintVisualize::SetTextureAsset(Visualization.Texture);
			MeshPaintVisualize::SetTextureCoordinateIndex(0);
			InViewportClient->EngineShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeNanite(bShown);
			InViewportClient->CurrentNaniteVisualizationMode = bShown ? NAME_MeshPaintTexture : NAME_None;
			return;
		}

		MeshPaintVisualize::SetPaintMode(Visualization.PaintMode);
		switch (Visualization.PaintMode)
		{
		case EMeshPaintVisualizePaintMode::TextureColor:
			InViewportClient->EngineShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeNanite(true);
			InViewportClient->CurrentNaniteVisualizationMode = NAME_MeshPaintTexture;
			break;
		case EMeshPaintVisualizePaintMode::TextureAsset:
			InViewportClient->EngineShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeNanite(Visualization.Texture != nullptr);
			InViewportClient->CurrentNaniteVisualizationMode = Visualization.Texture != nullptr ? NAME_MeshPaintTexture : NAME_None;
			break;
		default:
			InViewportClient->EngineShowFlags.AsMutable<FVisualizeShowFlags>().SetVisualizeNanite(true);
			InViewportClient->CurrentNaniteVisualizationMode = NAME_VertexColor;
			break;
		}

		MeshPaintVisualize::SetTextureAsset(Visualization.Texture);
		MeshPaintVisualize::SetTextureCoordinateIndex(Visualization.UVChannel);
	}

	void SetRealtimeViewport(FEditorViewportClient* ViewportClient, bool bRealtime)
	{
		if (ViewportClient != nullptr)
		{
			if (ViewportClient->IsPerspective())
			{
				static const FText SystemDisplayName = NSLOCTEXT("MeshPaint", "RealtimeOverrideMessage_MeshPaint", "Mesh Paint");
				if (bRealtime)
				{
					if (!ViewportClient->HasRealtimeOverride(SystemDisplayName))
					{
						ViewportClient->AddRealtimeOverride(bRealtime, SystemDisplayName);
					}
				}
				else
				{
					if (ViewportClient->HasRealtimeOverride(SystemDisplayName))
					{
						ViewportClient->RemoveRealtimeOverride(SystemDisplayName);
					}
				}
			}
		}
	}
}

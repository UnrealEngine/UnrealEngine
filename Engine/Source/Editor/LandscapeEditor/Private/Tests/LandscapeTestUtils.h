// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "Engine/Texture2D.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeInfo.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Misc/Guid.h"
#include "ShaderCompiler.h"
#include "TextureCompiler.h"
#include "RenderCooker/TextureBuildData.h"

/** Helpers shared by the landscape tests */
namespace UE::Landscape::TestUtils
{
	/**
	 * The heights one component stores for itself in one of its heightmaps. Neighboring components each store their own copy of the vertices
	 * on the edge they share, and so do the subsections of a component
	 */
	struct FComponentHeights
	{
		// The component's first vertex, which is its key in ULandscapeInfo::XYtoComponentMap times the component size
		FIntPoint SectionBase = FIntPoint::ZeroValue;
		int32 NumSubsections = 0;
		int32 SubsectionSizeQuads = 0;
		// One height per texel, row by row
		TArray<uint16> Heights;

		int32 GetNumTexelsPerAxis() const
		{
			return NumSubsections * (SubsectionSizeQuads + 1);
		}

		uint16 GetHeight(int32 InTexelX, int32 InTexelY) const
		{
			return Heights[InTexelX + InTexelY * GetNumTexelsPerAxis()];
		}

		// The landscape vertex a texel is a copy of. Each subsection has its own texels for all its vertices
		FIntPoint GetVertex(int32 InTexelX, int32 InTexelY) const
		{
			const FIntPoint Subsection(InTexelX / (SubsectionSizeQuads + 1), InTexelY / (SubsectionSizeQuads + 1));
			return SectionBase + FIntPoint(InTexelX, InTexelY) - Subsection;
		}
	};

	/**
	 * Reads every component's own copy of its vertices, straight from the source of its heightmap
	 * @param InEditLayerGuid The edit layer to read, or an invalid guid for the final (merged) heightmaps. A component that has no data for
	 *  the edit layer is read from its final heightmap, so the caller has to know that every component has the edit layer
	 * @param OutComponentHeights One entry per component of the landscape, in no particular order
	 * @return false when the heightmap of a component could not be read
	 */
	[[nodiscard]] inline bool ReadComponentHeights(const ULandscapeInfo& InLandscapeInfo, const FGuid& InEditLayerGuid,
		TArray<FComponentHeights>& OutComponentHeights)
	{
		OutComponentHeights.Reset();
		bool bAllRead = true;
		InLandscapeInfo.ForAllLandscapeComponents([&OutComponentHeights, &InEditLayerGuid, &bAllRead](ULandscapeComponent* InComponent)
		{
			// Several components can share one heightmap texture
			UTexture2D* Heightmap = InComponent->GetHeightmap(InEditLayerGuid);
			TArray64<uint8> MipData;
			if ((Heightmap == nullptr) || !Heightmap->GetPartial<FTextureBuildData>().Source.GetMipData(MipData, 0) || MipData.IsEmpty())
			{
				bAllRead = false;
				return;
			}

			const FColor* Texels = reinterpret_cast<const FColor*>(MipData.GetData());
			const int32 SizeU = Heightmap->GetPartial<FTextureBuildData>().Source.GetSizeX();
			const int32 SizeV = Heightmap->GetPartial<FTextureBuildData>().Source.GetSizeY();
			const FIntPoint TexelOffset(
				static_cast<int32>(InComponent->HeightmapScaleBias.Z * SizeU),
				static_cast<int32>(InComponent->HeightmapScaleBias.W * SizeV));

			FComponentHeights& ComponentHeights = OutComponentHeights.AddDefaulted_GetRef();
			ComponentHeights.SectionBase = InComponent->GetSectionBase();
			ComponentHeights.NumSubsections = InComponent->NumSubsections;
			ComponentHeights.SubsectionSizeQuads = InComponent->SubsectionSizeQuads;
			const int32 NumTexelsPerAxis = ComponentHeights.GetNumTexelsPerAxis();
			ComponentHeights.Heights.Reserve(NumTexelsPerAxis * NumTexelsPerAxis);
			for (int32 TexelY = 0; TexelY < NumTexelsPerAxis; ++TexelY)
			{
				for (int32 TexelX = 0; TexelX < NumTexelsPerAxis; ++TexelX)
				{
					const FColor& Texel = Texels[(TexelOffset.X + TexelX) + (TexelOffset.Y + TexelY) * SizeU];
					ComponentHeights.Heights.Add(static_cast<uint16>((Texel.R << 8) | Texel.G));
				}
			}
		});
		return bAllRead;
	}

	/**
	 * Updates the edit layers until the landscape is up to date, like the editor ticks would. Needs a GPU
	 * @return false when the landscape is still not up to date after several updates
	 */
	[[nodiscard]] inline bool Merge(ALandscape& InLandscape)
	{
		constexpr int32 MaxNumUpdates = 8;
		for (int32 UpdateIndex = 0; UpdateIndex < MaxNumUpdates; ++UpdateIndex)
		{
			FTextureCompilingManager::Get().FinishAllCompilation();
			if (GShaderCompilingManager != nullptr)
			{
				GShaderCompilingManager->FinishAllCompilation();
			}
			InLandscape.ForceUpdateLayersContent();
			if (InLandscape.IsUpToDate())
			{
				return true;
			}
		}
		return false;
	}

	/** @return the objects the last transaction of the editor's undo buffer recorded, i.e. the objects it called Modify() on */
	inline TArray<UObject*> GetObjectsOfLastTransaction()
	{
		TArray<UObject*> Objects;
		const int32 QueueLength = GEditor->Trans->GetQueueLength();
		if (QueueLength > 0)
		{
			if (const FTransaction* Transaction = GEditor->Trans->GetTransaction(QueueLength - 1))
			{
				Transaction->GetTransactionObjects(Objects);
			}
		}
		return Objects;
	}
}

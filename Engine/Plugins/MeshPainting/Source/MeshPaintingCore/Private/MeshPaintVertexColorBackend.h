// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "Templates/SharedPointer.h"

namespace UE::MeshPaintingCore
{
	struct FBrushFrame;
}

namespace UE::MeshPaintingCore::Private
{
	/**
	 * Paints per instance vertex colors on the CPU, through the component adapters.
	 * A stroke is a layer over the colors the vertices had when it began, as for a texture stroke: the brush strength is
	 * the opacity of the whole stroke, however many of its dabs reach a vertex.
	 */
	class FVertexColorBackend final : public IMeshPaintTargetBackend
	{
	public:
		/** @param InSession	Optional session whose paint adapters are shared. */
		explicit FVertexColorBackend(const int32 InLODIndex, FMeshPaintSession* InSession = nullptr);

		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
		virtual bool Fill(FMeshPaintBrush const& InBrush) override;
		virtual void UpdatePreview() override;
		virtual void Commit(FMeshPaintCommitCompletion InOnComplete) override;
		virtual void Cancel() override;
		virtual void GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const override;
		virtual TArray<FMeshPaintSample> Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const override;

	private:
		struct FTarget
		{
			FMeshPaintTargetKey Key;
			TSharedPtr<IMeshPaintComponentAdapter> Adapter;
			/** Unquantized colors, which Sample reads. Filled when the first dab changes the target. */
			TArray<FLinearColor> Colors;
			/** Colors before the stroke, which the stroke layer is composed over, and which Cancel restores. */
			TArray<FColor> OriginalColors;
			/** The paint of the stroke per vertex: its color, and how much of it shows. */
			TArray<FStrokeLayerTexel> Layers;
			/** A dab changed the target, so its undo state is recorded and Colors is filled. */
			bool bPainted = false;
			/** The adapter is between PreEdit and PostEdit: colors can be written but the component doesn't render them. */
			bool bEditing = false;
			/**
			 * The adapter hands changed colors to the renderer, and the first PostEdit of the stroke is behind: the component
			 * renders while it is painted, with no further PreEdit and PostEdit.
			 */
			bool bLive = false;
			/** Vertices written since the renderer last got the colors. A vertex can be listed more than once. */
			TArray<int32> ChangedVertices;
			/** Per vertex, the number of the last dab that gathered it, so a dab gathers a vertex once. */
			TArray<uint32> VertexDabNumbers;
			uint32 DabNumber = 0;
		};

		void BeginEdit(FTarget& InOutTarget);
		void EndEdit(FTarget& InOutTarget);
		void ApplyDab(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush);
		/** Adds coverage of a color to the stroke layer of a vertex and writes the vertex. The target is being edited. */
		void PaintVertex(FTarget& InOutTarget, const int32 InVertexIndex, FLinearColor const& InColor, const float InCoverage, FMeshPaintBrush const& InBrush);

		FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		/** Reused by every dab. */
		TArray<int32> CandidateVertices;
		TArray<TPair<int32, float>> InfluencedVertices;
		int32 LODIndex = 0;
		/** From the brush of the last dab batch. */
		bool bPropagateToLODs = false;
	};
}

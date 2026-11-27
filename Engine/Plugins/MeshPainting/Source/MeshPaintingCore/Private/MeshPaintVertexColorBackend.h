// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Math/Color.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "Templates/SharedPointer.h"

namespace UE::MeshPaintingCore
{
	struct FBrushFrame;
}

namespace UE::MeshPaintingCore::Private
{
	/** Paints per instance vertex colors on the CPU, through the component adapters. */
	class FVertexColorBackend final : public IMeshPaintTargetBackend
	{
	public:
		/** @param InSession	Optional session whose paint adapters are shared. */
		explicit FVertexColorBackend(const int32 InLODIndex, FMeshPaintSession* InSession = nullptr);

		virtual bool BeginTarget(FMeshPaintTargetKey const& InKey) override;
		virtual void ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush) override;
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
			/** Unquantized colors, so small amounts accumulate across dabs. Filled when the first dab changes the target. */
			TArray<FLinearColor> Colors;
			/** Colors before the stroke, restored by Cancel. */
			TArray<FColor> OriginalColors;
			/** A dab changed the target, so its undo state is recorded and Colors is filled. */
			bool bPainted = false;
			/** The adapter is between PreEdit and PostEdit: colors can be written but the component doesn't render them. */
			bool bEditing = false;
		};

		void BeginEdit(FTarget& InOutTarget);
		void EndEdit(FTarget& InOutTarget);
		void ApplyDab(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush);

		FAdapterCache OwnAdapterCache;
		/** The cache of the session, or the backend's own. */
		FAdapterCache& AdapterCache;
		TArray<FTarget> Targets;
		int32 LODIndex = 0;
		/** From the brush of the last dab batch. */
		bool bPropagateToLODs = false;
	};
}

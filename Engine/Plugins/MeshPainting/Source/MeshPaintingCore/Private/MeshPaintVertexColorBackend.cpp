// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintVertexColorBackend.h"

#include "ComponentReregisterContext.h"
#include "Components/MeshComponent.h"
#include "Containers/Set.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintSession.h"
#include "MeshPaintDataOps.h"

namespace UE::MeshPaintingCore::Private
{
	FVertexColorBackend::FVertexColorBackend(const int32 InLODIndex, FMeshPaintSession* InSession)
		: AdapterCache((InSession != nullptr) ? InSession->GetAdapterCache() : OwnAdapterCache)
		, LODIndex(InLODIndex)
	{
	}

	bool FVertexColorBackend::BeginTarget(FMeshPaintTargetKey const& InKey)
	{
		UMeshComponent* Component = InKey.Component.Get();
		if (Component == nullptr)
		{
			return false;
		}
		if (Targets.ContainsByPredicate([&InKey](FTarget const& InTarget) { return InTarget.Key == InKey; }))
		{
			return true;
		}

		TSharedPtr<IMeshPaintComponentAdapter> Adapter = AdapterCache.FindOrCreate(Component, LODIndex);
		if (!Adapter.IsValid() || !Adapter->SupportsVertexPaint() || !HasMatchingVertexLayout(Component, *Adapter, LODIndex))
		{
			return false;
		}

		FTarget& NewTarget = Targets.AddDefaulted_GetRef();
		NewTarget.Key = InKey;
		NewTarget.Adapter = MoveTemp(Adapter);
		return true;
	}

	void FVertexColorBackend::BeginEdit(FTarget& InOutTarget)
	{
		if (InOutTarget.bEditing)
		{
			return;
		}

		IMeshPaintComponentAdapter& Adapter = *InOutTarget.Adapter;

		// Creates the instance color buffers if needed, records the component for undo and releases the render data.
		Adapter.PreEdit();
		InOutTarget.bEditing = true;

		if (InOutTarget.bPainted)
		{
			return;
		}

		const int32 NumVertices = Adapter.GetMeshVertices().Num();
		InOutTarget.Colors.SetNumUninitialized(NumVertices);
		InOutTarget.OriginalColors.SetNumUninitialized(NumVertices);
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			FColor Color = FColor::White;
			Adapter.GetVertexColor(VertexIndex, Color, true);
			InOutTarget.OriginalColors[VertexIndex] = Color;
			InOutTarget.Colors[VertexIndex] = Color.ReinterpretAsLinear();
		}
		InOutTarget.bPainted = true;
	}

	void FVertexColorBackend::EndEdit(FTarget& InOutTarget)
	{
		if (!InOutTarget.bEditing)
		{
			return;
		}

		InOutTarget.Adapter->PostEdit();
		InOutTarget.bEditing = false;
	}

	void FVertexColorBackend::ApplyDab(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush)
	{
		IMeshPaintComponentAdapter& Adapter = *InOutTarget.Adapter;
		const FMatrix ComponentToWorld = Adapter.GetComponentToWorldMatrix();
		const bool bMirrored = IsMirrored(ComponentToWorld);
		TArray<FVector> const& Vertices = Adapter.GetMeshVertices();
		TArray<uint32> const& Indices = Adapter.GetMeshIndices();

		TSet<int32> CandidateVertices;
		for (const uint32 TriangleIndex : FindTrianglesInSphere(Adapter, ComponentToWorld, InFrame.Location, GetBrushBoundsRadius(InFrame)))
		{
			const int32 VertexIndices[3] = { (int32)Indices[TriangleIndex * 3 + 0], (int32)Indices[TriangleIndex * 3 + 1], (int32)Indices[TriangleIndex * 3 + 2] };
			if (InBrush.bOnlyFrontFacing)
			{
				const FVector FrontFaceNormal = GetFrontFaceNormal(
					ComponentToWorld.TransformPosition(Vertices[VertexIndices[0]]),
					ComponentToWorld.TransformPosition(Vertices[VertexIndices[1]]),
					ComponentToWorld.TransformPosition(Vertices[VertexIndices[2]]),
					bMirrored);
				if (FVector::DotProduct(FrontFaceNormal, InFrame.Normal) <= 0.0)
				{
					continue;
				}
			}
			CandidateVertices.Add(VertexIndices[0]);
			CandidateVertices.Add(VertexIndices[1]);
			CandidateVertices.Add(VertexIndices[2]);
		}

		TArray<TPair<int32, float>> InfluencedVertices;
		for (const int32 VertexIndex : CandidateVertices)
		{
			const float Amount = ComputePaintAmount(InFrame, ComponentToWorld.TransformPosition(Vertices[VertexIndex]));
			if (Amount > 0.0f)
			{
				InfluencedVertices.Emplace(VertexIndex, Amount);
			}
		}

		if (InfluencedVertices.IsEmpty())
		{
			return;
		}

		BeginEdit(InOutTarget);

		for (TPair<int32, float> const& Influenced : InfluencedVertices)
		{
			FLinearColor& Color = InOutTarget.Colors[Influenced.Key];
			BlendVertexColor(InBrush, InFrame.Color, Influenced.Value, Color);
			Adapter.SetVertexColor(Influenced.Key, Color.QuantizeRound(), true);
		}
	}

	void FVertexColorBackend::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush)
	{
		bPropagateToLODs = InBrush.bPropagateToLODs;

		for (FMeshPaintDab const& Dab : InDabs)
		{
			const FBrushFrame Frame = MakeBrushFrame(InBrush, Dab);
			const double BoundsRadius = GetBrushBoundsRadius(Frame);

			for (FTarget& Target : Targets)
			{
				UMeshComponent const* Component = Target.Key.Component.Get();
				if (Component == nullptr || !DoesComponentOverlapSphere(Component, Frame.Location, BoundsRadius))
				{
					continue;
				}

				ApplyDab(Target, Frame, InBrush);
			}
		}
	}

	void FVertexColorBackend::UpdatePreview()
	{
		// The component can't render its colors while they are being edited. The next dab that reaches the target starts editing again.
		for (FTarget& Target : Targets)
		{
			if (Target.Key.Component.IsValid())
			{
				EndEdit(Target);
			}
		}
	}

	void FVertexColorBackend::Commit(FMeshPaintCommitCompletion InOnComplete)
	{
		for (FTarget& Target : Targets)
		{
			UMeshComponent* Component = Target.Key.Component.Get();
			if (!Target.bPainted || Component == nullptr)
			{
				continue;
			}

			EndEdit(Target);

			if (bPropagateToLODs && LODIndex == 0)
			{
				ApplyVertexColorsToAllLODs(*Target.Adapter, Component);
				FComponentReregisterContext ReregisterContext(Component);
			}
		}
		Targets.Reset();

		if (InOnComplete)
		{
			InOnComplete();
		}
	}

	void FVertexColorBackend::Cancel()
	{
		for (FTarget& Target : Targets)
		{
			if (!Target.bPainted || !Target.Key.Component.IsValid())
			{
				continue;
			}

			// Instance color buffers created by the first edit stay, holding the colors the component rendered before the stroke.
			BeginEdit(Target);
			for (int32 VertexIndex = 0; VertexIndex < Target.OriginalColors.Num(); ++VertexIndex)
			{
				Target.Adapter->SetVertexColor(VertexIndex, Target.OriginalColors[VertexIndex], true);
			}
			EndEdit(Target);
		}
		Targets.Reset();
	}

	void FVertexColorBackend::GetPaintedTargets(TArray<FMeshPaintTargetKey>& OutKeys) const
	{
		for (FTarget const& Target : Targets)
		{
			if (Target.bPainted && Target.Key.Component.IsValid())
			{
				OutKeys.Add(Target.Key);
			}
		}
	}

	TArray<FMeshPaintSample> FVertexColorBackend::Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance) const
	{
		TArray<FSurface> Surfaces;
		Surfaces.Reserve(Targets.Num());
		for (FTarget const& Target : Targets)
		{
			Surfaces.Add({ Target.Key.Component.Get(), Target.Adapter.Get() });
		}

		TArray<FMeshPaintSample> Samples;
		Samples.SetNum(InLocations.Num());
		for (int32 LocationIndex = 0; LocationIndex < InLocations.Num(); ++LocationIndex)
		{
			const FClosestSurfacePoint Closest = FindClosestSurfacePoint(Surfaces, InLocations[LocationIndex], FMath::Max(InMaxDistance, 0.0f));
			if (!Closest.IsValid())
			{
				continue;
			}

			FTarget const& Target = Targets[Closest.SurfaceIndex];
			FLinearColor Color = FLinearColor::Transparent;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 VertexIndex = Closest.VertexIndices[Corner];
				FLinearColor CornerColor;
				if (Target.bPainted)
				{
					CornerColor = Target.Colors[VertexIndex];
				}
				else
				{
					// Mesh colors first, then instance colors where the component has them.
					FColor VertexColor = FColor::White;
					Target.Adapter->GetVertexColor(VertexIndex, VertexColor, false);
					Target.Adapter->GetVertexColor(VertexIndex, VertexColor, true);
					CornerColor = VertexColor.ReinterpretAsLinear();
				}
				Color += CornerColor * (float)Closest.Barycentrics[Corner];
			}

			FMeshPaintSample& Result = Samples[LocationIndex];
			Result.bValid = true;
			Result.Color = Color;
			Result.Location = Closest.Location;
		}
		return Samples;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintVertexColorBackend.h"

#include "ComponentReregisterContext.h"
#include "Components/MeshComponent.h"
#include "Containers/Set.h"
#include "IMeshPaintComponentAdapter.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintSession.h"
#include "MeshPaintVertexColors.h"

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
		// Vertex colors are indexed by render vertex, so the adapter geometry must be that render LOD and not a substitute such as
		// the full detail duplicate of a Nanite mesh.
		if (!Adapter.IsValid() || !Adapter->IsValid() || !Adapter->SupportsVertexPaint() || Adapter->UsesSubstituteGeometry())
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
		// A live target takes colors as it is.
		if (InOutTarget.bEditing || InOutTarget.bLive)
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
		InOutTarget.Layers.Reset();
		InOutTarget.Layers.SetNum(NumVertices);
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
		if (InOutTarget.bEditing)
		{
			// Gives the renderer every color, so nothing is left to hand over.
			InOutTarget.Adapter->PostEdit();
			InOutTarget.bEditing = false;
			InOutTarget.bLive = InOutTarget.Adapter->SupportsVertexColorUpdate();
			InOutTarget.ChangedVertices.Reset();
			return;
		}

		if (InOutTarget.bLive && !InOutTarget.ChangedVertices.IsEmpty())
		{
			InOutTarget.Adapter->UpdateVertexColors(InOutTarget.ChangedVertices);
			InOutTarget.ChangedVertices.Reset();
		}
	}

	void FVertexColorBackend::ApplyDab(FTarget& InOutTarget, FBrushFrame const& InFrame, FMeshPaintBrush const& InBrush)
	{
		IMeshPaintComponentAdapter& Adapter = *InOutTarget.Adapter;
		const FMatrix ComponentToWorld = Adapter.GetComponentToWorldMatrix();
		TArray<FVector> const& Vertices = Adapter.GetMeshVertices();
		TArray<uint32> const& Indices = Adapter.GetMeshIndices();

		// A dab gathers a vertex once: a vertex holds the number of the last dab that gathered it.
		TArray<uint32>& VertexDabNumbers = InOutTarget.VertexDabNumbers;
		if (VertexDabNumbers.Num() != Vertices.Num() || InOutTarget.DabNumber == MAX_uint32)
		{
			VertexDabNumbers.Init(0, Vertices.Num());
			InOutTarget.DabNumber = 0;
		}
		const uint32 DabNumber = ++InOutTarget.DabNumber;

		// Below -1 nothing is culled. A vertex takes paint when one of its triangles faces the brush.
		const float BackfaceCosine = GetBackfaceCosine(InBrush);
		const bool bCullBackfaces = BackfaceCosine >= -1.0f;
		// A normal goes to world space through the inverse transpose, which keeps its side under a mirrored transform too.
		// That is one transform per triangle, where the normal of the transformed triangle takes three.
		const FMatrix NormalToWorld = bCullBackfaces ? ComponentToWorld.Inverse().GetTransposed() : FMatrix::Identity;

		CandidateVertices.Reset();
		for (const uint32 TriangleIndex : FindTrianglesInSphere(Adapter, ComponentToWorld, InFrame.Location, GetBrushBoundsRadius(InFrame)))
		{
			const int32 VertexIndices[3] = { (int32)Indices[TriangleIndex * 3 + 0], (int32)Indices[TriangleIndex * 3 + 1], (int32)Indices[TriangleIndex * 3 + 2] };
			// Most triangles only share vertices their neighbours gathered.
			if (VertexDabNumbers[VertexIndices[0]] == DabNumber && VertexDabNumbers[VertexIndices[1]] == DabNumber && VertexDabNumbers[VertexIndices[2]] == DabNumber)
			{
				continue;
			}
			if (bCullBackfaces)
			{
				const FVector LocalNormal = GetFrontFaceNormal(Vertices[VertexIndices[0]], Vertices[VertexIndices[1]], Vertices[VertexIndices[2]], false);
				const FVector FrontFaceNormal = NormalToWorld.TransformVector(LocalNormal);
				if (!IsFacingBrush((float)FVector::DotProduct(FrontFaceNormal.GetSafeNormal(), InFrame.Normal), BackfaceCosine))
				{
					continue;
				}
			}
			for (const int32 VertexIndex : VertexIndices)
			{
				if (VertexDabNumbers[VertexIndex] != DabNumber)
				{
					VertexDabNumbers[VertexIndex] = DabNumber;
					CandidateVertices.Add(VertexIndex);
				}
			}
		}

		InfluencedVertices.Reset();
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
			PaintVertex(InOutTarget, Influenced.Key, InFrame.Color, Influenced.Value, InBrush);
		}
	}

	void FVertexColorBackend::PaintVertex(FTarget& InOutTarget, const int32 InVertexIndex, FLinearColor const& InColor, const float InCoverage, FMeshPaintBrush const& InBrush)
	{
		// The mask of the layer only rises toward the coverage, so the dabs of a stroke never add up past the brush opacity,
		// and the vertex is always its color before the stroke with the layer over it.
		FStrokeLayerTexel& Layer = InOutTarget.Layers[InVertexIndex];
		AccumulateStrokeLayer(InColor, InCoverage, InBrush.Flow, Layer);
		FLinearColor& Color = InOutTarget.Colors[InVertexIndex];
		Color = ComposeStrokeResult(InBrush, InOutTarget.OriginalColors[InVertexIndex].ReinterpretAsLinear(), Layer);
		InOutTarget.Adapter->SetVertexColor(InVertexIndex, Color.QuantizeRound(), true);
		InOutTarget.ChangedVertices.Add(InVertexIndex);
	}

	void FVertexColorBackend::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs, FMeshPaintBrush const& InBrush)
	{
		// A dab without flow changes no vertex, and must not record a target for undo.
		if (!(InBrush.Flow > 0.0f))
		{
			return;
		}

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

	bool FVertexColorBackend::Fill(FMeshPaintBrush const& InBrush)
	{
		// A fill at strength 0 changes no vertex, and its targets must not count as painted.
		const float Strength = MakeBrushFalloff(InBrush).Strength;
		if (!(Strength > 0.0f))
		{
			return true;
		}

		bPropagateToLODs = InBrush.bPropagateToLODs;
		// No falloff, no facing test and no flow: every vertex takes the paint color at the brush opacity.
		FMeshPaintBrush FillBrush = InBrush;
		FillBrush.Flow = 1.0f;
		for (FTarget& Target : Targets)
		{
			if (!Target.Key.Component.IsValid())
			{
				continue;
			}

			BeginEdit(Target);
			for (int32 VertexIndex = 0; VertexIndex < Target.Colors.Num(); ++VertexIndex)
			{
				PaintVertex(Target, VertexIndex, InBrush.PaintColor, Strength, FillBrush);
			}
		}
		return true;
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
			// Every vertex goes back, so the colors are taken from the renderer whole.
			Target.bLive = false;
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

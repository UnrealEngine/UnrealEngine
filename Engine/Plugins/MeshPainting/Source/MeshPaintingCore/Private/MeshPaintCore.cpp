// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintCore.h"

#include "Components/MeshComponent.h"
#include "Engine/Texture2D.h"
#include "IMeshPaintComponentAdapter.h"
#include "IndexTypes.h"
#include "MeshPaintBrushMath.h"
#include "MeshPaintSession.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTargetBackend.h"
#include "MeshPaintTextureCpuBackend.h"
#include "MeshPaintVertexColorBackend.h"
#include "UObject/WeakObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintCore)

namespace UE::MeshPaintingCore
{
	TUniquePtr<IMeshPaintTargetBackend> CreateCpuBackend(const EMeshPaintStrokeTarget InTarget, const int32 InLODIndex, FMeshPaintSession* InSession)
	{
		switch (InTarget)
		{
		case EMeshPaintStrokeTarget::VertexColor:
			return MakeUnique<Private::FVertexColorBackend>(InLODIndex, InSession);
		case EMeshPaintStrokeTarget::MeshPaintTexture:
			return MakeUnique<Private::FTextureCpuBackend>(InSession);
		default:
			checkNoEntry();
			return nullptr;
		}
	}

	namespace Private
	{
		/** The candidate targets of a stroke or query. A target is only begun on its backend when something gets close to it. */
		class FTargetSet
		{
		public:
			explicit FTargetSet(TConstArrayView<UMeshComponent*> InComponents)
			{
				for (UMeshComponent* Component : InComponents)
				{
					if (IsValid(Component))
					{
						Targets.AddUnique(FMeshPaintTargetKey(Component));
					}
				}
				States.Init(EState::NotBegun, Targets.Num());
			}

			/** Begins the targets whose bounds overlap a world space sphere and that weren't begun yet. */
			void BeginInSphere(IMeshPaintTargetBackend& InOutBackend, FVector const& InCenter, const double InRadius)
			{
				for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
				{
					if (States[TargetIndex] != EState::NotBegun)
					{
						continue;
					}

					UMeshComponent const* Component = Targets[TargetIndex].Component.Get();
					if (Component == nullptr || !DoesComponentOverlapSphere(Component, InCenter, InRadius))
					{
						continue;
					}

					BeginTarget(InOutBackend, TargetIndex);
				}
			}

			TConstArrayView<FMeshPaintTargetKey> GetTargets() const
			{
				return Targets;
			}

			/** Begins every target that wasn't begun yet. */
			void BeginAll(IMeshPaintTargetBackend& InOutBackend)
			{
				for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
				{
					if (States[TargetIndex] == EState::NotBegun && Targets[TargetIndex].Component.IsValid())
					{
						BeginTarget(InOutBackend, TargetIndex);
					}
				}
			}

		private:
			void BeginTarget(IMeshPaintTargetBackend& InOutBackend, const int32 InTargetIndex)
			{
				States[InTargetIndex] = InOutBackend.BeginTarget(Targets[InTargetIndex]) ? EState::Begun : EState::Unpaintable;
			}

			enum class EState : uint8
			{
				NotBegun,
				Begun,
				Unpaintable,
			};

			TArray<FMeshPaintTargetKey> Targets;
			TArray<EState> States;
		};
	}

	namespace Private
	{
		static TArray<FMeshPaintTraceHit> TraceComponentsWithAdapters(FAdapterCache& InOutAdapterCache, TConstArrayView<UMeshComponent*> InComponents, TConstArrayView<FVector> InRayStarts, TConstArrayView<FVector> InRayEnds);
	}

	struct FStrokeState
	{
		FStrokeState(TConstArrayView<UMeshComponent*> InComponents, const EMeshPaintStrokeTarget InTarget, FMeshPaintBrush const& InBrush, FText const& InDescription, FMeshPaintSession* InSession)
			: Brush(InBrush)
			, Targets(InComponents)
			, Backend(CreateBackend(InTarget, InBrush.LODIndex, InSession))
			, Transaction(MakeUnique<Private::FNestableTransaction>(InDescription))
		{
			HandOverBrushAlpha();
		}

		/** Gives the alpha texture of the brush to the backend, which takes what it needs from it now. */
		void HandOverBrushAlpha()
		{
			UTexture2D* AlphaTexture = Brush.Alpha.Get();
			bHasBrushAlpha = AlphaTexture != nullptr;
			// The brush is copied out of sight of the garbage collector, so the stroke must not keep the texture past this point.
			Brush.Alpha = nullptr;
			Backend->SetBrushAlpha(AlphaTexture, Targets.GetTargets());
		}

		/** Its Alpha is always null, the backend holds what it took from the texture. */
		FMeshPaintBrush Brush;
		bool bHasBrushAlpha = false;
		Private::FTargetSet Targets;
		TUniquePtr<IMeshPaintTargetBackend> Backend;
		TUniquePtr<Private::FNestableTransaction> Transaction;
		/** Filled when the stroke ends, because the backend forgets its targets then. */
		TArray<TWeakObjectPtr<UMeshComponent>> PaintedComponents;
	};
}

FMeshPaintStroke::FMeshPaintStroke(TConstArrayView<UMeshComponent*> InComponents, const EMeshPaintStrokeTarget InTarget, FMeshPaintBrush const& InBrush, FText const& InDescription, UE::MeshPaintingCore::FMeshPaintSession* InSession)
	: State(MakeUnique<UE::MeshPaintingCore::FStrokeState>(InComponents, InTarget, InBrush, InDescription, InSession))
{
}

FMeshPaintStroke::~FMeshPaintStroke()
{
	End();
}

void FMeshPaintStroke::ApplyDabs(TConstArrayView<FMeshPaintDab> InDabs)
{
	if (!bActive || InDabs.IsEmpty())
	{
		return;
	}

	const double BoundsRadius = UE::MeshPaintingCore::GetBrushBoundsRadius(UE::MeshPaintingCore::MakeBrushFalloff(State->Brush), State->bHasBrushAlpha);
	for (FMeshPaintDab const& Dab : InDabs)
	{
		State->Targets.BeginInSphere(*State->Backend, Dab.Location, BoundsRadius);
	}

	State->Backend->ApplyDabs(InDabs, State->Brush);
}

bool FMeshPaintStroke::Fill()
{
	if (!bActive)
	{
		return false;
	}

	State->Targets.BeginAll(*State->Backend);
	return State->Backend->Fill(State->Brush);
}

void FMeshPaintStroke::SetBrush(FMeshPaintBrush const& InBrush)
{
	const int32 LODIndex = State->Brush.LODIndex;
	State->Brush = InBrush;
	State->Brush.LODIndex = LODIndex;
	State->HandOverBrushAlpha();
}

void FMeshPaintStroke::UpdatePreview()
{
	if (bActive)
	{
		State->Backend->UpdatePreview();
	}
}

void FMeshPaintStroke::End()
{
	if (!bActive)
	{
		return;
	}

	for (UMeshComponent* Component : GetPaintedComponents())
	{
		State->PaintedComponents.Add(Component);
	}
	bActive = false;

	if (State->PaintedComponents.IsEmpty())
	{
		State->Backend->Cancel();
		State->Transaction->Cancel();
		State->Transaction.Reset();
		return;
	}

	// The transaction has to stay open until the backend has written the component data, which a backend may do later.
	State->Backend->Commit([Transaction = MoveTemp(State->Transaction)]() mutable
	{
		Transaction.Reset();
	});
}

void FMeshPaintStroke::Cancel()
{
	if (!bActive)
	{
		return;
	}
	bActive = false;

	State->Backend->Cancel();
	State->Transaction->Cancel();
	State->Transaction.Reset();
}

TArray<FMeshPaintSample> FMeshPaintStroke::Sample(TConstArrayView<FVector> InLocations, const float InMaxDistance)
{
	if (!bActive)
	{
		TArray<FMeshPaintSample> Samples;
		Samples.SetNum(InLocations.Num());
		return Samples;
	}

	for (FVector const& Location : InLocations)
	{
		State->Targets.BeginInSphere(*State->Backend, Location, FMath::Max(InMaxDistance, 0.0f));
	}
	return State->Backend->Sample(InLocations, InMaxDistance);
}

TArray<UMeshComponent*> FMeshPaintStroke::GetPaintedComponents() const
{
	TArray<UMeshComponent*> PaintedComponents;
	if (!bActive)
	{
		for (TWeakObjectPtr<UMeshComponent> const& Component : State->PaintedComponents)
		{
			if (Component.IsValid())
			{
				PaintedComponents.Add(Component.Get());
			}
		}
		return PaintedComponents;
	}

	TArray<FMeshPaintTargetKey> PaintedTargets;
	State->Backend->GetPaintedTargets(PaintedTargets);
	for (FMeshPaintTargetKey const& PaintedTarget : PaintedTargets)
	{
		if (UMeshComponent* Component = PaintedTarget.Component.Get())
		{
			PaintedComponents.AddUnique(Component);
		}
	}
	return PaintedComponents;
}

namespace UE::MeshPaintingCore
{
	TArray<FMeshPaintTraceHit> TraceComponents(TConstArrayView<UMeshComponent*> InComponents, TConstArrayView<FVector> InRayStarts, TConstArrayView<FVector> InRayEnds)
	{
		Private::FAdapterCache AdapterCache;
		return Private::TraceComponentsWithAdapters(AdapterCache, InComponents, InRayStarts, InRayEnds);
	}

	TArray<FMeshPaintTraceHit> TraceComponents(FMeshPaintSession& InOutSession, TConstArrayView<UMeshComponent*> InComponents, TConstArrayView<FVector> InRayStarts, TConstArrayView<FVector> InRayEnds)
	{
		return Private::TraceComponentsWithAdapters(InOutSession.GetAdapterCache(), InComponents, InRayStarts, InRayEnds);
	}

	TArray<FMeshPaintTraceHit> Private::TraceComponentsWithAdapters(FAdapterCache& InOutAdapterCache, TConstArrayView<UMeshComponent*> InComponents, TConstArrayView<FVector> InRayStarts, TConstArrayView<FVector> InRayEnds)
	{
		TArray<FMeshPaintTraceHit> Hits;
		if (InRayStarts.Num() != InRayEnds.Num())
		{
			UE_LOGF(LogMeshPaintCore, Error, "TraceComponents needs as many ray ends (%d) as ray starts (%d).", InRayEnds.Num(), InRayStarts.Num());
			return Hits;
		}

		Hits.SetNum(InRayStarts.Num());
		for (int32 RayIndex = 0; RayIndex < InRayStarts.Num(); ++RayIndex)
		{
			FVector const& Start = InRayStarts[RayIndex];
			FVector const& End = InRayEnds[RayIndex];
			FMeshPaintTraceHit& Hit = Hits[RayIndex];

			for (UMeshComponent* Component : InComponents)
			{
				if (!IsValid(Component))
				{
					continue;
				}

				const FBox Bounds = Component->Bounds.GetBox();
				if (!Bounds.IsInside(Start) && !FMath::LineBoxIntersection(Bounds, Start, End, End - Start))
				{
					continue;
				}

				TSharedPtr<IMeshPaintComponentAdapter> Adapter = InOutAdapterCache.FindOrCreate(Component, 0);
				if (!Adapter.IsValid())
				{
					continue;
				}

				const FMatrix ComponentToWorld = Adapter->GetComponentToWorldMatrix();
				UE::Geometry::FIndex3i Triangle;
				FVector ComponentSpaceHit;
				if (!Adapter->RayIntersectAdapter(Triangle, ComponentSpaceHit, ComponentToWorld.InverseTransformPosition(Start), ComponentToWorld.InverseTransformPosition(End)))
				{
					continue;
				}

				const FVector WorldHit = ComponentToWorld.TransformPosition(ComponentSpaceHit);
				const double Distance = FVector::Distance(Start, WorldHit);
				if (Hit.bHit && Distance >= Hit.Distance)
				{
					continue;
				}

				TArray<FVector> const& Vertices = Adapter->GetMeshVertices();
				const FVector FrontFaceNormal = Private::GetFrontFaceNormal(
					ComponentToWorld.TransformPosition(Vertices[Triangle.A]),
					ComponentToWorld.TransformPosition(Vertices[Triangle.B]),
					ComponentToWorld.TransformPosition(Vertices[Triangle.C]),
					Private::IsMirrored(ComponentToWorld));

				Hit.bHit = true;
				Hit.Component = Component;
				Hit.Location = WorldHit;
				Hit.Normal = FrontFaceNormal.GetSafeNormal();
				Hit.Distance = (float)Distance;
			}
		}
		return Hits;
	}

	TArray<FMeshPaintSample> SampleComponents(TConstArrayView<UMeshComponent*> InComponents, const EMeshPaintStrokeTarget InTarget, TConstArrayView<FVector> InLocations, const float InMaxDistance, const int32 InLODIndex)
	{
		// A backend that receives no dabs reads the committed data and modifies nothing. The CPU backend does that without GPU work.
		const TUniquePtr<IMeshPaintTargetBackend> Backend = CreateCpuBackend(InTarget, InLODIndex);
		Private::FTargetSet Targets(InComponents);
		for (FVector const& Location : InLocations)
		{
			Targets.BeginInSphere(*Backend, Location, FMath::Max(InMaxDistance, 0.0f));
		}
		return Backend->Sample(InLocations, InMaxDistance);
	}
}

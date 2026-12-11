// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPosedPositions.h"

#include "Animation/MorphTarget.h"
#include "BoneWeights.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "CharacterEditToolsLog.h"
#include "Components/ExternalMorphSet.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Hash/CityHash.h"
#include "HAL/PlatformTime.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Tasks/Task.h"
#include "UObject/ObjectKey.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderLiveGeometry.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPickingInternal.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderPosedPositions"

namespace UE::CharacterEditTools::Tattoo::Picking
{
	TSharedPtr<const FPickTopology> FPickTopology::Create(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData,
		TConstArrayView<FVector3d> InBindPositions, FText& OutError)
	{
		const int32 NumVertices = InData->UV0s.Num();
		if (!InData->HasGeometry() || NumVertices == 0 || InData->Positions.Num() != NumVertices || InData->Indices.Num() % 3 != 0)
		{
			OutError = FText::Format(LOCTEXT("NoGeometry", "Surface data '{0}' has no skin geometry to pick."), FText::FromString(InData->GetName()));
			return nullptr;
		}
		for (const int32 Index : InData->Indices)
		{
			if (Index < 0 || Index >= NumVertices)
			{
				OutError = FText::Format(LOCTEXT("BadIndex", "Surface data '{0}' has a triangle index out of range."), FText::FromString(InData->GetName()));
				return nullptr;
			}
		}
		TSharedPtr<FPickTopology> Topology = MakeShared<FPickTopology>();
		Topology->Indices = InData->Indices;
		Topology->UV0s = InData->UV0s;
		// Winding against the data's reference normals (outward): majority vote over the area-weighted triangles.
		if (InData->Normals.Num() == NumVertices)
		{
			double Agreement = 0.0;
			for (int32 Index = 0; Index + 2 < InData->Indices.Num(); Index += 3)
			{
				const FVector3d A(InData->Positions[InData->Indices[Index]]);
				const FVector3d Face = FVector3d::CrossProduct(FVector3d(InData->Positions[InData->Indices[Index + 1]]) - A, FVector3d(InData->Positions[InData->Indices[Index + 2]]) - A);
				const FVector3d Reference = FVector3d(InData->Normals[InData->Indices[Index]]) + FVector3d(InData->Normals[InData->Indices[Index + 1]])
					+ FVector3d(InData->Normals[InData->Indices[Index + 2]]);
				Agreement += FVector3d::DotProduct(Face, Reference) >= 0.0 ? Face.Size() : -Face.Size();
			}
			Topology->WindingSign = Agreement < 0.0 ? -1.f : 1.f;
		}
		if (InBindPositions.Num() == NumVertices)
		{
			Topology->ReferencePositions.Reserve(NumVertices);
			for (const FVector3d& Position : InBindPositions)
			{
				Topology->ReferencePositions.Add(FVector3f(Position));
			}
		}
		else
		{
			Topology->ReferencePositions = InData->Positions;
		}
		return Topology;
	}

	TSharedPtr<const FPickTopology> FPickTopology::BindToMesh(const FPickTopology& InTopology, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData,
		TNotNull<const USkinnedMeshComponent*> InComponent, FText& OutError)
	{
		check(IsInGameThread());
		TSharedPtr<FPickTopology> Bound = MakeShared<FPickTopology>(InTopology);
		Bound->RenderVertexIndices.Reset();
		const USkeletalMesh* Mesh = Cast<USkeletalMesh>(InComponent->GetSkinnedAsset());
		if (!Mesh)
		{
			OutError = LOCTEXT("NoSkeletalMesh", "the component shows no skeletal mesh.");
			return Bound;
		}
		// The host mesh's render order is resolved from UV0 + topology (the stored RenderVertexIndices are one DDC producer's order).
		const TSharedPtr<const FCharacterTattooBuilderRenderBinding> Binding = FindOrResolveRenderBinding(Mesh, InData, OutError);
		if (Binding && Binding->RenderVertexOfVertex.Num() == InTopology.NumVertices())
		{
			Bound->RenderVertexIndices = Binding->RenderVertexOfVertex;
		}
		return Bound;
	}

	TSharedPtr<const FPickSkinBinding> FPickSkinBinding::Create(TNotNull<const USkinnedMeshComponent*> InComponent, const FPickTopology& InTopology,
		FText& OutError)
	{
		if (!FCharacterTattooBuilderPosedPositions::CanSkinOnCPU(InComponent, OutError))
		{
			return nullptr;
		}
		const USkinnedAsset* Asset = InComponent->GetSkinnedAsset();
		const FSkeletalMeshLODRenderData& LOD = Asset->GetResourceForRendering()->LODRenderData[0];
		const FSkinWeightVertexBuffer* SkinWeights = InComponent->GetSkinWeightBuffer(0);
		const int32 NumRenderVertices = static_cast<int32>(LOD.GetNumVertices());
		if (InTopology.RenderVertexIndices.Num() != InTopology.NumVertices())
		{
			if (OutError.IsEmpty())
			{
				OutError = LOCTEXT("NoRenderVertices", "the surface data is not bound to the component's render vertices.");
			}
			return nullptr;
		}

		// Section of every render vertex (bone maps are per section).
		TArray<int32> SectionOfRender;
		SectionOfRender.Init(INDEX_NONE, NumRenderVertices);
		for (int32 SectionIndex = 0; SectionIndex < LOD.RenderSections.Num(); ++SectionIndex)
		{
			const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionIndex];
			const int32 End = FMath::Min(NumRenderVertices, static_cast<int32>(Section.BaseVertexIndex + Section.NumVertices));
			for (int32 Vertex = static_cast<int32>(Section.BaseVertexIndex); Vertex < End; ++Vertex)
			{
				SectionOfRender[Vertex] = SectionIndex;
			}
		}

		TSharedPtr<FPickSkinBinding> Binding = MakeShared<FPickSkinBinding>();
		Binding->Asset = Asset;
		Binding->NumBones = Asset->GetRefBasesInvMatrix().Num();
		Binding->NumInfluences = static_cast<int32>(SkinWeights->GetMaxBoneInfluences());
		const int32 NumVertices = InTopology.NumVertices();
		Binding->BindPositions.SetNumUninitialized(NumVertices);
		Binding->Bones.SetNumZeroed(NumVertices * Binding->NumInfluences);
		Binding->Weights.SetNumZeroed(NumVertices * Binding->NumInfluences);
		Binding->SurfaceOfRender.Init(INDEX_NONE, NumRenderVertices);
		Binding->NextSameRender.Init(INDEX_NONE, NumVertices);
		for (int32 Vertex = NumVertices - 1; Vertex >= 0; --Vertex)
		{
			const int32 Render = InTopology.RenderVertexIndices[Vertex];
			if (Render < 0 || Render >= NumRenderVertices || SectionOfRender[Render] == INDEX_NONE)
			{
				OutError = FText::Format(LOCTEXT("RenderVertexRange", "Surface vertex {0} maps to render vertex {1}, outside LOD0 of '{2}' ({3} vertices)."),
					Vertex, Render, FText::FromString(Asset->GetName()), NumRenderVertices);
				return nullptr;
			}
			Binding->NextSameRender[Vertex] = Binding->SurfaceOfRender[Render];
			Binding->SurfaceOfRender[Render] = Vertex;
			Binding->BindPositions[Vertex] = LOD.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(Render);
			const FSkelMeshRenderSection& Section = LOD.RenderSections[SectionOfRender[Render]];
			for (int32 Influence = 0; Influence < Binding->NumInfluences; ++Influence)
			{
				const int32 BoneMapIndex = static_cast<int32>(SkinWeights->GetBoneIndex(Render, Influence));
				const float Weight = static_cast<float>(SkinWeights->GetBoneWeight(Render, Influence)) * UE::AnimationCore::InvMaxRawBoneWeightFloat;
				if (Weight <= 0.f || !Section.BoneMap.IsValidIndex(BoneMapIndex) || Section.BoneMap[BoneMapIndex] >= Binding->NumBones)
				{
					continue;
				}
				Binding->Bones[Vertex * Binding->NumInfluences + Influence] = Section.BoneMap[BoneMapIndex];
				Binding->Weights[Vertex * Binding->NumInfluences + Influence] = Weight;
			}
		}
		return Binding;
	}

	bool GetUnsupportedCPUDeformationReason(TNotNull<const USkinnedMeshComponent*> InComponent, FText& OutReason)
	{
		if (InComponent->IsValidExternalMorphSetLODIndex(0) && InComponent->GetExternalMorphWeights(0).HasActiveMorphs())
		{
			OutReason = LOCTEXT("ExternalMorphsRequireGPU", "the component has active external GPU morphs (GPU picker only).");
			return true;
		}
		if (!InComponent->ActiveMorphTargets.IsEmpty())
		{
			const USkinnedAsset* Asset = InComponent->GetSkinnedAsset();
			const FSkeletalMeshRenderData* RenderData = Asset ? Asset->GetResourceForRendering() : nullptr;
			if (RenderData && RenderData->LODRenderData.IsValidIndex(0))
			{
				const FSkeletalMeshLODRenderData& LOD0 = RenderData->LODRenderData[0];
				const TConstArrayView<FName> MorphNames = Asset->GetMorphTargetNames();
				for (const TPair<int32, int32>& Active : InComponent->ActiveMorphTargets)
				{
					const int32 MorphIndex = Active.Key;
					const float Weight = InComponent->MorphTargetWeights.IsValidIndex(Active.Value) ? InComponent->MorphTargetWeights[Active.Value] : 0.f;
					if (FMath::Abs(Weight) < UE_KINDA_SMALL_NUMBER || !LOD0.HasMorphTargetData(MorphIndex))
					{
						continue;
					}
					const FMorphTargetDeltaIterator It = LOD0.GetMorphTargetDeltaIterator(MorphIndex);
					if (It.AtEnd() && !LOD0.MorphTargetVertexInfoBuffers.IsMorphCPUDataValid())
					{
						const FString MorphName = MorphNames.IsValidIndex(MorphIndex) ? MorphNames[MorphIndex].ToString() : FString::FromInt(MorphIndex);
						OutReason = FText::Format(LOCTEXT("GpuOnlyMorphRequiresGPU", "morph target '{0}' has GPU-only LOD0 deltas (GPU picker only)."),
							FText::FromString(MorphName));
						return true;
					}
				}
			}
		}
		OutReason = FText::GetEmpty();
		return false;
	}

	bool CapturePose(TNotNull<const USkinnedMeshComponent*> InComponent, const FPickSkinBinding& InBinding,
		TMap<int32, TSharedPtr<const FPickMorphDeltas>>& InOutMorphCache,
		TArray<FMatrix44f>& OutRefToLocals, FTransform& OutComponentTransform, TArray<FPickActiveMorph>& OutMorphs, FText* OutError)
	{
		if (OutError)
		{
			*OutError = FText::GetEmpty();
		}
		const USkinnedAsset* Asset = InComponent->GetSkinnedAsset();
		if (!Asset || Asset != InBinding.Asset.Get())
		{
			if (OutError)
			{
				*OutError = LOCTEXT("PoseAssetChanged", "the component's skinned asset changed during pose capture.");
			}
			return false;
		}
		FText UnsupportedReason;
		if (GetUnsupportedCPUDeformationReason(InComponent, UnsupportedReason))
		{
			if (OutError)
			{
				*OutError = UnsupportedReason;
			}
			return false;
		}
		// Use the renderer's helper so hidden bones and missing follower bones match the visible skinning pose.
		InComponent->GetCurrentRefToLocalMatrices(OutRefToLocals, 0);
		OutComponentTransform = InComponent->GetComponentTransform();

		OutMorphs.Reset();
		const FSkeletalMeshRenderData* RenderData = Asset->GetResourceForRendering();
		const FSkeletalMeshLODRenderData* LOD0 = (RenderData && RenderData->LODRenderData.IsValidIndex(0)) ? &RenderData->LODRenderData[0] : nullptr;
		if (LOD0)
		{
			for (const TPair<int32, int32>& Active : InComponent->ActiveMorphTargets)
			{
				const int32 MorphIndex = Active.Key;
				const float Weight = InComponent->MorphTargetWeights.IsValidIndex(Active.Value) ? InComponent->MorphTargetWeights[Active.Value] : 0.f;
				if (MorphIndex < 0 || FMath::Abs(Weight) < UE_KINDA_SMALL_NUMBER)
				{
					continue;
				}
				TSharedPtr<const FPickMorphDeltas>& Deltas = InOutMorphCache.FindOrAdd(MorphIndex);
				if (!Deltas)
				{
					// CPU morph deltas of LOD0 (compressed CPU copy on LOD0 render data when kept): render vertex -> surface vertices.
					TSharedPtr<FPickMorphDeltas> Built = MakeShared<FPickMorphDeltas>();
					if (LOD0->HasMorphTargetData(MorphIndex))
					{
						for (FMorphTargetDeltaIterator It = LOD0->GetMorphTargetDeltaIterator(MorphIndex); !It.AtEnd(); ++It)
						{
							const int32 Render = static_cast<int32>(It->SourceIdx);
							for (int32 Vertex = InBinding.SurfaceOfRender.IsValidIndex(Render) ? InBinding.SurfaceOfRender[Render] : INDEX_NONE; Vertex != INDEX_NONE;
								Vertex = InBinding.NextSameRender[Vertex])
							{
								Built->Emplace(Vertex, It->PositionDelta);
							}
						}
					}
					Deltas = MoveTemp(Built);
				}
				if (!Deltas->IsEmpty())
				{
					OutMorphs.Add({ Deltas, Weight });
				}
			}
		}
		return true;
	}

	void SkinPositions(const FPickSkinBinding& InBinding, TConstArrayView<FMatrix44f> InRefToLocals, TConstArrayView<FPickActiveMorph> InMorphs,
		const FTransform& InComponentTransform, TArray<FVector3f>& OutPositions)
	{
		TArray<FVector3f> Bind(InBinding.BindPositions);
		for (const FPickActiveMorph& Morph : InMorphs)
		{
			for (const TPair<int32, FVector3f>& Delta : *Morph.Deltas)
			{
				Bind[Delta.Key] += Delta.Value * Morph.Weight;
			}
		}
		const FMatrix44f ComponentToWorld(InComponentTransform.ToMatrixWithScale());
		const int32 NumInfluences = InBinding.NumInfluences;
		OutPositions.SetNumUninitialized(Bind.Num());
		for (int32 Vertex = 0; Vertex < Bind.Num(); ++Vertex)
		{
			FVector3f Skinned = FVector3f::ZeroVector;
			for (int32 Influence = 0; Influence < NumInfluences; ++Influence)
			{
				const float Weight = InBinding.Weights[Vertex * NumInfluences + Influence];
				const uint32 Bone = InBinding.Bones[Vertex * NumInfluences + Influence];
				if (Weight > 0.f && InRefToLocals.IsValidIndex(Bone))
				{
					Skinned += FVector3f(InRefToLocals[Bone].TransformPosition(Bind[Vertex])) * Weight;
				}
			}
			OutPositions[Vertex] = FVector3f(ComponentToWorld.TransformPosition(Skinned));
		}
	}

	void ComputeVertexNormals(TConstArrayView<FVector3f> InPositions, TConstArrayView<int32> InIndices, TArray<FVector3f>& OutNormals, float InWindingSign)
	{
		OutNormals.Init(FVector3f::ZeroVector, InPositions.Num());
		for (int32 Index = 0; Index + 2 < InIndices.Num(); Index += 3)
		{
			const FVector3f& A = InPositions[InIndices[Index]];
			// Cross product length = 2 * area: area weighting.
			const FVector3f Face = FVector3f::CrossProduct(InPositions[InIndices[Index + 1]] - A, InPositions[InIndices[Index + 2]] - A) * InWindingSign;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				OutNormals[InIndices[Index + Corner]] += Face;
			}
		}
		for (FVector3f& Normal : OutNormals)
		{
			Normal = Normal.GetSafeNormal();
		}
	}

	void BuildTriangleIndex(TConstArrayView<int32> InIndices, FCharacterTattooBuilderPosedSurface& InOutSurface)
	{
		InOutSurface.TriangleIndex.Build(InOutSurface.Positions, InIndices, /*InExpand*/ 1e-7);
	}

	FCharacterTattooBuilderSurfaceHit MakeHit(FName InSurface, const FPickTopology& InTopology, TConstArrayView<FVector3f> InPositions, bool bInPosed,
		int32 InTriangle, double InU, double InV, const FRay& InRay)
	{
		FCharacterTattooBuilderSurfaceHit Hit;
		const int32 I0 = InTopology.Indices[InTriangle * 3];
		const int32 I1 = InTopology.Indices[InTriangle * 3 + 1];
		const int32 I2 = InTopology.Indices[InTriangle * 3 + 2];
		const FVector3d A(InPositions[I0]);
		const FVector3d E1 = FVector3d(InPositions[I1]) - A;
		const FVector3d E2 = FVector3d(InPositions[I2]) - A;
		Hit.bHit = true;
		Hit.Surface = InSurface;
		Hit.Triangle = InTriangle;
		Hit.Barycentric = FVector(1.0 - InU - InV, InU, InV);
		Hit.WorldPosition = A + E1 * InU + E2 * InV;
		Hit.WorldNormal = FVector3d::CrossProduct(E1, E2).GetSafeNormal();
		if (FVector3d::DotProduct(Hit.WorldNormal, InRay.Direction) > 0.0)
		{
			Hit.WorldNormal *= -1.0;
		}
		const FVector2f UV = InTopology.UV0s[I0] * static_cast<float>(1.0 - InU - InV) + InTopology.UV0s[I1] * static_cast<float>(InU)
			+ InTopology.UV0s[I2] * static_cast<float>(InV);
		Hit.UV = FVector2D(UV);
		Hit.bPosed = bInPosed;
		Hit.Distance = FVector3d::DotProduct(Hit.WorldPosition - InRay.Origin, InRay.Direction);
		return Hit;
	}

	void WarnReferencePoseOnce(const USkinnedMeshComponent* InComponent, FName InSurface, const FText& InReason)
	{
		static TSet<FObjectKey> Warned;
		check(IsInGameThread());
		bool bAlreadyWarned = false;
		Warned.Add(FObjectKey(InComponent), &bAlreadyWarned);
		if (!bAlreadyWarned)
		{
			UE_LOGF(LogCharacterEditTools, Warning, "Tattoo builder: surface '%ls' is picked on its reference pose (not posed): %ls", *InSurface.ToString(),
				*InReason.ToString());
		}
	}
}

namespace UE::CharacterEditTools::Tattoo::PosedPositions::Private
{
	using namespace UE::CharacterEditTools::Tattoo::Picking;

	/** Where the rebuild tasks of one surface publish (outlives SetSurfaces while a task runs). */
	struct FSlot
	{
		UE::FMutex Mutex;
		TSharedPtr<const FCharacterTattooBuilderPosedSurface> Latest;
		/** Serial of Latest (launch order); an older task never replaces a newer result (latest wins). */
		uint64 LatestSerial = 0;
		double LatestMs = 0.0;
	};

	struct FSurfaceState
	{
		FCharacterTattooBuilderPickSurface Source;
		TSharedPtr<const FPickTopology> Topology;
		TSharedPtr<const FPickSkinBinding> Binding;
		bool bBindingTried = false;
		/** The mesh and active weight buffer of the last binding attempt. */
		TWeakObjectPtr<const USkinnedAsset> TriedAsset;
		const FSkinWeightVertexBuffer* TriedSkinWeights = nullptr;
		FName TriedPrimaryProfile = NAME_None;
		FName TriedSecondaryProfile = NAME_None;
		double TriedSeconds = 0.0;
		TMap<int32, TSharedPtr<const FPickMorphDeltas>> MorphCache;
		TSharedRef<FSlot> Slot = MakeShared<FSlot>();
		/** Pose key of the last launched rebuild (0 = none). */
		uint64 RequestedKey = 0;
		UE::Tasks::FTask Task;
	};

	/** Combines InKey into InOutHash. */
	void HashCombine(uint64& InOutHash, uint64 InKey)
	{
		InOutHash = CityHash128to64(Uint128_64(InOutHash, InKey));
	}

	/** Hash of the components of InTransforms (not their bytes: vectorised transforms have padding lanes). */
	uint64 HashTransforms(TConstArrayView<FTransform> InTransforms)
	{
		TArray<double, TInlineAllocator<1024>> Values;
		Values.Reserve(InTransforms.Num() * 10);
		for (const FTransform& Transform : InTransforms)
		{
			const FQuat Rotation = Transform.GetRotation();
			const FVector Translation = Transform.GetTranslation();
			const FVector Scale = Transform.GetScale3D();
			Values.Append({ Rotation.X, Rotation.Y, Rotation.Z, Rotation.W, Translation.X, Translation.Y, Translation.Z, Scale.X, Scale.Y, Scale.Z });
		}
		return CityHash64(reinterpret_cast<const char*>(Values.GetData()), Values.Num() * sizeof(double));
	}

	/** Publishes InSurface (built from InPositions) into InSlot when it is newer than the slot's result. */
	void Publish(FSlot& InSlot, TSharedPtr<FCharacterTattooBuilderPosedSurface> InSurface, uint64 InSerial, double InMs)
	{
		UE::TUniqueLock Lock(InSlot.Mutex);
		if (InSerial >= InSlot.LatestSerial)
		{
			InSlot.Latest = MoveTemp(InSurface);
			InSlot.LatestSerial = InSerial;
			InSlot.LatestMs = InMs;
		}
	}

	/** Positions + normals + BVH of one pose (any thread). Null binding = reference positions through InComponentTransform. */
	TSharedPtr<FCharacterTattooBuilderPosedSurface> BuildSurface(FName InSurface, const FPickTopology& InTopology,
		const FPickSkinBinding* InBinding, TConstArrayView<FMatrix44f> InRefToLocals, TConstArrayView<FPickActiveMorph> InMorphs, const FTransform& InComponentTransform,
		uint64 InPoseKey)
	{
		TSharedPtr<FCharacterTattooBuilderPosedSurface> Surface = MakeShared<FCharacterTattooBuilderPosedSurface>();
		Surface->Surface = InSurface;
		Surface->PoseKey = InPoseKey;
		// Positions relative to the component's location: the float transform carries rotation + scale only, the translation stays double.
		Surface->Origin = InComponentTransform.GetTranslation();
		FTransform ComponentToOrigin = InComponentTransform;
		ComponentToOrigin.SetTranslation(FVector::ZeroVector);
		if (InBinding)
		{
			SkinPositions(*InBinding, InRefToLocals, InMorphs, ComponentToOrigin, Surface->Positions);
			Surface->bPosed = true;
		}
		else
		{
			const FMatrix44f ComponentToOriginMatrix(ComponentToOrigin.ToMatrixWithScale());
			Surface->Positions.SetNumUninitialized(InTopology.ReferencePositions.Num());
			for (int32 Vertex = 0; Vertex < Surface->Positions.Num(); ++Vertex)
			{
				Surface->Positions[Vertex] = FVector3f(ComponentToOriginMatrix.TransformPosition(InTopology.ReferencePositions[Vertex]));
			}
			Surface->bPosed = false;
		}
		const FVector ComponentScale = ComponentToOrigin.GetScale3D();
		const float TransformWindingSign = ComponentScale.X * ComponentScale.Y * ComponentScale.Z < 0.0 ? -1.f : 1.f;
		ComputeVertexNormals(Surface->Positions, InTopology.Indices, Surface->Normals, InTopology.WindingSign * TransformWindingSign);
		BuildTriangleIndex(InTopology.Indices, *Surface);
		return Surface;
	}

	/** Serial of every launch (shared by all instances: only ordering within a slot matters). */
	std::atomic<uint64> NextSerial{ 1 };
}

struct FCharacterTattooBuilderPosedPositions::FImpl
{
	TArray<UE::CharacterEditTools::Tattoo::PosedPositions::Private::FSurfaceState> Surfaces;
};

FCharacterTattooBuilderPosedPositions::FCharacterTattooBuilderPosedPositions()
	: Impl(MakePimpl<FImpl>())
{
}

FCharacterTattooBuilderPosedPositions::~FCharacterTattooBuilderPosedPositions()
{
	// Running tasks only hold shared state (slot, topology, binding); nothing to wait for.
}

void FCharacterTattooBuilderPosedPositions::SetSurfaces(TConstArrayView<FCharacterTattooBuilderPickSurface> InSurfaces)
{
	using namespace UE::CharacterEditTools::Tattoo::Picking;
	using namespace UE::CharacterEditTools::Tattoo::PosedPositions::Private;
	check(IsInGameThread());

	Impl->Surfaces.Reset();
	for (const FCharacterTattooBuilderPickSurface& Source : InSurfaces)
	{
		if (!Source.Data)
		{
			continue;
		}
		FText Error;
		const TConstArrayView<FVector3d> BindPositions = Source.BindPose ? TConstArrayView<FVector3d>(Source.BindPose->Positions) : TConstArrayView<FVector3d>();
		TSharedPtr<const FPickTopology> Topology = FPickTopology::Create(Source.Data.Get(), BindPositions, Error);
		if (!Topology)
		{
			UE_LOGF(LogCharacterEditTools, Warning, "Tattoo builder: surface '%ls' can't be picked: %ls", *Source.Surface.ToString(), *Error.ToString());
			continue;
		}
		FSurfaceState& State = Impl->Surfaces.AddDefaulted_GetRef();
		State.Source = Source;
		State.Topology = Topology;
		if (!Source.Component.IsValid())
		{
			// No host: reference pose in reference space (identity), published now.
			Publish(*State.Slot, BuildSurface(Source.Surface, *Topology, nullptr, {}, {}, FTransform::Identity, 0), NextSerial++, 0.0);
		}
	}
}

bool FCharacterTattooBuilderPosedPositions::Tick()
{
	using namespace UE::CharacterEditTools::Tattoo::Picking;
	using namespace UE::CharacterEditTools::Tattoo::PosedPositions::Private;
	check(IsInGameThread());

	bool bLaunched = false;
	for (FSurfaceState& State : Impl->Surfaces)
	{
		USkinnedMeshComponent* const Component = State.Source.Component.Get();
		if (!Component || (State.Task.IsValid() && !State.Task.IsCompleted()))
		{
			// Reference surface, or a rebuild is running: the next tick launches the newest pose (latest wins).
			continue;
		}
		const FSkinWeightVertexBuffer* const SkinWeights = Component->GetSkinWeightBuffer(0);
		const FName PrimaryProfile = Component->GetCurrentSkinWeightProfileName(ESkinWeightProfileLayer::Primary);
		const FName SecondaryProfile = Component->GetCurrentSkinWeightProfileName(ESkinWeightProfileLayer::Secondary);
		if (State.bBindingTried && (State.TriedAsset.Get() != Component->GetSkinnedAsset() || State.TriedSkinWeights != SkinWeights
			|| State.TriedPrimaryProfile != PrimaryProfile || State.TriedSecondaryProfile != SecondaryProfile))
		{
			State.bBindingTried = false;
			State.Binding.Reset();
			State.MorphCache.Reset();
			State.RequestedKey = 0;
		}
		if (State.bBindingTried && !State.Binding)
		{
			// A failed binding (mesh still compiling, no render data yet) is retried instead of leaving the surface on bind pose.
			constexpr double BindingRetrySeconds = 1.0;
			if (FPlatformTime::Seconds() - State.TriedSeconds >= BindingRetrySeconds)
			{
				State.bBindingTried = false;
			}
		}
		if (!State.bBindingTried)
		{
			State.bBindingTried = true;
			State.TriedAsset = Component->GetSkinnedAsset();
			State.TriedSkinWeights = SkinWeights;
			State.TriedPrimaryProfile = PrimaryProfile;
			State.TriedSecondaryProfile = SecondaryProfile;
			State.TriedSeconds = FPlatformTime::Seconds();
			FText Reason;
			State.Topology = FPickTopology::BindToMesh(*State.Topology, State.Source.Data.Get(), Component, Reason);
			State.Binding = FPickSkinBinding::Create(Component, *State.Topology, Reason);
			if (!State.Binding)
			{
				WarnReferencePoseOnce(Component, State.Source.Surface, Reason);
			}
		}
		if (State.Binding && (State.Binding->Asset.Get() != Component->GetSkinnedAsset() || State.TriedSkinWeights != SkinWeights))
		{
			// A mesh or active skin-weight buffer change requires a new copied binding.
			State.bBindingTried = false;
			State.Binding.Reset();
			State.MorphCache.Reset();
			State.RequestedKey = 0;
			continue;
		}

		uint64 Key = 0;
		if (State.Binding)
		{
			Key = ComputePoseKey(Component);
		}
		else
		{
			Key = HashTransforms(MakeArrayView(&Component->GetComponentTransform(), 1));
		}
		Key = Key ? Key : 1;
		if (Key == State.RequestedKey)
		{
			continue;
		}

		TArray<FMatrix44f> RefToLocals;
		TArray<FPickActiveMorph> Morphs;
		FTransform ComponentTransform = Component->GetComponentTransform();
		if (State.Binding)
		{
			FText CaptureError;
			if (!CapturePose(Component, *State.Binding, State.MorphCache, RefToLocals, ComponentTransform, Morphs, &CaptureError))
			{
				// Treat it like a failed binding: publish the reference pose and retry on the binding retry interval, not every tick.
				WarnReferencePoseOnce(Component, State.Source.Surface, CaptureError);
				State.Binding.Reset();
				State.MorphCache.Reset();
				State.TriedSeconds = FPlatformTime::Seconds();
			}
		}
		State.RequestedKey = Key;
		const uint64 Serial = NextSerial++;
		State.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[Slot = State.Slot, Topology = State.Topology, Binding = State.Binding, Name = State.Source.Surface, RefToLocals = MoveTemp(RefToLocals),
				Morphs = MoveTemp(Morphs), ComponentTransform, Key, Serial]()
			{
				const double Start = FPlatformTime::Seconds();
				TSharedPtr<FCharacterTattooBuilderPosedSurface> Surface = BuildSurface(Name, *Topology, Binding.Get(), RefToLocals, Morphs,
					ComponentTransform, Key);
				Publish(*Slot, MoveTemp(Surface), Serial, (FPlatformTime::Seconds() - Start) * 1000.0);
			});
		bLaunched = true;
	}
	return bLaunched;
}

void FCharacterTattooBuilderPosedPositions::Flush()
{
	check(IsInGameThread());
	// A running rebuild may be of an older pose: wait, launch the current one, wait again.
	for (int32 Round = 0; Round < 3; ++Round)
	{
		for (UE::CharacterEditTools::Tattoo::PosedPositions::Private::FSurfaceState& State : Impl->Surfaces)
		{
			if (State.Task.IsValid())
			{
				State.Task.Wait();
			}
		}
		if (!Tick())
		{
			break;
		}
	}
	for (UE::CharacterEditTools::Tattoo::PosedPositions::Private::FSurfaceState& State : Impl->Surfaces)
	{
		if (State.Task.IsValid())
		{
			State.Task.Wait();
		}
	}
}

TSharedPtr<const FCharacterTattooBuilderPosedSurface> FCharacterTattooBuilderPosedPositions::GetLatest(FName InSurface) const
{
	for (const UE::CharacterEditTools::Tattoo::PosedPositions::Private::FSurfaceState& State : Impl->Surfaces)
	{
		if (State.Source.Surface == InSurface)
		{
			UE::TUniqueLock Lock(State.Slot->Mutex);
			return State.Slot->Latest;
		}
	}
	return nullptr;
}

uint64 FCharacterTattooBuilderPosedPositions::GetPoseKey() const
{
	uint64 Hash = 0;
	bool bAnyPosed = false;
	for (const UE::CharacterEditTools::Tattoo::PosedPositions::Private::FSurfaceState& State : Impl->Surfaces)
	{
		UE::TUniqueLock Lock(State.Slot->Mutex);
		const uint64 Key = State.Slot->Latest ? State.Slot->Latest->PoseKey : 0;
		bAnyPosed |= Key != 0;
		UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, Key);
	}
	return bAnyPosed ? Hash : 0;
}

FCharacterTattooBuilderPickTimings FCharacterTattooBuilderPosedPositions::GetLastTimings() const
{
	// Sum over the surfaces of their newest rebuild (one pose change rebuilds every posed surface).
	FCharacterTattooBuilderPickTimings Timings;
	for (const UE::CharacterEditTools::Tattoo::PosedPositions::Private::FSurfaceState& State : Impl->Surfaces)
	{
		UE::TUniqueLock Lock(State.Slot->Mutex);
		if (State.Slot->Latest)
		{
			Timings.PoseUpdateMs += State.Slot->LatestMs;
		}
	}
	Timings.PoseKey = GetPoseKey();
	return Timings;
}

uint64 FCharacterTattooBuilderPosedPositions::ComputePoseKey(TNotNull<const USkinnedMeshComponent*> InComponent)
{
	const USkinnedMeshComponent* Leader = InComponent->LeaderPoseComponent.Get();
	const USkinnedMeshComponent* Base = Leader ? Leader : ImplicitConv<const USkinnedMeshComponent*>(InComponent);
	const TArray<FTransform>& ComponentSpace = Base->GetComponentSpaceTransforms();
	uint64 Hash = UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashTransforms(ComponentSpace);
	UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, reinterpret_cast<UPTRINT>(Leader));
	const TArray<int32>& LeaderBoneMap = InComponent->GetLeaderBoneMap();
	UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, static_cast<uint64>(LeaderBoneMap.Num()));
	for (const int32 BoneIndex : LeaderBoneMap)
	{
		UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, static_cast<uint64>(static_cast<uint32>(BoneIndex)));
	}
	TArray<TPair<int32, int32>, TInlineAllocator<32>> ActiveMorphs;
	ActiveMorphs.Reserve(InComponent->ActiveMorphTargets.Num());
	for (const TPair<int32, int32>& Active : InComponent->ActiveMorphTargets)
	{
		ActiveMorphs.Emplace(Active.Key, Active.Value);
	}
	ActiveMorphs.Sort([](const TPair<int32, int32>& InA, const TPair<int32, int32>& InB)
	{
		return InA.Key != InB.Key ? InA.Key < InB.Key : InA.Value < InB.Value;
	});
	for (const TPair<int32, int32>& Active : ActiveMorphs)
	{
		UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, static_cast<uint64>(static_cast<uint32>(Active.Key)));
		UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, static_cast<uint64>(static_cast<uint32>(Active.Value)));
	}
	const TArray<float>& Weights = InComponent->MorphTargetWeights;
	UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash,
		CityHash64(reinterpret_cast<const char*>(Weights.GetData()), Weights.Num() * sizeof(float)));
	if (InComponent->IsValidExternalMorphSetLODIndex(0))
	{
		const FExternalMorphWeightData& ExternalWeights = InComponent->GetExternalMorphWeights(0);
		TArray<int32> ExternalSetIds;
		ExternalSetIds.Reserve(ExternalWeights.MorphSets.Num());
		for (const TPair<int32, FExternalMorphSetWeights>& Set : ExternalWeights.MorphSets)
		{
			ExternalSetIds.Add(Set.Key);
		}
		ExternalSetIds.Sort();
		for (const int32 SetId : ExternalSetIds)
		{
			const FExternalMorphSetWeights& Set = ExternalWeights.MorphSets.FindChecked(SetId);
			UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, static_cast<uint64>(static_cast<uint32>(SetId)));
			UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, static_cast<uint64>(Set.Weights.Num()));
			UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash,
				CityHash64(reinterpret_cast<const char*>(Set.Weights.GetData()), Set.Weights.Num() * sizeof(float)));
		}
	}
	UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash,
		UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashTransforms(MakeArrayView(&InComponent->GetComponentTransform(), 1)));
	UE::CharacterEditTools::Tattoo::PosedPositions::Private::HashCombine(Hash, reinterpret_cast<UPTRINT>(InComponent->GetSkinnedAsset()));
	return Hash;
}

bool FCharacterTattooBuilderPosedPositions::CanSkinOnCPU(TNotNull<const USkinnedMeshComponent*> InComponent, FText& OutReason)
{
	const USkinnedAsset* Asset = InComponent->GetSkinnedAsset();
	const FSkeletalMeshRenderData* RenderData = Asset ? Asset->GetResourceForRendering() : nullptr;
	if (!RenderData || RenderData->LODRenderData.IsEmpty())
	{
		OutReason = LOCTEXT("NoRenderData", "the component has no skinned mesh render data.");
		return false;
	}
	const FSkeletalMeshLODRenderData& LOD = RenderData->LODRenderData[0];
	if (!LOD.StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess() || !LOD.StaticVertexBuffers.PositionVertexBuffer.GetVertexData()
		|| LOD.StaticVertexBuffers.PositionVertexBuffer.GetNumVertices() == 0)
	{
		OutReason = FText::Format(LOCTEXT("NoCPUPositions", "LOD0 of '{0}' has no CPU vertex positions."), FText::FromString(Asset->GetName()));
		return false;
	}
	const FSkinWeightVertexBuffer* SkinWeights = InComponent->GetSkinWeightBuffer(0);
	if (!SkinWeights || !SkinWeights->GetNeedsCPUAccess() || !SkinWeights->GetDataVertexBuffer()->GetWeightData()
		|| (SkinWeights->GetVariableBonesPerVertex() && !SkinWeights->GetLookupVertexBuffer()->GetLookupData())
		|| SkinWeights->GetNumVertices() == 0 || SkinWeights->GetVertexDataSize() == 0)
	{
		OutReason = FText::Format(LOCTEXT("NoCPUWeights", "LOD0 of '{0}' has no CPU skin weights."), FText::FromString(Asset->GetName()));
		return false;
	}
	if (InComponent->GetMeshDeformerInstanceForLOD(0))
	{
		OutReason = FText::Format(LOCTEXT("MeshDeformer", "'{0}' is deformed by a mesh deformer (GPU picker only)."), FText::FromString(Asset->GetName()));
		return false;
	}
	if (UE::CharacterEditTools::Tattoo::Picking::GetUnsupportedCPUDeformationReason(InComponent, OutReason))
	{
		return false;
	}
	return true;
}

#undef LOCTEXT_NAMESPACE

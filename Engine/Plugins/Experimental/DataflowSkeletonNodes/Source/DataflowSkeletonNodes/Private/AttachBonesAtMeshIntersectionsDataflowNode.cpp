// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AttachBonesAtMeshIntersectionsDataflowNode.h"

#include "AnimationRuntime.h"
#include "SkeletonDataflowUtils.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

FAttachBonesAtMeshIntersectionsDataflowNode::FAttachBonesAtMeshIntersectionsDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&BaseMesh);
	RegisterInputConnection(&AttachMesh);
	RegisterInputConnection(&MaxDistance);
	RegisterOutputConnection(&SkeletonOut);
}

namespace
{
	// Pull vertex positions and the index buffer out of a USkeletalMesh's first LOD.
	// Returns false if mesh data isn't available (cooked build, empty asset, no LODs).
	static bool ExtractMeshData(USkeletalMesh* Mesh, TArray<FVector>& OutPositions, TArray<uint32>& OutIndices)
	{
		OutPositions.Reset();
		OutIndices.Reset();
#if WITH_EDITORONLY_DATA
		if (!Mesh)
		{
			return false;
		}
		const FSkeletalMeshModel* Model = Mesh->GetImportedModel();
		if (!Model || Model->LODModels.Num() == 0)
		{
			return false;
		}
		const FSkeletalMeshLODModel& LOD = Model->LODModels[0];

		OutPositions.Reserve(LOD.NumVertices);
		for (const FSkelMeshSection& Sec : LOD.Sections)
		{
			for (const FSoftSkinVertex& V : Sec.SoftVertices)
			{
				OutPositions.Add(FVector(V.Position));
			}
		}
		OutIndices = LOD.IndexBuffer;
		return OutPositions.Num() > 0 && OutIndices.Num() >= 3;
#else
		return false;
#endif
	}
}

void FAttachBonesAtMeshIntersectionsDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&SkeletonOut))
	{
		return;
	}

	const TObjectPtr<USkeletalMesh>& BaseM   = GetValue(Context, &BaseMesh);
	const TObjectPtr<USkeletalMesh>& AttachM = GetValue(Context, &AttachMesh);

	FDataflowSkeleton Output;
	if (!BaseM)
	{
		Context.Warning(TEXT("AttachBonesAtMeshIntersections: BaseMesh is null."), this, Out);
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}
	Output.Copy(BaseM->GetRefSkeleton());

	const FReferenceSkeleton& OutSkel = Output.GetRefSkeleton();
	const int32 NumBaseBones = OutSkel.GetNum();
	Context.Info(FString::Printf(TEXT("AttachBonesAtMeshIntersections: base has %d bones; attach is %s."),
		NumBaseBones, AttachM ? TEXT("set") : TEXT("NULL")), this, Out);

	if (!AttachM || NumBaseBones == 0)
	{
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Phase 1: Extract mesh data.
	TArray<FVector> BasePos;
	TArray<FVector> AttachPos;
	TArray<uint32>  BaseIdx;
	TArray<uint32>  AttachIdx;
	if (!ExtractMeshData(BaseM, BasePos, BaseIdx) || !ExtractMeshData(AttachM, AttachPos, AttachIdx))
	{
		Context.Warning(TEXT("AttachBonesAtMeshIntersections: couldn't extract mesh data (cooked build, or asset has no LOD0)."), this, Out);
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}
	Context.Info(FString::Printf(TEXT("AttachBonesAtMeshIntersections: base=%d verts/%d tris, attach=%d verts/%d tris"),
		BasePos.Num(), BaseIdx.Num() / 3, AttachPos.Num(), AttachIdx.Num() / 3), this, Out);

	// Phase 2: Find the attach mesh's islands (connected pieces).
	TArray<TSet<int32>> AttachAdj;
	AttachAdj.SetNum(AttachPos.Num());
	for (int32 t = 0; t + 2 < AttachIdx.Num(); t += 3)
	{
		const int32 V0 = (int32)AttachIdx[t + 0];
		const int32 V1 = (int32)AttachIdx[t + 1];
		const int32 V2 = (int32)AttachIdx[t + 2];
		if (V0 >= AttachPos.Num() || V1 >= AttachPos.Num() || V2 >= AttachPos.Num())
		{
			continue;
		}
		AttachAdj[V0].Add(V1);
		AttachAdj[V0].Add(V2);
		AttachAdj[V1].Add(V0);
		AttachAdj[V1].Add(V2);
		AttachAdj[V2].Add(V0);
		AttachAdj[V2].Add(V1);
	}

	TArray<int32> VertIsland;
	VertIsland.Init(INDEX_NONE, AttachPos.Num());
	int32 NumIslands = 0;
	for (int32 v = 0; v < AttachPos.Num(); ++v)
	{
		if (VertIsland[v] != INDEX_NONE)
		{
			continue;
		}
		const int32 Id = NumIslands++;
		TArray<int32> Q;
		Q.Add(v);
		VertIsland[v] = Id;
		for (int32 qi = 0; qi < Q.Num(); ++qi)
		{
			for (const int32 Nb : AttachAdj[Q[qi]])
			{
				if (VertIsland[Nb] != INDEX_NONE)
				{
					continue;
				}
				VertIsland[Nb] = Id;
				Q.Add(Nb);
			}
		}
	}
	Context.Info(FString::Printf(TEXT("AttachBonesAtMeshIntersections: %d islands"), NumIslands), this, Out);
	if (NumIslands == 0)
	{
		SetValue(Context, MoveTemp(Output), &SkeletonOut);
		return;
	}

	// Phase 3: For each attach vertex, the squared distance to the nearest base triangle.
	// Brute force, O(attach verts x base triangles).
	const int32 NumBaseTris = BaseIdx.Num() / 3;
	TArray<double> VertDistSqToBase;
	VertDistSqToBase.SetNumUninitialized(AttachPos.Num());
	for (int32 v = 0; v < AttachPos.Num(); ++v)
	{
		const FVector P = AttachPos[v];
		double MinSq = TNumericLimits<double>::Max();
		for (int32 t = 0; t < NumBaseTris; ++t)
		{
			const int32 I0 = (int32)BaseIdx[t * 3 + 0];
			const int32 I1 = (int32)BaseIdx[t * 3 + 1];
			const int32 I2 = (int32)BaseIdx[t * 3 + 2];
			if (I0 >= BasePos.Num() || I1 >= BasePos.Num() || I2 >= BasePos.Num())
			{
				continue;
			}
			const FVector A = BasePos[I0];
			const FVector B = BasePos[I1];
			const FVector C = BasePos[I2];
			const FVector Closest = FMath::ClosestPointOnTriangleToPoint(P, A, B, C);
			const double DSq = FVector::DistSquared(P, Closest);
			if (DSq < MinSq)
			{
				MinSq = DSq;
			}
		}
		VertDistSqToBase[v] = MinSq;
	}

	// Phase 4: Per island, find the vertex closest to the base mesh.
	TArray<int32>  IslandBestVert;
	IslandBestVert.Init(INDEX_NONE, NumIslands);
	TArray<double> IslandBestDistSq;
	IslandBestDistSq.Init(TNumericLimits<double>::Max(), NumIslands);
	for (int32 v = 0; v < AttachPos.Num(); ++v)
	{
		const int32 Id = VertIsland[v];
		if (Id == INDEX_NONE)
		{
			continue;
		}
		if (VertDistSqToBase[v] < IslandBestDistSq[Id])
		{
			IslandBestDistSq[Id] = VertDistSqToBase[v];
			IslandBestVert[Id]   = v;
		}
	}

	// Phase 5: Give each attach bone the island of its nearest attach vertex.
	const FReferenceSkeleton&    AttachRefSkel = AttachM->GetRefSkeleton();
	const TArray<FMeshBoneInfo>& AttachBoneInfoArr = AttachRefSkel.GetRefBoneInfo();
	const int32 NumAttachBones = AttachRefSkel.GetNum();
	TArray<FTransform> AttachBoneCompSpace;
	FAnimationRuntime::FillUpComponentSpaceTransforms(AttachRefSkel, AttachRefSkel.GetRefBonePose(), AttachBoneCompSpace);

	TArray<int32> BoneIsland;
	BoneIsland.Init(INDEX_NONE, NumAttachBones);
	for (int32 b = 0; b < NumAttachBones; ++b)
	{
		const FVector BonePos = AttachBoneCompSpace[b].GetLocation();
		int32  BestV = INDEX_NONE;
		double BestDSq = TNumericLimits<double>::Max();
		for (int32 v = 0; v < AttachPos.Num(); ++v)
		{
			const double D = FVector::DistSquared(BonePos, AttachPos[v]);
			if (D < BestDSq)
			{
				BestDSq = D;
				BestV = v;
			}
		}
		if (BestV != INDEX_NONE)
		{
			BoneIsland[b] = VertIsland[BestV];
		}
	}

	// Phase 6: Track world transforms for parent lookup, and the names already used.
	TArray<FTransform> OutWorldTMs;
	OutWorldTMs.Reserve(NumBaseBones + NumIslands + NumAttachBones);
	{
		TArray<FTransform> BaseCompSpace;
		FAnimationRuntime::FillUpComponentSpaceTransforms(OutSkel, OutSkel.GetRefBonePose(), BaseCompSpace);
		OutWorldTMs.Append(BaseCompSpace);
	}

	TSet<FName> UsedNames;
	UsedNames.Reserve(NumBaseBones + NumIslands + NumAttachBones);
	{
		const TArray<FMeshBoneInfo>& OutInfoRef = OutSkel.GetRefBoneInfo();
		for (int32 i = 0; i < NumBaseBones; ++i)
		{
			UsedNames.Add(OutInfoRef[i].Name);
		}
	}

	auto UniquifyName = [&UsedNames](FString InName) -> TPair<FName, FString>
	{
		FName  AsFName = FName(*InName);
		if (UsedNames.Contains(AsFName))
		{
			const FString BaseName = InName;
			int32 Suffix = 2;
			do
			{
				InName  = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix++);
				AsFName = FName(*InName);
			} while (UsedNames.Contains(AsFName));
		}
		return TPair<FName, FString>(AsFName, InName);
	};

	// The modifier finishes the skeleton when it goes out of scope, so it must end before SetValue.
	{
		FReferenceSkeletonModifier Mod = Output.ModifySkeleton();
		const double MaxDist   = FMath::Max(0.0, (double)GetValue(Context, &MaxDistance));
		const double MaxDistSq = (MaxDist > 0.0)
			? MaxDist * MaxDist
			: TNumericLimits<double>::Max();

		// Phase 7: Add one intersection bone per island close enough to the base.
		TArray<int32> IntersectionBoneOutIdx;
		IntersectionBoneOutIdx.Init(INDEX_NONE, NumIslands);
		int32 NumEmitted = NumBaseBones;
		int32 NumIntersectionEmitted = 0;
		for (int32 Id = 0; Id < NumIslands; ++Id)
		{
			const int32 V = IslandBestVert[Id];
			if (V == INDEX_NONE)
			{
				continue;
			}
			if (IslandBestDistSq[Id] > MaxDistSq)
			{
				continue;
			}

			const FVector P = AttachPos[V];

			// Nearest base bone for parenting (only the base bones, not the ones added here).
			const int32 BestBone = FMath::Max(0, DataflowSkeletonNodes::FindNearestBone(P,
				TConstArrayView<FTransform>(OutWorldTMs.GetData(), NumBaseBones)));
			const FTransform ParentWTM = OutWorldTMs[BestBone];

			FTransform NewWTM = FTransform::Identity;
			NewWTM.SetLocation(P);
			const FTransform LocalTM = NewWTM.GetRelativeTransform(ParentWTM);

			const TPair<FName, FString> Named = UniquifyName(FString::Printf(TEXT("%s%02d"), *BonePrefix, Id + 1));

			FMeshBoneInfo NewInfo;
			NewInfo.Name        = Named.Key;
			NewInfo.ExportName  = Named.Value;
			NewInfo.ParentIndex = BestBone;
			Mod.Add(NewInfo, LocalTM);

			IntersectionBoneOutIdx[Id] = NumEmitted++;
			OutWorldTMs.Add(NewWTM);
			UsedNames.Add(Named.Key);
			++NumIntersectionEmitted;
		}

		// Phase 8: Add the attach bones, parents first. Each bone keeps its own parent when that
		// parent is in the same island, otherwise it goes under its island's intersection bone.
		// Bones in skipped islands are dropped.
		TArray<int32> AttachToOutIdx;
		AttachToOutIdx.Init(INDEX_NONE, NumAttachBones);
		int32 NumAttachEmitted = 0;
		for (int32 b = 0; b < NumAttachBones; ++b)
		{
			const int32 Island = BoneIsland[b];
			if (Island == INDEX_NONE)
			{
				continue;
			}
			if (IntersectionBoneOutIdx[Island] == INDEX_NONE)
			{
				continue;
			}

			int32      ParentOutIdx;
			FTransform ParentWTM;
			const int32 AttachParent = AttachBoneInfoArr[b].ParentIndex;
			if (AttachParent != INDEX_NONE
				&& BoneIsland[AttachParent] == Island
				&& AttachToOutIdx[AttachParent] != INDEX_NONE)
			{
				ParentOutIdx = AttachToOutIdx[AttachParent];
			}
			else
			{
				ParentOutIdx = IntersectionBoneOutIdx[Island];
			}
			ParentWTM = OutWorldTMs[ParentOutIdx];

			const FTransform LocalTM = AttachBoneCompSpace[b].GetRelativeTransform(ParentWTM);

			// Preserve the attach bone's original name to keep skin weights valid;
			// only suffix on a collision with something already in the output.
			const TPair<FName, FString> Named = UniquifyName(AttachBoneInfoArr[b].Name.ToString());

			FMeshBoneInfo NewInfo;
			NewInfo.Name        = Named.Key;
			NewInfo.ExportName  = Named.Value;
			NewInfo.ParentIndex = ParentOutIdx;
			Mod.Add(NewInfo, LocalTM);

			AttachToOutIdx[b] = NumEmitted++;
			OutWorldTMs.Add(AttachBoneCompSpace[b]);
			UsedNames.Add(Named.Key);
			++NumAttachEmitted;
		}

		Context.Info(FString::Printf(TEXT("AttachBonesAtMeshIntersections: emitted %d intersection bones (of %d islands) and %d attach bones (of %d)."),
			NumIntersectionEmitted, NumIslands, NumAttachEmitted, NumAttachBones), this, Out);
	}

	SetValue(Context, MoveTemp(Output), &SkeletonOut);
}

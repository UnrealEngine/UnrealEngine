// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MergeMeshesUsingSkeletonDataflowNode.h"

#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"
#include "SkeletalMeshMerge.h"
#include "SkeletalMeshMergeUtils.h"
#include "SkeletonDataflowUtils.h"
#include "UObject/Package.h"

FMergeMeshesUsingSkeletonDataflowNode::FMergeMeshesUsingSkeletonDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&MergedSkeleton);
	RegisterInputConnection(&SkeletalMeshA);
	RegisterInputConnection(&SkeletalMeshB);
	RegisterOutputConnection(&MergedMesh, &SkeletalMeshA);
}

namespace
{
	static void CopyRefSkeleton(const FReferenceSkeleton& Src, FReferenceSkeleton& Dst)
	{
		Dst = FReferenceSkeleton();
		FReferenceSkeletonModifier Mod(Dst, /*Skeleton=*/nullptr);
		const TArray<FMeshBoneInfo>& Info = Src.GetRefBoneInfo();
		const TArray<FTransform>&    Pose = Src.GetRefBonePose();
		const int32 N = Src.GetNum();
		for (int32 i = 0; i < N; ++i)
		{
			Mod.Add(Info[i], Pose[i], /*bAllowMultipleRoots=*/true);
		}
	}

	// Replace Copy's ref-skeleton with TargetRef and remap every per-LOD bone index.
	// SourceToMergedName maps a source bone name to the name to look up in TargetRef.
	// Source bones with no match use their nearest matched ancestor, so no vertex loses its weights.
	// Match counts are reported to Context on Node's Out.
	static bool RetargetMeshToSkeleton(UE::Dataflow::FContext& Context, const FDataflowNode* Node, const FDataflowOutput* Out, USkeletalMesh* Copy, const FReferenceSkeleton& TargetRef, TFunctionRef<FName(const FName&)> SourceToMergedName)
	{
		if (!Copy)
		{
			return false;
		}

		const FReferenceSkeleton  OldRef = Copy->GetRefSkeleton(); // copy, replaced below
		const TArray<FMeshBoneInfo>& OldInfo = OldRef.GetRefBoneInfo();
		const int32 OldN = OldRef.GetNum();

		TArray<int32> BoneRemap;
		BoneRemap.Init(INDEX_NONE, OldN);

		int32 NumDirect = 0;
		for (int32 i = 0; i < OldN; ++i)
		{
			const FName MergedName = SourceToMergedName(OldInfo[i].Name);
			const int32 DirectIdx = TargetRef.FindBoneIndex(MergedName);
			if (DirectIdx != INDEX_NONE)
			{
				BoneRemap[i] = DirectIdx;
				++NumDirect;
			}
		}

		// Ref-skeletons store parents before children, so by the time we visit bone i
		// in this forward pass every ancestor's BoneRemap[] is already set.
		int32 NumFallback = 0;
		for (int32 i = 0; i < OldN; ++i)
		{
			if (BoneRemap[i] != INDEX_NONE)
			{
				continue;
			}
			const int32 P = OldInfo[i].ParentIndex;
			BoneRemap[i] = (P == INDEX_NONE) ? 0 : BoneRemap[P];
			++NumFallback;
		}

		Context.Info(FString::Printf(TEXT("MergeMeshesUsingSkeleton: '%s' - %d direct, %d fallback (of %d source bones)."),
			*Copy->GetName(), NumDirect, NumFallback, OldN), Node, Out);

#if WITH_EDITORONLY_DATA
		if (FSkeletalMeshModel* Model = Copy->GetImportedModel())
		{
			for (FSkeletalMeshLODModel& LOD : Model->LODModels)
			{
				for (FSkelMeshSection& Sec : LOD.Sections)
				{
					for (FBoneIndexType& B : Sec.BoneMap)
					{
						B = static_cast<FBoneIndexType>(BoneRemap[B]);
					}
				}

				TArray<FBoneIndexType> NewRequired;
				NewRequired.Reserve(LOD.RequiredBones.Num());
				for (const FBoneIndexType B : LOD.RequiredBones)
				{
					NewRequired.AddUnique(static_cast<FBoneIndexType>(BoneRemap[B]));
				}
				NewRequired.Sort();
				LOD.RequiredBones = MoveTemp(NewRequired);

				TArray<FBoneIndexType> NewActive;
				NewActive.Reserve(LOD.ActiveBoneIndices.Num());
				for (const FBoneIndexType B : LOD.ActiveBoneIndices)
				{
					NewActive.AddUnique(static_cast<FBoneIndexType>(BoneRemap[B]));
				}
				NewActive.Sort();
				LOD.ActiveBoneIndices = MoveTemp(NewActive);
			}
		}
#endif

		Copy->SetRefSkeleton(TargetRef);
		Copy->GetRefBasesInvMatrix().Empty();
		Copy->CalculateInvRefMatrices();
		return true;
	}
}

void FMergeMeshesUsingSkeletonDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&MergedMesh))
	{
		return;
	}

	const FDataflowSkeleton& MergedIn = GetValue(Context, &MergedSkeleton);
	const TObjectPtr<const USkeletalMesh>& MeshA = GetValue(Context, &SkeletalMeshA);
	const TObjectPtr<const USkeletalMesh>& MeshB = GetValue(Context, &SkeletalMeshB);

	auto EmitNull = [this, &Context]()
	{
		TObjectPtr<const USkeletalMesh> Empty = nullptr;
		SetValue(Context, MoveTemp(Empty), &MergedMesh);
	};

	const FReferenceSkeleton& MergedRef = MergedIn.GetRefSkeleton();
	if (MergedRef.GetNum() == 0)
	{
		Context.Warning(TEXT("MergeMeshesUsingSkeleton: MergedSkeleton is empty - returning nullptr."), this, Out);
		EmitNull();
		return;
	}
	if (!MeshA || !MeshB)
	{
		Context.Warning(FString::Printf(TEXT("MergeMeshesUsingSkeleton: SkeletalMeshA=%s, SkeletalMeshB=%s - both required."),
			MeshA ? TEXT("set") : TEXT("NULL"),
			MeshB ? TEXT("set") : TEXT("NULL")), this, Out);
		EmitNull();
		return;
	}

	FReferenceSkeleton TargetRef;
	CopyRefSkeleton(MergedRef, TargetRef);

	Context.Info(FString::Printf(TEXT("MergeMeshesUsingSkeleton: target ref-skeleton has %d bones; BonePrefixA='%s', BonePrefixB='%s'."),
		TargetRef.GetNum(), *BonePrefixA, *BonePrefixB), this, Out);

	USkeletalMesh* CopyA = DuplicateObject<USkeletalMesh>(MeshA.Get(), GetTransientPackage());
	USkeletalMesh* CopyB = DuplicateObject<USkeletalMesh>(MeshB.Get(), GetTransientPackage());
	if (!CopyA || !CopyB)
	{
		Context.Warning(TEXT("MergeMeshesUsingSkeleton: DuplicateObject failed."), this, Out);
		EmitNull();
		return;
	}

	const FString PrefixA = BonePrefixA;
	const FString PrefixB = BonePrefixB;
	auto NameA = [&PrefixA](const FName& In) -> FName
	{
		if (PrefixA.IsEmpty())
		{
			return In;
		}
		return FName(*(PrefixA + In.ToString()));
	};
	auto NameB = [&PrefixB](const FName& In) -> FName
	{
		if (PrefixB.IsEmpty())
		{
			return In;
		}
		return FName(*(PrefixB + In.ToString()));
	};

	if (!RetargetMeshToSkeleton(Context, this, Out, CopyA, TargetRef, NameA) ||
		!RetargetMeshToSkeleton(Context, this, Out, CopyB, TargetRef, NameB))
	{
		EmitNull();
		return;
	}

	USkeletalMesh* OutMesh = NewObject<USkeletalMesh>(GetTransientPackage(), USkeletalMesh::StaticClass(), NAME_None, RF_Transient);

	TArray<USkeletalMesh*> Sources;
	Sources.Add(CopyA);
	Sources.Add(CopyB);
	TArray<FSkelMeshMergeSectionMapping> NoSectionMap;

	FSkeletalMeshMerge Merger(OutMesh, Sources, NoSectionMap, /*StripTopLODs=*/0);
	const bool bSuccess = Merger.DoMerge();

	if (bSuccess)
	{
		// FSkeletalMeshMerge leaves ImportedModel->LODModels empty, which crashes on PostLoad; fill it from the sources.
		DataflowSkeletonNodes::PopulateImportedModelFromSources(Context, this, Out, OutMesh, Sources);

		// The merge leaves the output with no USkeleton, which ordinary animation needs.
		DataflowSkeletonNodes::AssignTransientSkeleton(OutMesh);

		Context.Info(FString::Printf(TEXT("MergeMeshesUsingSkeleton: merged 2 meshes; output has %d bones."),
			OutMesh->GetRefSkeleton().GetNum()), this, Out);
		TObjectPtr<const USkeletalMesh> Result = OutMesh;
		SetValue(Context, MoveTemp(Result), &MergedMesh);
	}
	else
	{
		Context.Warning(TEXT("MergeMeshesUsingSkeleton: FSkeletalMeshMerge::DoMerge() returned false."), this, Out);
		EmitNull();
	}
}

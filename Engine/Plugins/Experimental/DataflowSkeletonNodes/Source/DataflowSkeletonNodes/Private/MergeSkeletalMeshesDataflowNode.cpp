// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MergeSkeletalMeshesDataflowNode.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletalMeshMerge.h"
#include "SkeletalMeshMergeUtils.h"
#include "SkeletonDataflowUtils.h"
#include "UObject/Package.h"

FMergeSkeletalMeshesDataflowNode::FMergeSkeletalMeshesDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&BaseMesh);
	RegisterInputConnection(&AttachMesh);
	RegisterOutputConnection(&MergedMesh, &BaseMesh);
}

void FMergeSkeletalMeshesDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&MergedMesh))
	{
		return;
	}

	const TObjectPtr<const USkeletalMesh>& BaseM = GetValue(Context, &BaseMesh);
	const TObjectPtr<const USkeletalMesh>& AttachM = GetValue(Context, &AttachMesh);

	Context.Info(FString::Printf(TEXT("MergeSkeletalMeshes: BaseMesh is %s; AttachMesh is %s."),
		BaseM   ? TEXT("set") : TEXT("NULL"),
		AttachM ? TEXT("set") : TEXT("NULL")), this, Out);

	if (!BaseM || !AttachM)
	{
		Context.Warning(TEXT("MergeSkeletalMeshes: one or both inputs are null - returning nullptr."), this, Out);
		TObjectPtr<const USkeletalMesh> Empty = nullptr;
		SetValue(Context, MoveTemp(Empty), &MergedMesh);
		return;
	}

	// The output mesh lives in the transient package.
	USkeletalMesh* OutMesh = NewObject<USkeletalMesh>(GetTransientPackage(), USkeletalMesh::StaticClass(), NAME_None, RF_Transient);

	// FSkeletalMeshMerge takes non-const source meshes but only reads them.
	TArray<USkeletalMesh*> Sources;
	Sources.Add(const_cast<USkeletalMesh*>(BaseM.Get()));
	Sources.Add(const_cast<USkeletalMesh*>(AttachM.Get()));

	TArray<FSkelMeshMergeSectionMapping> SectionMapping; // empty -> auto

	FSkeletalMeshMerge Merger(OutMesh, Sources, SectionMapping, /*StripTopLODs=*/0);
	const bool bSuccess = Merger.DoMerge();

	if (bSuccess)
	{
		DataflowSkeletonNodes::PopulateImportedModelFromSources(Context, this, Out, OutMesh, Sources);

		// The merge leaves the output with no USkeleton, which ordinary animation needs.
		DataflowSkeletonNodes::AssignTransientSkeleton(OutMesh);

		Context.Info(FString::Printf(TEXT("MergeSkeletalMeshes: merged %d source meshes; output has %d bones."),
			Sources.Num(), OutMesh->GetRefSkeleton().GetNum()), this, Out);
		TObjectPtr<const USkeletalMesh> Result = OutMesh;
		SetValue(Context, MoveTemp(Result), &MergedMesh);
	}
	else
	{
		Context.Warning(TEXT("MergeSkeletalMeshes: FSkeletalMeshMerge::DoMerge() returned false."), this, Out);
		TObjectPtr<const USkeletalMesh> Empty = nullptr;
		SetValue(Context, MoveTemp(Empty), &MergedMesh);
	}
}

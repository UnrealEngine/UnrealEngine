// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletonBoneNamingDebug.h"

#include "Dataflow/DataflowSkeleton.h"
#include "HAL/IConsoleManager.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "SkeletonBoneNamingPlansSimple.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY(LogDataflowBoneNaming);

namespace DataflowSkeletonNodes
{
	namespace CVars
	{
		static int32 DumpBoneNaming = 0;
		static FAutoConsoleVariableRef CVarDumpBoneNaming(
			TEXT("p.DataflowSkeletonNodes.DumpBoneNaming"),
			DumpBoneNaming,
			TEXT("When non-zero, bone-naming Dataflow nodes log their full output skeleton ")
			TEXT("(index, name, parent index, component-space location) to LogDataflowBoneNaming. ")
			TEXT("Useful for diffing node output between builds."));

		static FString BoneNamingDumpTag;
		static FAutoConsoleVariableRef CVarBoneNamingDumpTag(
			TEXT("p.DataflowSkeletonNodes.BoneNamingDumpTag"),
			BoneNamingDumpTag,
			TEXT("Free-form tag prefixed to every bone-naming dump line. Set this to the asset ")
			TEXT("being evaluated so a single captured log can be split per asset."));
	}

	bool IsBoneNamingDumpEnabled()
	{
		return CVars::DumpBoneNaming != 0;
	}

	void DumpNamedSkeleton(const FString& Label, const FDataflowSkeleton& Skeleton)
	{
		if (!IsBoneNamingDumpEnabled())
		{
			return;
		}

		const FString Tag = CVars::BoneNamingDumpTag.IsEmpty()
			? Label
			: CVars::BoneNamingDumpTag + TEXT("|") + Label;

		const FReferenceSkeleton& RefSkel = Skeleton.GetRefSkeleton();
		const TArray<FMeshBoneInfo>& RefBoneInfo = RefSkel.GetRefBoneInfo();
		const TArray<FTransform>& RefPose = RefSkel.GetRefBonePose();
		const int32 NumBones = RefSkel.GetNum();

		UE_LOGF(LogDataflowBoneNaming, Display,
			"[%ls] BEGIN DUMP - %d bones", *Tag, NumBones);

		TArray<FTransform> CompSpace;
		CompSpace.SetNum(NumBones);

		for (int32 Index = 0; Index < NumBones; ++Index)
		{
			const int32 ParentIndex = RefBoneInfo[Index].ParentIndex;
			CompSpace[Index] = (ParentIndex == INDEX_NONE)
				? RefPose[Index]
				: RefPose[Index] * CompSpace[ParentIndex];

			const FVector Location = CompSpace[Index].GetLocation();

			UE_LOGF(LogDataflowBoneNaming, Display,
				"[%ls] %03d | %ls | parent=%03d | %.4f %.4f %.4f",
				*Tag,
				Index,
				*RefBoneInfo[Index].Name.ToString(),
				ParentIndex,
				Location.X, Location.Y, Location.Z);
		}

		UE_LOGF(LogDataflowBoneNaming, Display,
			"[%ls] END DUMP", *Tag);
	}

#if WITH_EDITOR
	/**
	 * Runs the biped conform plan directly, without a Dataflow graph.
	 *
	 *   DataflowSkeletonNodes.TestBipedConform <SkeletalMeshPath> <TemplateSkeletonPath>
	 *
	 * Dataflow exposes no scriptable node creation, so without this the plan can only be exercised
	 * by hand in the editor. Callable from the Python commandlet via execute_console_command,
	 * which makes the whole plan verifiable headlessly.
	 *
	 * The key case it enables: pass a mesh together with its OWN skeleton as the template. The
	 * template fractions and the detected fractions are then identical numbers, so the output must
	 * reproduce the reference pose and any drift is a genuine bug.
	 */
	static void TestBipedConformCommand(const TArray<FString>& Args)
	{
		if (Args.Num() < 2)
		{
			UE_LOGF(LogDataflowBoneNaming, Error,
				"usage: DataflowSkeletonNodes.TestBipedConform <SkeletalMeshPath> <TemplateSkeletonPath>");
			return;
		}

		USkeletalMesh* SourceMesh = ::LoadObject<USkeletalMesh>(nullptr, *Args[0]);
		if (!SourceMesh)
		{
			UE_LOGF(LogDataflowBoneNaming, Error, "could not load skeletal mesh '%ls'", *Args[0]);
			return;
		}
		USkeleton* Template = ::LoadObject<USkeleton>(nullptr, *Args[1]);
		if (!Template)
		{
			UE_LOGF(LogDataflowBoneNaming, Error, "could not load template skeleton '%ls'", *Args[1]);
			return;
		}

		// Stand in for the medial-derived input: the mesh's own reference skeleton.
		FDataflowSkeleton Input;
		Input.Copy(SourceMesh->GetRefSkeleton());

		BoneNaming::FBipedPlanParams PlanParams;
		PlanParams.TemplateSkeleton = Template;

		// Optional joint height adjustments, in world units, so each can be verified to move its
		// own joint by exactly the amount given. The elbow, knee and ankle are the ones at risk:
		// they are sampled rather than template-offset, so an adjustment applied in the wrong
		// place would leave them completely unmoved.
		auto ArgFloat = [&Args](int32 Index) -> float
		{
			return Args.IsValidIndex(Index) ? FCString::Atof(*Args[Index]) : 0.f;
		};
		PlanParams.ShoulderHeightAdjust = ArgFloat(2);
		PlanParams.ElbowHeightAdjust    = ArgFloat(3);
		PlanParams.HipHeightAdjust      = ArgFloat(4);
		PlanParams.KneeHeightAdjust     = ArgFloat(5);
		PlanParams.AnkleHeightAdjust    = ArgFloat(6);

		BoneNaming::FPlanDiagnostics Diag;
		Diag.Info = [](const FString& Message)
		{
			UE_LOGF(LogDataflowBoneNaming, Display, "[TestBipedConform] %ls", *Message);
		};
		Diag.Warn = [](const FString& Message)
		{
			UE_LOGF(LogDataflowBoneNaming, Warning, "[TestBipedConform] %ls", *Message);
		};

		UE_LOGF(LogDataflowBoneNaming, Display,
			"[TestBipedConform] mesh='%ls' (%d bones)  template='%ls' (%d bones)",
			*SourceMesh->GetName(), SourceMesh->GetRefSkeleton().GetNum(),
			*Template->GetName(), Template->GetReferenceSkeleton().GetNum());

		FDataflowSkeleton Output;
		const bool bRan = BoneNaming::RunBipedPlan(PlanParams, Input, Output, Diag);
		if (!bRan)
		{
			UE_LOGF(LogDataflowBoneNaming, Error, "[TestBipedConform] plan reported failure");
			return;
		}

		// Force the dump on for this call so the command is useful without setting the CVar.
		const int32 Saved = CVars::DumpBoneNaming;
		CVars::DumpBoneNaming = 1;
		DumpNamedSkeleton(TEXT("TestBipedConform"), Output);
		CVars::DumpBoneNaming = Saved;
	}

	static FAutoConsoleCommand TestBipedConformCmd(
		TEXT("DataflowSkeletonNodes.TestBipedConform"),
		TEXT("Runs the biped conform plan without a graph: <SkeletalMeshPath> <TemplateSkeletonPath> ")
		TEXT("[shoulder] [elbow] [hip] [knee] [ankle] height adjustments in world units"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&TestBipedConformCommand));

	/**
	 * Dumps a USkeleton ASSET's reference pose, so what actually landed on disk can be compared
	 * against what a node reported producing.
	 *
	 *   DataflowSkeletonNodes.DumpSkeletonAsset /Game/Path/SK_Thing
	 *
	 * The node dumps show what the conform computed; this shows what the saved asset holds. When
	 * those two disagree the asset is stale, which is exactly the failure that made a fixed
	 * algorithm look unchanged in the editor.
	 */
	static void DumpSkeletonAssetCommand(const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOGF(LogDataflowBoneNaming, Error,
				"usage: DataflowSkeletonNodes.DumpSkeletonAsset <SkeletonPath> [BoneNameFilter]");
			return;
		}

		const USkeleton* Skel = ::LoadObject<USkeleton>(nullptr, *Args[0]);
		if (!Skel)
		{
			UE_LOGF(LogDataflowBoneNaming, Error, "could not load skeleton '%ls'", *Args[0]);
			return;
		}

		const FReferenceSkeleton&    Ref  = Skel->GetReferenceSkeleton();
		const TArray<FMeshBoneInfo>& Info = Ref.GetRawRefBoneInfo();
		const TArray<FTransform>&    Pose = Ref.GetRawRefBonePose();

		TArray<FTransform> CompSpace;
		CompSpace.SetNum(Info.Num());

		UE_LOGF(LogDataflowBoneNaming, Display,
			"[DumpSkeletonAsset] '%ls' - %d bones", *Skel->GetName(), Info.Num());

		for (int32 Bone = 0; Bone < Info.Num(); ++Bone)
		{
			const int32 Parent = Info[Bone].ParentIndex;
			CompSpace[Bone] = (Parent == INDEX_NONE)
				? Pose[Bone]
				: Pose[Bone] * CompSpace[Parent];

			const FString Name = Info[Bone].Name.ToString();
			if (Args.Num() >= 2 && !Name.Contains(Args[1]))
			{
				continue;
			}
			const FVector Loc = CompSpace[Bone].GetLocation();
			UE_LOGF(LogDataflowBoneNaming, Display,
				"[DumpSkeletonAsset] %03d | %ls | parent=%03d | %.4f %.4f %.4f",
				Bone, *Name, Parent, Loc.X, Loc.Y, Loc.Z);
		}
	}

	static FAutoConsoleCommand DumpSkeletonAssetCmd(
		TEXT("DataflowSkeletonNodes.DumpSkeletonAsset"),
		TEXT("Logs a skeleton asset's reference pose in component space: <SkeletonPath> [BoneNameFilter]"),
		FConsoleCommandWithArgsDelegate::CreateStatic(&DumpSkeletonAssetCommand));

#endif // WITH_EDITOR
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/BitArray.h"

#include "DataTypes/PVFoliageInfo.h"
#include "DataTypes/PVLODData.h"

#include "Facades/PVAttributesNames.h"
#include "Facades/PVFoliageFacade.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Helpers/PVDistributionHelper.h"

#include "Implementations/PVFoliage.h"

#include "Tests/PVLODTestFixtures.h"
#include "Tests/PVTestsCommon.h"

#include "Utils/PVAttributes.h"

#define PV_FOLIAGE_PROJECTION_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(FoliageProjection, TestName)

namespace PVFoliageProjectionTests
{
	using namespace PVTestFixtures;
	using PV::DistributionHelper::FBranchArcTable;
	using PV::DistributionHelper::FReprojectionStats;
	using PV::Facades::FFoliageEntryData;
	using PV::Facades::FFoliageFacade;

	// Enough instances to cover every branch several times over.
	constexpr int32 NumSourceInstances = 64;

	// Ids are neither zero based nor contiguous, so an id can never be confused with an array index.
	constexpr int32 FirstInstanceID = 11;
	constexpr int32 InstanceIDStride = 3;

	constexpr float PositionTolerance = 1.0e-3f;

	// Smallest movement a replaced chord must show for a position check to mean anything.
	constexpr float MinChordDeviation = 0.1f;

	static const FSoftObjectPath& GetFirstMeshPath()
	{
		static const FSoftObjectPath Path(TEXT("/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial"));
		return Path;
	}

	static const FSoftObjectPath& GetSecondMeshPath()
	{
		static const FSoftObjectPath Path(TEXT("/Engine/EngineMaterials/DefaultDecalMaterial.DefaultDecalMaterial"));
		return Path;
	}

	static FVector3f GetStandoff()
	{
		return FVector3f(0.0f, 9.0f, 0.0f);
	}

	struct FAttachment
	{
		int32 BranchIndex = 0;
		FVector3f Pivot = FVector3f::ZeroVector;
		float LengthFromRoot = 0.0f;
		int32 InstanceID = INDEX_NONE;
		int32 PaletteRow = 0;
	};

	static TArray<FPVFoliageInfo> MakePalette()
	{
		TArray<FPVFoliageInfo> Palette;
		Palette.Reserve(2);
		Palette.AddDefaulted_GetRef().Mesh = TSoftObjectPtr<UObject>(GetFirstMeshPath());
		Palette.AddDefaulted_GetRef().Mesh = TSoftObjectPtr<UObject>(GetSecondMeshPath());

		return Palette;
	}

	static FVector3f GetPosition(const FManagedArrayCollection& InSkeleton, const int32 InPointIndex)
	{
		return PV::FPointPositionAttribute::GetAttribute(InSkeleton)[InPointIndex];
	}

	static float GetLengthFromRoot(const FManagedArrayCollection& InSkeleton, const int32 InPointIndex)
	{
		return PV::FPointLengthFromRootAttribute::GetAttribute(InSkeleton)[InPointIndex];
	}

	static FVector3f SampleSegment(const FManagedArrayCollection& InSkeleton, const int32 InPointA, const int32 InPointB,
	                               const float InLengthFromRoot)
	{
		const float LengthA = GetLengthFromRoot(InSkeleton, InPointA);
		const float Span = GetLengthFromRoot(InSkeleton, InPointB) - LengthA;
		const float Alpha = Span > 0.0f ? FMath::Clamp((InLengthFromRoot - LengthA) / Span, 0.0f, 1.0f) : 0.0f;

		return FMath::Lerp(GetPosition(InSkeleton, InPointA), GetPosition(InSkeleton, InPointB), Alpha);
	}

	static void ReduceTargetMeshedPoints(FPVLODData& InOutTarget, const FBranchArcTable& InSourceArcs)
	{
		TSet<int32> ProtectedPoints;
		for (int32 BranchIndex = 0; BranchIndex < InSourceArcs.NumBranches(); ++BranchIndex)
		{
			const TConstArrayView<int32> Arc = InSourceArcs.GetArc(BranchIndex);
			if (!Arc.IsEmpty())
			{
				ProtectedPoints.Add(Arc[0]);
				ProtectedPoints.Add(Arc.Last());
			}
		}

		for (int32 BranchIndex = 0; BranchIndex < InSourceArcs.NumBranches(); ++BranchIndex)
		{
			const TConstArrayView<int32> Arc = InSourceArcs.GetArc(BranchIndex);

			for (int32 ArcIndex = 1; ArcIndex + 2 < Arc.Num(); ArcIndex += 2)
			{
				const int32 PointIndex = Arc[ArcIndex];
				if (!ProtectedPoints.Contains(PointIndex) && InOutTarget.MeshedPoints.IsValidIndex(PointIndex))
				{
					InOutTarget.MeshedPoints[PointIndex] = false;
				}
			}
		}
	}

	static bool MakeSourceAndTargets(const int32 InNumTargets, FPVLODData& OutSource, TArray<FPVLODData>& OutTargets,
	                                 FBranchArcTable& OutSourceArcs)
	{
		TArray<FPVLODData> Chain;
		if (!GenerateChain(MakeParams(), {MakeLODParams(0.0f, 0.0f)}, Chain) || Chain.Num() != 1 || !Chain[0].IsValid())
		{
			return false;
		}

		OutSource = MoveTemp(Chain[0]);

		if (!OutSource.HasMeshedPointsMask())
		{
			return false;
		}

		FPVFoliage::BuildLODArcTable(OutSource, OutSourceArcs);

		OutTargets.Reset(InNumTargets);
		for (int32 TargetIndex = 0; TargetIndex < InNumTargets; ++TargetIndex)
		{
			FPVLODData& Target = OutTargets.Add_GetRef(OutSource.DeepCopy());
			ReduceTargetMeshedPoints(Target, OutSourceArcs);

			if (Target.MeshedPoints.CountSetBits() >= OutSource.MeshedPoints.CountSetBits())
			{
				return false;
			}
		}

		return true;
	}

	static TArray<FAttachment> CollectAttachments(const FPVLODData& InSourceLOD, const FBranchArcTable& InSourceArcs,
	                                              const int32 InNumAttachments, const int32 InNumPaletteRows)
	{
		TArray<FAttachment> Attachments;

		const FManagedArrayCollection& Skeleton = InSourceLOD.GetSkeletonCollection();
		const PV::FPointPositionAttributeConstView Positions = PV::FPointPositionAttribute::FindAttribute(Skeleton);
		const PV::FPointLengthFromRootAttributeConstView LengthFromRoot = PV::FPointLengthFromRootAttribute::FindAttribute(Skeleton);

		const int32 NumBranches = InSourceArcs.NumBranches();
		if (!Positions.IsValid() || !LengthFromRoot.IsValid() || NumBranches == 0 || InNumPaletteRows <= 0)
		{
			return Attachments;
		}

		Attachments.Reserve(InNumAttachments);
		for (int32 Index = 0; Index < InNumAttachments; ++Index)
		{
			const int32 BranchIndex = Index % NumBranches;
			const TConstArrayView<int32> Arc = InSourceArcs.GetArc(BranchIndex);
			if (Arc.IsEmpty())
			{
				continue;
			}

			const int32 PointOrdinal = (Index / NumBranches) % Arc.Num();
			const int32 PointIndex = Arc[PointOrdinal];

			FAttachment& Attachment = Attachments.AddDefaulted_GetRef();
			Attachment.BranchIndex = BranchIndex;
			Attachment.Pivot = Positions[PointIndex] + GetStandoff();
			Attachment.LengthFromRoot = LengthFromRoot[PointIndex];
			Attachment.InstanceID = FirstInstanceID + Index * InstanceIDStride;
			Attachment.PaletteRow = Index % InNumPaletteRows;
		}

		return Attachments;
	}

	static int32 SeedFoliage(FPVLODData& InOutLOD, const TArray<FPVFoliageInfo>& InPalette, const TConstArrayView<FAttachment> InAttachments)
	{
		const int32 PaletteOffset = InOutLOD.MakeFoliageFacade().AppendFoliageInfos(InPalette);
		const int32 FirstEntryIndex = InOutLOD.GetMutableSkeletonCollection().AddElements(InAttachments.Num(), PV::GroupNames::FoliageGroup);

		PV::Facades::FFoliageFacade Facade = InOutLOD.MakeFoliageFacade();
		for (int32 Index = 0; Index < InAttachments.Num(); ++Index)
		{
			FFoliageEntryData Entry = {};
			Entry.NameId = PaletteOffset + InAttachments[Index].PaletteRow;
			Entry.BranchId = InAttachments[Index].BranchIndex;
			Entry.PivotPoint = InAttachments[Index].Pivot;
			Entry.UpVector = FVector3f::UpVector;
			Entry.NormalVector = FVector3f::ForwardVector;
			Entry.Scale = 1.0f;
			Entry.LengthFromRoot = InAttachments[Index].LengthFromRoot;
			Entry.ParentBoneID = INDEX_NONE;
			Entry.InstanceID = InAttachments[Index].InstanceID;

			Facade.SetFoliageEntry(FirstEntryIndex + Index, Entry);
		}

		return PaletteOffset;
	}

	static bool MakeDistributedSourceAndTargets(const int32 InNumTargets, const TArray<FPVFoliageInfo>& InPalette, FPVLODData& OutSource,
	                                            TArray<FPVLODData>& OutTargets, int32& OutSourcePaletteOffset,
	                                            TArray<FAttachment>& OutAttachments)
	{
		FBranchArcTable SourceArcs;
		if (!MakeSourceAndTargets(InNumTargets, OutSource, OutTargets, SourceArcs))
		{
			return false;
		}

		OutAttachments = CollectAttachments(OutSource, SourceArcs, NumSourceInstances, InPalette.Num());
		if (OutAttachments.Num() != NumSourceInstances)
		{
			return false;
		}

		OutSourcePaletteOffset = SeedFoliage(OutSource, InPalette, OutAttachments);

		return true;
	}

	static TArray<int32> GetInstanceIDs(const FPVLODData& InLOD)
	{
		TArray<int32> InstanceIDs;
		if (!InLOD.Skeleton.IsValid())
		{
			return InstanceIDs;
		}

		const PV::Facades::FFoliageFacade Facade = InLOD.MakeFoliageFacade();
		if (!Facade.IsValid())
		{
			return InstanceIDs;
		}

		const TManagedArray<int32>& Source = Facade.GetInstanceIDs();
		InstanceIDs.Reserve(Source.Num());
		for (int32 Index = 0; Index < Source.Num(); ++Index)
		{
			InstanceIDs.Add(Source[Index]);
		}

		return InstanceIDs;
	}

	static TArray<int32> GetNameIDs(const FPVLODData& InLOD)
	{
		TArray<int32> NameIDs;
		if (!InLOD.Skeleton.IsValid())
		{
			return NameIDs;
		}

		const PV::Facades::FFoliageFacade Facade = InLOD.MakeFoliageFacade();
		if (!Facade.IsValid())
		{
			return NameIDs;
		}

		const TManagedArray<int32>& Source = Facade.GetFoliageNameIDs();
		NameIDs.Reserve(Source.Num());
		for (int32 Index = 0; Index < Source.Num(); ++Index)
		{
			NameIDs.Add(Source[Index]);
		}

		return NameIDs;
	}

	static FVector3f GetPivot(const FPVLODData& InLOD, const int32 InInstanceIndex)
	{
		return PV::FFoliagePivotPointAttribute::GetAttribute(InLOD.GetSkeletonCollection())[InInstanceIndex];
	}

	static int32 GetNumProjected(const FReprojectionStats& InStats)
	{
		return InStats.NumExact + InStats.NumClamped + InStats.NumFailed();
	}

	struct FSurvivingSegment
	{
		int32 BranchIndex = INDEX_NONE;
		int32 PointA = INDEX_NONE;
		int32 PointB = INDEX_NONE;

		bool IsValid() const
		{
			return BranchIndex != INDEX_NONE;
		}
	};

	struct FDroppedPoint
	{
		int32 BranchIndex = INDEX_NONE;
		int32 PointIndex = INDEX_NONE;
		int32 ChordStart = INDEX_NONE;
		int32 ChordEnd = INDEX_NONE;

		bool IsValid() const
		{
			return BranchIndex != INDEX_NONE;
		}
	};

	static FSurvivingSegment FindSurvivingSegment(const FManagedArrayCollection& InSkeleton, const FBranchArcTable& InSourceArcs,
	                                              const FBranchArcTable& InTargetArcs)
	{
		for (int32 BranchIndex = 0; BranchIndex < InSourceArcs.NumBranches(); ++BranchIndex)
		{
			const TConstArrayView<int32> SourceArc = InSourceArcs.GetArc(BranchIndex);
			const TConstArrayView<int32> TargetArc = InTargetArcs.GetArc(BranchIndex);

			for (int32 ArcIndex = 0; ArcIndex + 1 < SourceArc.Num(); ++ArcIndex)
			{
				const int32 PointA = SourceArc[ArcIndex];
				const int32 PointB = SourceArc[ArcIndex + 1];

				const int32 TargetIndexOfA = TargetArc.Find(PointA);
				const bool bIsAlsoAdjacentInTheTarget = TargetIndexOfA != INDEX_NONE
					&& TargetArc.IsValidIndex(TargetIndexOfA + 1)
					&& TargetArc[TargetIndexOfA + 1] == PointB;

				if (bIsAlsoAdjacentInTheTarget && GetLengthFromRoot(InSkeleton, PointB) > GetLengthFromRoot(InSkeleton, PointA))
				{
					return {BranchIndex, PointA, PointB};
				}
			}
		}

		return {};
	}

	static FDroppedPoint FindDroppedPoint(const FManagedArrayCollection& InSkeleton, const FBranchArcTable& InSourceArcs,
	                                      const FBranchArcTable& InTargetArcs)
	{
		for (int32 BranchIndex = 0; BranchIndex < InSourceArcs.NumBranches(); ++BranchIndex)
		{
			const TConstArrayView<int32> SourceArc = InSourceArcs.GetArc(BranchIndex);
			const TConstArrayView<int32> TargetArc = InTargetArcs.GetArc(BranchIndex);

			for (int32 ArcIndex = 1; ArcIndex + 1 < SourceArc.Num(); ++ArcIndex)
			{
				const int32 PointIndex = SourceArc[ArcIndex];
				if (TargetArc.Contains(PointIndex))
				{
					continue;
				}

				const int32 ChordStartInTarget = TargetArc.Find(SourceArc[ArcIndex - 1]);
				if (ChordStartInTarget == INDEX_NONE || !TargetArc.IsValidIndex(ChordStartInTarget + 1))
				{
					continue;
				}

				const int32 ChordStart = TargetArc[ChordStartInTarget];
				const int32 ChordEnd = TargetArc[ChordStartInTarget + 1];

				const FVector3f Chord = SampleSegment(InSkeleton, ChordStart, ChordEnd, GetLengthFromRoot(InSkeleton, PointIndex));
				if (FVector3f::Dist(Chord, GetPosition(InSkeleton, PointIndex)) > MinChordDeviation)
				{
					return {BranchIndex, PointIndex, ChordStart, ChordEnd};
				}
			}
		}

		return {};
	}

	static FAttachment MakeAttachment(const FManagedArrayCollection& InSkeleton, const int32 InBranchIndex, const int32 InPointIndex,
	                                  const int32 InInstanceID)
	{
		FAttachment Attachment;
		Attachment.BranchIndex = InBranchIndex;
		Attachment.Pivot = GetPosition(InSkeleton, InPointIndex) + GetStandoff();
		Attachment.LengthFromRoot = GetLengthFromRoot(InSkeleton, InPointIndex);
		Attachment.InstanceID = InInstanceID;

		return Attachment;
	}
}

PV_FOLIAGE_PROJECTION_TEST(TheWholeSourceSetIsCarriedInSourceOrder)
{
	using namespace PVFoliageProjectionTests;

	const TArray<FPVFoliageInfo> Palette = MakePalette();

	FPVLODData Source;
	TArray<FPVLODData> Targets;
	int32 SourcePaletteOffset = INDEX_NONE;
	TArray<FAttachment> Attachments;
	UTEST_TRUE("Source and target built", MakeDistributedSourceAndTargets(1, Palette, Source, Targets, SourcePaletteOffset, Attachments));
	UTEST_TRUE("The source's palette was appended", SourcePaletteOffset >= 0);

	const TArray<int32> SourceInstanceIDs = GetInstanceIDs(Source);
	UTEST_EQUAL("The source carries what it was seeded with", SourceInstanceIDs.Num(), NumSourceInstances);
	UTEST_TRUE("The target starts out carrying nothing", GetInstanceIDs(Targets[0]).IsEmpty());

	UTEST_NOT_EQUAL("Instance ids are not array positions", SourceInstanceIDs[1], 1);

	const FReprojectionStats Stats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], Palette, /*InTargetLODIndex=*/1);

	UTEST_EQUAL("The projection carried the whole source set", GetNumProjected(Stats), NumSourceInstances);

	UTEST_TRUE("The target reproduces the source set exactly, in order", GetInstanceIDs(Targets[0]) == SourceInstanceIDs);

	return true;
}

PV_FOLIAGE_PROJECTION_TEST(APivotOnASurvivingSegmentDoesNotMoveAndOneOnADroppedSegmentLandsOnTheChord)
{
	using namespace PVFoliageProjectionTests;

	const TArray<FPVFoliageInfo> Palette = MakePalette();

	FPVLODData Source;
	TArray<FPVLODData> Targets;
	FBranchArcTable SourceArcs;
	UTEST_TRUE("Source and target built", MakeSourceAndTargets(1, Source, Targets, SourceArcs));

	FBranchArcTable TargetArcs;
	FPVFoliage::BuildLODArcTable(Targets[0], TargetArcs);

	const FManagedArrayCollection& Skeleton = Source.GetSkeletonCollection();

	const FSurvivingSegment Surviving = FindSurvivingSegment(Skeleton, SourceArcs, TargetArcs);
	UTEST_TRUE("The reduction left a segment untouched to place an instance on", Surviving.IsValid());

	const FDroppedPoint Dropped = FindDroppedPoint(Skeleton, SourceArcs, TargetArcs);
	UTEST_TRUE("And dropped a point whose replacement chord genuinely moves", Dropped.IsValid());

	const float SurvivingLengthFromRoot =
		0.5f * (GetLengthFromRoot(Skeleton, Surviving.PointA) + GetLengthFromRoot(Skeleton, Surviving.PointB));
	const FVector3f SurvivingPivot =
		SampleSegment(Skeleton, Surviving.PointA, Surviving.PointB, SurvivingLengthFromRoot) + GetStandoff();

	FAttachment OnASurvivingSegment = MakeAttachment(Skeleton, Surviving.BranchIndex, Surviving.PointA, /*InInstanceID=*/FirstInstanceID);
	OnASurvivingSegment.Pivot = SurvivingPivot;
	OnASurvivingSegment.LengthFromRoot = SurvivingLengthFromRoot;

	TArray<FAttachment> Attachments;
	Attachments.Add(OnASurvivingSegment);
	Attachments.Add(MakeAttachment(Skeleton, Dropped.BranchIndex, Dropped.PointIndex, /*InInstanceID=*/FirstInstanceID + InstanceIDStride));

	const FVector3f DroppedPointPosition = GetPosition(Skeleton, Dropped.PointIndex);
	SeedFoliage(Source, Palette, Attachments);

	const FReprojectionStats Stats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], Palette, /*InTargetLODIndex=*/1);

	UTEST_EQUAL("Both resolved inside their branch", Stats.NumExact, Attachments.Num());
	UTEST_EQUAL("Neither was clamped", Stats.NumClamped, 0);
	UTEST_EQUAL("Neither branch was degenerate", Stats.NumDegenerate, 0);
	UTEST_EQUAL("And both branches are described by the target", Stats.NumMissingBranch, 0);

	UTEST_TRUE("The instance on the surviving segment did not move", GetPivot(Targets[0], 0).Equals(SurvivingPivot, PositionTolerance));

	const FVector3f ExpectedBase = SampleSegment(Skeleton, Dropped.ChordStart, Dropped.ChordEnd, Attachments[1].LengthFromRoot);
	UTEST_TRUE("The chord really differs from the point it replaced",
		FVector3f::Dist(ExpectedBase, DroppedPointPosition) > MinChordDeviation);
	UTEST_TRUE("The instance on the dropped point sits on the chord the coarse mesh is built from",
		GetPivot(Targets[0], 1).Equals(ExpectedBase + GetStandoff(), PositionTolerance));
	UTEST_TRUE("With its authored standoff intact",
		(GetPivot(Targets[0], 1) - ExpectedBase).Equals(GetStandoff(), PositionTolerance));

	return true;
}

PV_FOLIAGE_PROJECTION_TEST(NameIdsAreRebasedOntoTheTargetsOwnPalette)
{
	using namespace PVFoliageProjectionTests;

	const TArray<FPVFoliageInfo> Palette = MakePalette();

	FPVLODData Source;
	TArray<FPVLODData> Targets;
	int32 SourcePaletteOffset = INDEX_NONE;
	TArray<FAttachment> Attachments;
	UTEST_TRUE("Source and target built", MakeDistributedSourceAndTargets(1, Palette, Source, Targets, SourcePaletteOffset, Attachments));

	constexpr int32 NumPreExistingRows = 3;
	TArray<FPVFoliageInfo> PreExistingPalette;
	PreExistingPalette.AddDefaulted(NumPreExistingRows);
	Targets[0].MakeFoliageFacade().AppendFoliageInfos(PreExistingPalette);

	const int32 ExpectedTargetPaletteOffset = SourcePaletteOffset + NumPreExistingRows;
	UTEST_NOT_EQUAL("The two palettes sit at different offsets", ExpectedTargetPaletteOffset, SourcePaletteOffset);

	const TArray<int32> SourceNameIDs = GetNameIDs(Source);
	UTEST_EQUAL("The source carries a name id per instance", SourceNameIDs.Num(), NumSourceInstances);

	const FReprojectionStats Stats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], Palette, /*InTargetLODIndex=*/1);
	UTEST_EQUAL("Everything was projected", GetNumProjected(Stats), NumSourceInstances);

	const TArray<int32> TargetNameIDs = GetNameIDs(Targets[0]);
	UTEST_EQUAL("One name id per projected instance", TargetNameIDs.Num(), NumSourceInstances);

	const PV::Facades::FFoliageFacade TargetFacade = Targets[0].MakeFoliageFacade();
	UTEST_EQUAL("The target's FoliageNames group holds both palettes",
		TargetFacade.NumFoliageNames(), ExpectedTargetPaletteOffset + Palette.Num());

	for (int32 InstanceIndex = 0; InstanceIndex < NumSourceInstances; ++InstanceIndex)
	{
		const FString What = FString::Printf(TEXT("Instance %d"), InstanceIndex);

		const int32 ExpectedNameID = SourceNameIDs[InstanceIndex] - SourcePaletteOffset + ExpectedTargetPaletteOffset;
		UTEST_EQUAL(What + TEXT(" name id is rebased onto the target's palette"), TargetNameIDs[InstanceIndex], ExpectedNameID);
		UTEST_EQUAL(What + TEXT(" resolves to the mesh it was distributed with"),
			TargetFacade.GetFoliageMeshPath(TargetNameIDs[InstanceIndex]),
			Palette[SourceNameIDs[InstanceIndex] - SourcePaletteOffset].Mesh.ToString());
	}

	return true;
}

PV_FOLIAGE_PROJECTION_TEST(AnInstanceAlreadyOnTheTargetIsNotProjectedTwice)
{
	using namespace PVFoliageProjectionTests;

	const TArray<FPVFoliageInfo> Palette = MakePalette();

	FPVLODData Source;
	TArray<FPVLODData> Targets;
	int32 SourcePaletteOffset = INDEX_NONE;
	TArray<FAttachment> Attachments;
	UTEST_TRUE("Source and target built", MakeDistributedSourceAndTargets(1, Palette, Source, Targets, SourcePaletteOffset, Attachments));

	const FReprojectionStats FirstStats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], Palette, /*InTargetLODIndex=*/1);
	UTEST_EQUAL("The first projection carried everything", GetNumProjected(FirstStats), NumSourceInstances);

	const TArray<int32> AfterFirst = GetInstanceIDs(Targets[0]);
	UTEST_EQUAL("And landed on the target", AfterFirst.Num(), NumSourceInstances);

	TArray<FVector3f> PivotsAfterFirst;
	PivotsAfterFirst.Reserve(AfterFirst.Num());
	for (int32 InstanceIndex = 0; InstanceIndex < AfterFirst.Num(); ++InstanceIndex)
	{
		PivotsAfterFirst.Add(GetPivot(Targets[0], InstanceIndex));
	}

	const FReprojectionStats SecondStats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], Palette, /*InTargetLODIndex=*/1);
	UTEST_EQUAL("The second projection appends nothing", GetNumProjected(SecondStats), 0);
	UTEST_TRUE("And leaves the instances it already placed exactly as they were", GetInstanceIDs(Targets[0]) == AfterFirst);
	UTEST_EQUAL("And takes no second copy of the palette",
		Targets[0].MakeFoliageFacade().NumFoliageNames(), SourcePaletteOffset + Palette.Num());

	for (int32 InstanceIndex = 0; InstanceIndex < PivotsAfterFirst.Num(); ++InstanceIndex)
	{
		UTEST_TRUE(FString::Printf(TEXT("Instance %d was not translated a second time"), InstanceIndex),
			GetPivot(Targets[0], InstanceIndex).Equals(PivotsAfterFirst[InstanceIndex], PositionTolerance));
	}

	return true;
}

PV_FOLIAGE_PROJECTION_TEST(AChainedDistributorAppendsOnlyItsOwnPalettesInstances)
{
	using namespace PVFoliageProjectionTests;

	FPVLODData Source;
	TArray<FPVLODData> Targets;
	FBranchArcTable SourceArcs;
	UTEST_TRUE("Source and target built", MakeSourceAndTargets(1, Source, Targets, SourceArcs));

	const TArray<FPVFoliageInfo> FirstPalette = MakePalette();
	const TArray<FAttachment> FirstRun = CollectAttachments(Source, SourceArcs, NumSourceInstances, FirstPalette.Num());
	UTEST_EQUAL("The first run's attachments resolved", FirstRun.Num(), NumSourceInstances);
	const int32 FirstPaletteOffset = SeedFoliage(Source, FirstPalette, FirstRun);

	const FReprojectionStats FirstStats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], FirstPalette, /*InTargetLODIndex=*/1);
	UTEST_EQUAL("The first palette's instances were carried", GetNumProjected(FirstStats), NumSourceInstances);

	const TArray<int32> AfterFirst = GetInstanceIDs(Targets[0]);
	UTEST_EQUAL("And landed on the target", AfterFirst.Num(), NumSourceInstances);

	TArray<FVector3f> PivotsAfterFirst;
	PivotsAfterFirst.Reserve(AfterFirst.Num());
	for (int32 InstanceIndex = 0; InstanceIndex < AfterFirst.Num(); ++InstanceIndex)
	{
		PivotsAfterFirst.Add(GetPivot(Targets[0], InstanceIndex));
	}

	const TArray<FPVFoliageInfo> SecondPalette = MakePalette();
	TArray<FAttachment> SecondRun = CollectAttachments(Source, SourceArcs, NumSourceInstances, SecondPalette.Num());
	UTEST_EQUAL("The second run's attachments resolved", SecondRun.Num(), NumSourceInstances);

	for (FAttachment& Attachment : SecondRun)
	{
		Attachment.InstanceID += NumSourceInstances * InstanceIDStride;
	}

	const int32 SecondPaletteOffset = SeedFoliage(Source, SecondPalette, SecondRun);
	UTEST_EQUAL("The second palette sits past the first", SecondPaletteOffset, FirstPaletteOffset + FirstPalette.Num());

	const FReprojectionStats SecondStats = FPVFoliage::ProjectFoliageToLOD(Source, Targets[0], SecondPalette, /*InTargetLODIndex=*/1);
	UTEST_EQUAL("The second palette's instances were carried too", GetNumProjected(SecondStats), NumSourceInstances);

	const TArray<int32> AfterSecond = GetInstanceIDs(Targets[0]);
	UTEST_EQUAL("The target carries both runs and neither of them twice", AfterSecond.Num(), 2 * NumSourceInstances);

	const PV::Facades::FFoliageFacade TargetFacade = Targets[0].MakeFoliageFacade();
	const TArray<int32> TargetNameIDs = GetNameIDs(Targets[0]);
	UTEST_EQUAL("With a name id apiece", TargetNameIDs.Num(), AfterSecond.Num());

	for (int32 InstanceIndex = 0; InstanceIndex < NumSourceInstances; ++InstanceIndex)
	{
		const FString What = FString::Printf(TEXT("Instance %d"), InstanceIndex);

		UTEST_EQUAL(What + TEXT(" of the first run keeps its place"), AfterSecond[InstanceIndex], AfterFirst[InstanceIndex]);
		UTEST_TRUE(What + TEXT(" of the first run was not translated a second time"),
			GetPivot(Targets[0], InstanceIndex).Equals(PivotsAfterFirst[InstanceIndex], PositionTolerance));

		UTEST_EQUAL(What + TEXT(" of the second run follows it exactly once"),
			AfterSecond[NumSourceInstances + InstanceIndex], SecondRun[InstanceIndex].InstanceID);
		UTEST_EQUAL(What + TEXT(" of the second run resolves to its own palette row"),
			TargetFacade.GetFoliageMeshPath(TargetNameIDs[NumSourceInstances + InstanceIndex]),
			SecondPalette[SecondRun[InstanceIndex].PaletteRow].Mesh.ToString());
	}

	return true;
}

PV_FOLIAGE_PROJECTION_TEST(ACoarserMeshedLODMovesThePivotsItReceives)
{
	using namespace PVFoliageProjectionTests;

	TArray<FPVLODData> Chain;
	UTEST_TRUE("Chain built", GenerateChain(MakeParams(),
		{MakeLODParams(0.0f, 0.0f), MakeLODParams(0.03f, 0.5f), MakeLODParams(0.05f, 1.0f)}, Chain));
	UTEST_EQUAL("One level of detail per entry", Chain.Num(), 3);

	for (int32 LODIndex = 0; LODIndex < Chain.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		UTEST_TRUE(What + TEXT(" was built"), Chain[LODIndex].IsValid());
		UTEST_TRUE(What + TEXT(" carries a meshed point mask"), Chain[LODIndex].HasMeshedPointsMask());
		UTEST_TRUE(What + TEXT(" carries the same points as the distributed one"),
			Chain[LODIndex].MeshedPoints.Num() == Chain[0].MeshedPoints.Num());

		if (LODIndex > 0)
		{
			UTEST_TRUE(What + TEXT(" meshes fewer of them than the distributed one"),
				Chain[LODIndex].MeshedPoints.CountSetBits() < Chain[0].MeshedPoints.CountSetBits());
		}
	}

	FBranchArcTable SourceArcs;
	FPVFoliage::BuildLODArcTable(Chain[0], SourceArcs);

	const TArray<FPVFoliageInfo> Palette = MakePalette();
	const TArray<FAttachment> Attachments = CollectAttachments(Chain[0], SourceArcs, NumSourceInstances, Palette.Num());
	UTEST_EQUAL("Every attachment resolved onto a meshed point", Attachments.Num(), NumSourceInstances);
	SeedFoliage(Chain[0], Palette, Attachments);

	for (int32 LODIndex = 1; LODIndex < Chain.Num(); ++LODIndex)
	{
		const FString What = FString::Printf(TEXT("LOD %d"), LODIndex);

		const FReprojectionStats Stats = FPVFoliage::ProjectFoliageToLOD(Chain[0], Chain[LODIndex], Palette, LODIndex, &SourceArcs);
		UTEST_EQUAL(What + TEXT(" received the whole distribution"), GetNumProjected(Stats), NumSourceInstances);
		UTEST_EQUAL(What + TEXT(" carries one instance per distributed instance"),
			GetInstanceIDs(Chain[LODIndex]).Num(), NumSourceInstances);

		int32 NumMoved = 0;
		for (int32 InstanceIndex = 0; InstanceIndex < NumSourceInstances; ++InstanceIndex)
		{
			NumMoved += GetPivot(Chain[LODIndex], InstanceIndex).Equals(GetPivot(Chain[0], InstanceIndex), PositionTolerance) ? 0 : 1;
		}
		UTEST_TRUE(What + TEXT(" moved some of the pivots it received"), NumMoved > 0);
	}

	return true;
}

#undef PV_FOLIAGE_PROJECTION_TEST

#endif // WITH_DEV_AUTOMATION_TESTS

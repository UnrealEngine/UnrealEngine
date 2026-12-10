// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Mass/EntityQuery.h"
#include "Mass/ExecutionContext.h"
#include "MassCharacterTraits.h"
#include "MassCommonFragments.h"
#include "MassLODCollector.h"
#include "MassLODCollectorProcessor.h"
#include "MassLODFragments.h"
#include "MassLODSubsystem.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"
#include "StructUtils/StructView.h"
#include "UObject/Class.h"

UE_DISABLE_OPTIMIZATION_SHIP

/**
 * Representation LOD of character entities near the edge of a client viewer's frustum, with the character trait's LOD settings
 * and with a frustum margin set on them as a project would.
 */
namespace UE::MassCharacters::Tests::VisLOD
{

// Past the not-visible Off distance of the trait and inside its visible Off distance.
constexpr double ViewerToEntityForward = 6000.0;

// Less than a character capsule radius, so part of the mesh is on screen.
constexpr double JustOutsideDistance = 35.0;

constexpr float EdgeMargin = 200.0f;
constexpr float EdgeMarginHysteresis = 100.0f;

/** Base for tests that run the client LOD collector and the character trait's LOD calculator over one entity. */
struct FVisLODTestBase : FCharacterTestBase
{
protected:
	static const UMassCharacterVisualizationTrait& GetTrait()
	{
		return *GetDefault<UMassCharacterVisualizationTrait>();
	}

	/** The trait's LOD parameters with a frustum margin and hysteresis set on them. */
	static FMassVisualizationLODParameters MakeEdgeMarginParams()
	{
		FMassVisualizationLODParameters LODParams = GetTrait().LODParams;
		LODParams.DistanceToFrustum = EdgeMargin;
		LODParams.DistanceToFrustumHysteresis = EdgeMarginHysteresis;
		return LODParams;
	}

	/** A viewer at the origin looking down +X, with the default FOV and aspect ratio. */
	static FViewerInfo MakeViewer()
	{
		FViewerInfo Viewer;
		Viewer.Handle.SetIndex(0);
		Viewer.Handle.SetSerialNumber(1);
		// Streaming source viewers count as local, which the client collector requires.
		Viewer.StreamingSourceName = TEXT("VisLODTestViewer");
		Viewer.Location = FVector::ZeroVector;
		Viewer.Rotation = FRotator::ZeroRotator;
		return Viewer;
	}

	/** A location ViewerToEntityForward ahead of MakeViewer's viewer and OutsideDistance past its right frustum plane. */
	static FVector MakeLocationOutsideRightEdge(const FViewerInfo& Viewer, const double OutsideDistance)
	{
		const double HalfFOVRadians = FMath::DegreesToRadians(Viewer.FOV * 0.5);
		const double EdgeRight = ViewerToEntityForward * FMath::Tan(HalfFOVRadians);
		return FVector(ViewerToEntityForward, EdgeRight + OutsideDistance / FMath::Cos(HalfFOVRadians), 0.0);
	}

	/** An entity with the LOD fragments and the LOD shared fragments the character trait adds for LODParams. */
	FMassEntityHandle CreateCharacterLODEntity(const FVector& Location, const FMassVisualizationLODParameters& LODParams)
	{
		FMassArchetypeSharedFragmentValues SharedFragments;
		SharedFragments.Add(EntityManager->GetOrCreateConstSharedFragment(LODParams));
		SharedFragments.Add(EntityManager->GetOrCreateSharedFragment<FMassVisualizationLODSharedFragment>(FConstStructView::Make(LODParams), LODParams));

		FTransformFragment TransformFragment;
		TransformFragment.SetTransform(FTransform(Location));
		const FInstancedStruct InitialFragments[] =
		{
			FInstancedStruct::Make(TransformFragment),
			FInstancedStruct::Make(FMassViewerInfoFragment()),
			FInstancedStruct::Make(FMassRepresentationLODFragment())
		};
		return CreateEntity({}, InitialFragments, SharedFragments);
	}

	/** One frame of what the client LOD collector and visualization LOD processors do, seen by Viewer. */
	void RunLODFrame(const FViewerInfo& Viewer)
	{
		const FViewerInfo Viewers[] = { Viewer };
		TMassLODCollector<FMassGenericCollectorLogic> Collector;
		Collector.PrepareExecution(Viewers);
		EntityManager->ForEachSharedFragment<FMassVisualizationLODSharedFragment>([&Viewers](FMassVisualizationLODSharedFragment& LODSharedFragment)
		{
			LODSharedFragment.LODCalculator.PrepareExecution(Viewers);
		});

		FMassEntityQuery Query(EntityManager);
		Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
		Query.AddRequirement<FMassViewerInfoFragment>(EMassFragmentAccess::ReadWrite);
		Query.AddRequirement<FMassRepresentationLODFragment>(EMassFragmentAccess::ReadWrite);
		Query.AddSharedRequirement<FMassVisualizationLODSharedFragment>(EMassFragmentAccess::ReadWrite);

		FMassExecutionContext Context(*EntityManager);
		Query.ForEachEntityChunk(Context, [&Collector](FMassExecutionContext& ChunkContext)
		{
			Collector.CollectLODInfo<FTransformFragment, FMassViewerInfoFragment, /*bCollectLocalViewers=*/true, /*bCollectDistanceToFrustum=*/true>(
				ChunkContext, ChunkContext.GetFragmentView<FTransformFragment>(), ChunkContext.GetMutableFragmentView<FMassViewerInfoFragment>());
			FMassVisualizationLODSharedFragment& LODSharedFragment = ChunkContext.GetMutableSharedFragment<FMassVisualizationLODSharedFragment>();
			LODSharedFragment.LODCalculator.CalculateLOD(ChunkContext
				, ChunkContext.GetFragmentView<FMassViewerInfoFragment>(), ChunkContext.GetMutableFragmentView<FMassRepresentationLODFragment>());
		});
	}

	/** The representation the trait's parameters map Entity's current LOD to. None when the entity has no LOD fragment. */
	EMassRepresentationType GetRepresentation(const FMassEntityHandle Entity) const
	{
		const FMassRepresentationLODFragment* const LODFragment = GetFragment<FMassRepresentationLODFragment>(Entity);
		if (LODFragment == nullptr || LODFragment->LOD >= EMassLOD::Max)
		{
			return EMassRepresentationType::None;
		}
		return GetTrait().Params.LODRepresentation[LODFragment->LOD];
	}
};


struct FVisLODDefaultHasNoFrustumMarginTest : FVisLODTestBase
{
	virtual bool InstantTest() override
	{
		const FMassVisualizationLODParameters& LODParams = GetTrait().LODParams;
		AITEST_EQUAL("The trait is expected to default to no frustum margin", LODParams.DistanceToFrustum, 0.0f);
		AITEST_EQUAL("The trait is expected to default to no frustum margin hysteresis", LODParams.DistanceToFrustumHysteresis, 0.0f);

		const FViewerInfo Viewer = MakeViewer();
		const FMassEntityHandle Entity = CreateCharacterLODEntity(MakeLocationOutsideRightEdge(Viewer, JustOutsideDistance), LODParams);
		RunLODFrame(Viewer);

		const FMassRepresentationLODFragment* const LODFragment = GetFragment<FMassRepresentationLODFragment>(Entity);
		AITEST_NOT_NULL("Setup: the entity is expected to have a representation LOD", LODFragment);
		AITEST_TRUE("Without a margin, an entity whose origin is just outside the frustum is expected to be culled"
			, LODFragment->Visibility == EMassVisibility::CulledByFrustum);
		AITEST_TRUE("Without a margin, an entity whose origin is just outside the frustum is expected to use the Off LOD"
			, LODFragment->LOD == EMassLOD::Off);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisLODDefaultHasNoFrustumMarginTest
	, "System.Mass.Characters.VisLOD.DefaultHasNoFrustumMargin", WorldTestFlags);


struct FVisLODOriginJustOutsideFrustumEdgeStaysVisibleTest : FVisLODTestBase
{
	virtual bool InstantTest() override
	{
		const FViewerInfo Viewer = MakeViewer();
		const FMassEntityHandle Entity = CreateCharacterLODEntity(MakeLocationOutsideRightEdge(Viewer, JustOutsideDistance), MakeEdgeMarginParams());

		RunLODFrame(Viewer);

		const FMassViewerInfoFragment* const ViewerInfo = GetFragment<FMassViewerInfoFragment>(Entity);
		AITEST_NOT_NULL("Setup: the entity is expected to have viewer info", ViewerInfo);
		AITEST_TRUE("Setup: the entity origin is expected to be just outside the frustum"
			, FMath::IsNearlyEqual(ViewerInfo->ClosestDistanceToFrustum, static_cast<float>(JustOutsideDistance), 1.0f));
		const FMassRepresentationLODFragment* const LODFragment = GetFragment<FMassRepresentationLODFragment>(Entity);
		AITEST_NOT_NULL("Setup: the entity is expected to have a representation LOD", LODFragment);
		GetTestRunner().AddInfo(FString::Printf(TEXT("Distance to frustum %.1f, LOD %ls, representation %ls")
			, ViewerInfo->ClosestDistanceToFrustum, *UEnum::GetValueAsString(LODFragment->LOD.GetValue())
			, *UEnum::GetValueAsString(GetRepresentation(Entity))));
		AITEST_TRUE("An entity whose origin is just outside the frustum is expected to count as seen"
			, LODFragment->Visibility == EMassVisibility::CanBeSeen);
		AITEST_TRUE("An entity whose origin is just outside the frustum is expected to keep a visible LOD", LODFragment->LOD != EMassLOD::Off);
		AITEST_TRUE("An entity whose origin is just outside the frustum is expected to keep its skinned mesh instance"
			, GetRepresentation(Entity) == EMassRepresentationType::SkinnedMeshInstance);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisLODOriginJustOutsideFrustumEdgeStaysVisibleTest
	, "System.Mass.Characters.VisLOD.OriginJustOutsideFrustumEdgeStaysVisible", WorldTestFlags);


struct FVisLODOriginFarOutsideFrustumGoesOffTest : FVisLODTestBase
{
	virtual bool InstantTest() override
	{
		const FMassVisualizationLODParameters LODParams = MakeEdgeMarginParams();
		const double OutsideDistance = LODParams.DistanceToFrustum + LODParams.DistanceToFrustumHysteresis + 1000.0;
		const FViewerInfo Viewer = MakeViewer();
		const FMassEntityHandle Entity = CreateCharacterLODEntity(MakeLocationOutsideRightEdge(Viewer, OutsideDistance), LODParams);

		RunLODFrame(Viewer);

		const FMassRepresentationLODFragment* const LODFragment = GetFragment<FMassRepresentationLODFragment>(Entity);
		AITEST_NOT_NULL("Setup: the entity is expected to have a representation LOD", LODFragment);
		AITEST_TRUE("An entity well outside the frustum is expected to be culled by the frustum"
			, LODFragment->Visibility == EMassVisibility::CulledByFrustum);
		AITEST_TRUE("An entity well outside the frustum is expected to use the Off LOD", LODFragment->LOD == EMassLOD::Off);
		AITEST_TRUE("An entity well outside the frustum is expected to have no representation"
			, GetRepresentation(Entity) == EMassRepresentationType::None);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisLODOriginFarOutsideFrustumGoesOffTest
	, "System.Mass.Characters.VisLOD.OriginFarOutsideFrustumGoesOff", WorldTestFlags);


struct FVisLODSeenEntityKeepsVisibilityPastEntryMarginTest : FVisLODTestBase
{
	virtual bool InstantTest() override
	{
		const FMassVisualizationLODParameters LODParams = MakeEdgeMarginParams();
		const double InsideDistance = 100.0;
		const FViewerInfo Viewer = MakeViewer();
		const FMassEntityHandle Entity = CreateCharacterLODEntity(MakeLocationOutsideRightEdge(Viewer, -InsideDistance), LODParams);
		RunLODFrame(Viewer);
		const FMassRepresentationLODFragment* const LODFragment = GetFragment<FMassRepresentationLODFragment>(Entity);
		AITEST_NOT_NULL("Setup: the entity is expected to have a representation LOD", LODFragment);
		AITEST_TRUE("Setup: an entity inside the frustum is expected to be seen", LODFragment->Visibility == EMassVisibility::CanBeSeen);

		FTransformFragment* const TransformFragment = GetFragment<FTransformFragment>(Entity);
		AITEST_NOT_NULL("Setup: the entity is expected to have a transform", TransformFragment);
		const double OutsideDistance = LODParams.DistanceToFrustum + 0.5 * LODParams.DistanceToFrustumHysteresis;
		TransformFragment->SetTransform(FTransform(MakeLocationOutsideRightEdge(Viewer, OutsideDistance)));
		RunLODFrame(Viewer);

		AITEST_TRUE("A seen entity inside the hysteresis band is expected to stay seen", LODFragment->Visibility == EMassVisibility::CanBeSeen);
		AITEST_TRUE("A seen entity inside the hysteresis band is expected to keep its skinned mesh instance"
			, GetRepresentation(Entity) == EMassRepresentationType::SkinnedMeshInstance);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisLODSeenEntityKeepsVisibilityPastEntryMarginTest
	, "System.Mass.Characters.VisLOD.SeenEntityKeepsVisibilityPastEntryMargin", WorldTestFlags);

} // namespace UE::MassCharacters::Tests::VisLOD

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

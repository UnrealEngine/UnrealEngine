// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Shadows/LightPrimitivePairSceneExtension.h"
#include "Shadows/Tests/ShadowCasterReference.h"
#include "Shadows/Tests/ShadowCasterTestWorld.h"

/**
 * The scene's light-primitive pairs (local and directional lights) against the brute-force reference of the rule, through random scene
 * edits: pair sets and flags, unbuilt counters, mobile local light counts, the cached shadow invalidation, the per-light pair sets,
 * and primitive -> lights.
 */
namespace UE::Shadow::CasterPairTests
{

using UE::Shadow::CasterTestWorld::ELightKind;
using UE::Shadow::CasterTestWorld::FLegacyFlushProbe;
using UE::Shadow::CasterTestWorld::FLightDesc;
using UE::Shadow::CasterTestWorld::FPrimitiveDesc;
using UE::Shadow::CasterTestWorld::FSceneLayout;
using UE::Shadow::CasterTestWorld::FTestWorld;
using UE::Shadow::CasterTestWorld::RunOnRenderThread;
using UE::Shadow::CasterReference::DescribeDecision;
using UE::Shadow::CasterReference::DescribePairDifference;
using UE::Shadow::CasterReference::ExpectFlush;
using UE::Shadow::CasterReference::FPairMap;
using UE::Shadow::CasterReference::GetFlushingPrimitives;
using UE::Shadow::CasterReference::GetReferencePairs;
using UE::Shadow::CasterReference::LightParticipates;

/** A moved local light keeps the pairs it still reaches with their flags, so its pairs are a superset of the rule's. */
static constexpr bool bExactPairsAfterLightMove = false;

static const UE::Shadow::FLightPrimitivePairSceneExtension& GetLightPrimitivePairs(const FScene& Scene)
{
	return Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>();
}

/** The light's stored pairs. */
static FPairMap GetScenePairs(const FScene& Scene, const FLightSceneInfo& Light)
{
	FPairMap Pairs;
	for (const UE::Shadow::FLightPrimitivePair& Pair : GetLightPrimitivePairs(Scene).GetPairs(Light.Id, UE::Shadow::EPairSet::All))
	{
		Pairs.Add(Pair.Primitive.GetIndex(), Pair.Decision);
	}

	return Pairs;
}

static FPairMap ToPairMap(TConstArrayView<UE::Shadow::FLightPrimitivePair> Pairs)
{
	FPairMap Map;
	Map.Reserve(Pairs.Num());
	for (const UE::Shadow::FLightPrimitivePair& Pair : Pairs)
	{
		Map.Add(Pair.Primitive.GetIndex(), Pair.Decision);
	}

	return Map;
}

/** The light's static, movable and per-object shadow caster sets, against its pairs. */
static FString CheckPairSets(const FScene& Scene, const FLightSceneInfo& Light, const FPairMap& ScenePairs, int64& InOutNumListed)
{
	const UE::Shadow::FLightPrimitivePairSceneExtension& LightPrimitivePairs = GetLightPrimitivePairs(Scene);
	FPairMap ExpectedStatic;
	FPairMap ExpectedMovable;
	FPairMap ExpectedObjectShadow;
	// Per-object shadow casters, by the candidate rule without its per-frame light terms.
	const bool bLightHasStaticShadowing = Light.Proxy->HasStaticShadowing();
	for (const TPair<int32, FPairDecision>& Pair : ScenePairs)
	{
		const FPairDecision& Decision = Pair.Value;
		if (!Decision.CastsShadow())
		{
			continue;
		}

		const FPrimitiveSceneProxy& Proxy = *Scene.GetPrimitiveSceneInfo(SceneData::FPrimitiveId(Pair.Key))->Proxy;
		FPairMap& ExpectedMobility = Proxy.IsMeshShapeOftenMoving() ? ExpectedMovable : ExpectedStatic;
		ExpectedMobility.Add(Pair.Key, Decision);

		const bool bOutsideStaticShadowing = bLightHasStaticShadowing && (!Proxy.HasStaticLighting() || Decision.Casting != EPairCasting::DynamicWithPrecomputedShadow);
		if (bOutsideStaticShadowing || Decision.ObjectShadows != EPairObjectShadows::None)
		{
			ExpectedObjectShadow.Add(Pair.Key, Pair.Value);
		}
	}

	struct FSetCase
	{
		UE::Shadow::EPairSet Set;
		const FPairMap* Expected;
		const TCHAR* Name;
	};
	const FSetCase Cases[] = {
		{ UE::Shadow::EPairSet::StaticCasters, &ExpectedStatic, TEXT("static casters") },
		{ UE::Shadow::EPairSet::MovableCasters, &ExpectedMovable, TEXT("movable casters") },
		{ UE::Shadow::EPairSet::ObjectShadowCasters, &ExpectedObjectShadow, TEXT("per-object shadow casters") },
	};

	for (const FSetCase& Case : Cases)
	{
		const TConstArrayView<UE::Shadow::FLightPrimitivePair> Pairs = LightPrimitivePairs.GetPairs(Light.Id, Case.Set);
		InOutNumListed += Pairs.Num();
		const FString Difference = DescribePairDifference(ToPairMap(Pairs), *Case.Expected);
		if (!Difference.IsEmpty())
		{
			return FString::Printf(TEXT("%s [%s]"), Case.Name, *Difference);
		}
	}

	return FString();
}

/** Per light of one round: the reference pairs and which of them flush, for the flush model of the next round. */
struct FLightSnapshot
{
	FPairMap Pairs;
	TSet<int32> FlushingPrimitives;
	bool bArmed = false;
};

class FHarness
{
public:
	explicit FHarness(int32 Seed)
		: Layout(Seed, FBox(FVector(-8000.0, -8000.0, 0.0), FVector(8000.0, 8000.0, 2000.0)), 8, 2000.0)
	{
	}

	FPrimitiveDesc MakePrimitive()
	{
		FPrimitiveDesc Desc = Layout.MakePrimitive(0.4f, 0.2f);
		FRandomStream& Random = Layout.Random;
		Desc.bCastCinematicShadow = Random.FRand() < 0.15f;
		Desc.bSelfShadowOnly = Random.FRand() < 0.05f;
		Desc.bCastInsetShadow = Random.FRand() < 0.1f;
		Desc.bCastVolumetricTranslucentShadow = Random.FRand() < 0.1f;
		const float ChannelPick = Random.FRand();
		if (ChannelPick < 0.75f)
		{
			Desc.LightingChannels = 1;
		}
		else if (ChannelPick < 0.85f)
		{
			Desc.LightingChannels = 2;
		}
		else if (ChannelPick < 0.95f)
		{
			Desc.LightingChannels = 5;
		}
		else
		{
			Desc.LightingChannels = 0;
		}

		return Desc;
	}

	FLightDesc MakeLight()
	{
		FLightDesc Desc = Layout.MakeLight(300.0f, 2500.0f, 0.35f);
		FRandomStream& Random = Layout.Random;

		// Large radii cover many cells of the light grid, up to more than the grid bins per light.
		if (Random.FRand() < 0.1f)
		{
			Desc.Radius = float(Random.FRandRange(4000.0, 20000.0));
		}

		if (Desc.Kind == ELightKind::Point && Random.FRand() < 0.25f)
		{
			Desc.Kind = ELightKind::Rect;
			Desc.Rotation = FRotator(Random.FRandRange(-90.0, 0.0), Random.FRandRange(0.0, 360.0), 0.0);
		}

		Desc.bCinematicOnly = Random.FRand() < 0.1f;
		Desc.bCastShadows = Random.FRand() >= 0.15f;
		const float ChannelPick = Random.FRand();
		if (ChannelPick < 0.8f)
		{
			Desc.LightingChannels = 1;
		}
		else if (ChannelPick < 0.9f)
		{
			Desc.LightingChannels = 2;
		}
		else
		{
			Desc.LightingChannels = 3;
		}

		const float MobilityPick = Random.FRand();
		if (MobilityPick < 0.1f)
		{
			Desc.Mobility = EComponentMobility::Stationary;
		}
		else if (MobilityPick < 0.15f)
		{
			Desc.Mobility = EComponentMobility::Static;
		}
		else
		{
			Desc.Mobility = EComponentMobility::Movable;
		}

		return Desc;
	}

	FString Populate(int32 NumPrimitives, int32 NumLights)
	{
		FString Error = World.Initialize();
		if (!Error.IsEmpty())
		{
			return Error;
		}
		// Primitive 0 is the flush probe sentinel: static, never edited, far from every light.
		FPrimitiveDesc Sentinel;
		Sentinel.Center = FVector(0.0, 0.0, -100000.0);
		World.AddPrimitive(Sentinel);
		for (int32 Index = 0; Index < NumPrimitives; ++Index)
		{
			World.AddPrimitive(MakePrimitive());
		}

		// A light beyond the root bounds of the scene's octrees: three casters in range, one it reaches after its first move and one only after its second.
		for (const FVector& Offset : { FVector(0.0, -300.0, 0.0), FVector(400.0, -300.0, 0.0), FVector(800.0, -300.0, 0.0), FVector(3000.0, 0.0, 0.0), FVector(6500.0, 0.0, 0.0) })
		{
			FPrimitiveDesc FarPrimitive;
			FarPrimitive.Center = FarCenter + Offset;
			FarCasters.Add(World.AddPrimitive(FarPrimitive));
		}

		FLightDesc FarLight;
		FarLight.Center = FarCenter;
		FarLight.Radius = 2000.0f;
		FarLightIndex = World.AddLight(FarLight);

		for (int32 Index = 0; Index < NumLights; ++Index)
		{
			World.AddLight(MakeLight());
		}

		World.AddDirectionalLight(EComponentMobility::Stationary);
		World.AddDirectionalLight(EComponentMobility::Movable);
		const bool bCastShadows = true;
		const uint8 SecondChannel = 2;
		World.AddDirectionalLight(EComponentMobility::Movable, bCastShadows, SecondChannel);
		bLightMoved.Init(false, World.Lights.Num());
		World.UpdateScene();

		RunOnRenderThread([this, &Error]()
		{
			const FPrimitiveSceneInfo* FirstPrimitive = World.GetSceneInfo(0);
			if (!FirstPrimitive)
			{
				Error = TEXT("Primitives were not added to the scene.");
				return;
			}

			Probe = MakeUnique<FLegacyFlushProbe>(*World.Scene, FirstPrimitive->GetSceneDataId().GetIndex());
		});
		return Error;
	}

	/** Moves the light beyond the octree roots to FarCenter + Offset; one scene update. */
	void MoveFarLight(const FVector& Offset)
	{
		TouchedPrimitives.Reset();
		bLightMovedThisRound.Init(false, World.Lights.Num());
		World.MoveLight(FarLightIndex, FarCenter + Offset);
		bLightMoved[FarLightIndex] = true;
		bLightMovedThisRound[FarLightIndex] = true;
		World.UpdateScene();
	}

	/** One batch of random edits through the world: removals and re-adds (moves), adds, light removals, adds and moves; one scene update. */
	void ApplyRandomEdits(bool bMoveLights)
	{
		FRandomStream& Random = Layout.Random;
		TouchedPrimitives.Reset();
		bLightMovedThisRound.Init(false, World.Lights.Num());
		TArray<int32> Touched;
		for (int32 Index = 1; Index < World.Primitives.Num(); ++Index)
		{
			const float Pick = Random.FRand();
			if (World.Primitives[Index].IsValid() && (Pick < 0.03f || (Pick < 0.12f && World.Primitives[Index]->Mobility == EComponentMobility::Movable)))
			{
				Touched.Add(Index);
			}
		}

		// Persistent indices before the edit (a removal frees them).
		RunOnRenderThread([this, &Touched]()
		{
			for (const int32 Index : Touched)
			{
				TouchedPrimitives.Add(World.GetSceneInfo(Index)->GetSceneDataId().GetIndex());
			}
		});

		for (const int32 Index : Touched)
		{
			const bool bMovable = World.Primitives[Index]->Mobility == EComponentMobility::Movable;
			const float Pick = Random.FRand();
			if (bMovable && Pick < 0.7f)
			{
				World.MovePrimitive(Index, Layout.Wander(World.Primitives[Index]->GetComponentLocation(), 800.0));
			}
			else if (!bMovable && Pick < 0.5f)
			{
				World.MovePrimitiveKeepingProxy(Index, Layout.Wander(World.Primitives[Index]->GetComponentLocation(), 200.0));
			}
			else
			{
				World.RemovePrimitive(Index);
			}
		}

		TArray<int32> Added;
		const int32 NumAdded = Random.RandHelper(6);
		Added.Reserve(NumAdded);
		for (int32 Count = 0; Count < NumAdded; ++Count)
		{
			Added.Add(World.AddPrimitive(MakePrimitive()));
		}

		for (int32 Index = 0; Index < World.Lights.Num(); ++Index)
		{
			if (Index != FarLightIndex && World.Lights[Index].IsValid() && Random.FRand() < 0.03f)
			{
				World.RemoveLight(Index);
			}
		}

		if (Random.FRand() < 0.5f)
		{
			World.AddLight(MakeLight());
			bLightMoved.Add(false);
			bLightMovedThisRound.Add(false);
		}

		if (bMoveLights)
		{
			for (int32 Index = 0; Index < World.Lights.Num(); ++Index)
			{
				if (Index != FarLightIndex && World.Lights[Index].IsValid() && Index % 4 == 0 && World.Lights[Index]->Mobility == EComponentMobility::Movable)
				{
					const FRotator Rotation = World.Lights[Index]->GetComponentRotation() + FRotator(0.0, Random.FRandRange(-25.0, 25.0), 0.0);
					World.MoveLight(Index, Layout.Wander(World.Lights[Index]->GetComponentLocation(), 500.0), Rotation);
					bLightMoved[Index] = true;
					bLightMovedThisRound[Index] = true;
				}
			}
		}

		World.UpdateScene();

		RunOnRenderThread([this, &Added]()
		{
			for (const int32 Index : Added)
			{
				if (const FPrimitiveSceneInfo* SceneInfo = World.GetSceneInfo(Index))
				{
					TouchedPrimitives.Add(SceneInfo->GetSceneDataId().GetIndex());
				}
			}
		});
	}

	FTestWorld World;
	FSceneLayout Layout;
	TUniquePtr<FLegacyFlushProbe> Probe;
	TArray<bool> bLightMoved;
	TArray<bool> bLightMovedThisRound;
	TSet<int32> TouchedPrimitives;
	/** By light: local lights by index, directional lights by index + DirectionalKeyBase. */
	TMap<int32, FLightSnapshot> Snapshots;
	const FVector FarCenter{ 2.0e6, 0.0, 500.0 };
	int32 FarLightIndex = INDEX_NONE;
	const int32 NumFarCastersInRange = 3;
	TArray<int32, TInlineAllocator<4>> FarCasters;
};

static constexpr int32 DirectionalKeyBase = 1000000;

static FLightSceneInfo* GetSnapshotLight(FHarness& Harness, int32 SnapshotKey)
{
	return SnapshotKey < DirectionalKeyBase ? Harness.World.GetLightSceneInfo(SnapshotKey) : Harness.World.GetDirectionalLightSceneInfo(SnapshotKey - DirectionalKeyBase);
}

struct FChecks
{
	int64 NumPairs = 0;
	int64 NumExactChecks = 0;
	int64 NumMovedLightChecks = 0;
	int64 NumFlushChecks = 0;
	int64 NumFlushes = 0;
	int64 NumMobileChecks = 0;
	int64 NumUnbuiltPairs = 0;
	int64 NumListedPairs = 0;
	int64 NumPrimitiveChecks = 0;
	int64 NumAudits = 0;
	TArray<FString> Errors;

	void Error(FString&& Message)
	{
		if (Errors.Num() < 40)
		{
			Errors.Add(MoveTemp(Message));
		}
	}
};

/** Compares the scene against the reference and the flush model, then snapshots and re-arms for the next round. */
static void Verify(FHarness& Harness, FChecks& Checks, const TCHAR* Context)
{
	FTestWorld& World = Harness.World;
	FScene& Scene = *World.Scene;

	TArray<const FPrimitiveSceneInfo*> Primitives;
	for (const SceneData::FPrimitiveId Id : Scene.PrimitiveData.GetIdView())
	{
		Primitives.Add(Scene.GetPrimitiveSceneInfo(Id));
	}

	TMap<int32, int32> ExpectedMobileCounts;
	TMap<int32, TSet<int32>> InteractingLightsPerPrimitive;
	int32 SceneUnbuilt = 0;
	auto VerifyLight = [&](FLightSceneInfo& Light, int32 SnapshotKey, bool bMoved, bool bMovedThisRound)
	{
		const FPairMap ScenePairs = GetScenePairs(Scene, Light);
		const FPairMap Reference = GetReferencePairs(Scene, Light, Primitives);
		const bool bParticipates = LightParticipates(Scene, Light);
		const FString LightName = Light.Proxy->GetOwnerNameOrLabel();
		const uint8 LightType = Light.Proxy->GetLightType();
		Checks.NumPairs += ScenePairs.Num();
		for (const TPair<int32, FPairDecision>& Pair : ScenePairs)
		{
			InteractingLightsPerPrimitive.FindOrAdd(Pair.Key).Add(Light.Id.GetIndex());
		}

		if (!bMoved || bExactPairsAfterLightMove)
		{
			++Checks.NumExactChecks;
			const FString Difference = DescribePairDifference(ScenePairs, Reference);
			if (!Difference.IsEmpty())
			{
				Checks.Error(FString::Printf(TEXT("%s: light %s (type %d, participates %d, moved %d): %s"), Context, *LightName, int32(LightType), bParticipates, bMoved, *Difference));
			}
		}
		else if (bParticipates)
		{
			// Without exact pairs after a move, a moved light may keep pairs that left its range; it never lacks one. A kept pair of an
			// untouched primitive keeps its decision; a new pair has the reference decision.
			++Checks.NumMovedLightChecks;
			const FLightSnapshot* Previous = Harness.Snapshots.Find(SnapshotKey);
			for (const TPair<int32, FPairDecision>& Pair : Reference)
			{
				const FPairDecision* SceneDecision = ScenePairs.Find(Pair.Key);
				if (!SceneDecision)
				{
					Checks.Error(FString::Printf(TEXT("%s: moved light %s lacks the pair with primitive %d"), Context, *LightName, Pair.Key));
					break;
				}

				const FPairDecision* PreviousDecision = Previous ? Previous->Pairs.Find(Pair.Key) : nullptr;
				const bool bKept = PreviousDecision && !Harness.TouchedPrimitives.Contains(Pair.Key);
				const FPairDecision& ExpectedDecision = bKept ? *PreviousDecision : Pair.Value;
				if (!(*SceneDecision == ExpectedDecision))
				{
					Checks.Error(FString::Printf(TEXT("%s: moved light %s pair with primitive %d (kept %d) has decision %s, expected %s"), Context, *LightName, Pair.Key, bKept,
						*DescribeDecision(*SceneDecision), *DescribeDecision(ExpectedDecision)));
					break;
				}
			}

			for (const TPair<int32, FPairDecision>& Pair : ScenePairs)
			{
				if (Reference.Contains(Pair.Key))
				{
					continue;
				}

				const FPairDecision* PreviousDecision = Previous ? Previous->Pairs.Find(Pair.Key) : nullptr;
				if (!PreviousDecision)
				{
					Checks.Error(FString::Printf(TEXT("%s: moved light %s made a pair with primitive %d outside its range"), Context, *LightName, Pair.Key));
					break;
				}

				const bool bLocalLight = LightType != LightType_Directional;
				const FCompactBoxSphereBounds PrimitiveBounds(Scene.GetPrimitiveSceneInfo(SceneData::FPrimitiveId(Pair.Key))->Proxy->GetBounds());
				if (bLocalLight && !UE::Shadow::IntersectLightSphere(Light.Proxy->GetBoundingSphere(), PrimitiveBounds))
				{
					Checks.Error(FString::Printf(TEXT("%s: moved light %s kept the pair with primitive %d it no longer reaches"), Context, *LightName, Pair.Key));
					break;
				}

				if (!Harness.TouchedPrimitives.Contains(Pair.Key) && !(Pair.Value == *PreviousDecision))
				{
					Checks.Error(FString::Printf(TEXT("%s: moved light %s kept the pair with primitive %d but its decision changed from %s to %s"), Context, *LightName, Pair.Key,
						*DescribeDecision(*PreviousDecision), *DescribeDecision(Pair.Value)));
					break;
				}
			}
		}
		else if (!ScenePairs.IsEmpty())
		{
			Checks.Error(FString::Printf(TEXT("%s: moved light %s does not participate but has %d pairs"), Context, *LightName, ScenePairs.Num()));
		}

		int32 NumUnbuilt = 0;
		for (const TPair<int32, FPairDecision>& Pair : ScenePairs)
		{
			NumUnbuilt += EnumHasAnyFlags(Pair.Value.Status, EPairStatus::UnbuiltShadow) ? 1 : 0;
		}

		Checks.NumUnbuiltPairs += NumUnbuilt;
		SceneUnbuilt += NumUnbuilt;
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		if (Light.NumUnbuiltInteractions != NumUnbuilt)
		{
			Checks.Error(FString::Printf(TEXT("%s: light %s counts %d unbuilt interactions, its pairs %d"), Context, *LightName, Light.NumUnbuiltInteractions, NumUnbuilt));
		}
#endif

		// The count follows the scene's pairs (checked against the reference above).
		for (const TPair<int32, FPairDecision>& Pair : ScenePairs)
		{
			ExpectedMobileCounts.FindOrAdd(Pair.Key) += EnumHasAnyFlags(Pair.Value.Status, EPairStatus::MobileDynamicLocalLight) ? 1 : 0;
		}

		// A still, armed light's cached shadow is invalidated exactly when the flush model says so. A light moved this round is not modelled.
		FLightSnapshot& Snapshot = Harness.Snapshots.FindOrAdd(SnapshotKey);
		if (Snapshot.bArmed && !bMovedThisRound)
		{
			const bool bExpectFlush = ExpectFlush(Scene, Snapshot.Pairs, Snapshot.FlushingPrimitives, ScenePairs, Harness.TouchedPrimitives);
			const bool bFlushed = Harness.Probe->WasFlushed(Light.Id);
			++Checks.NumFlushChecks;
			Checks.NumFlushes += bFlushed ? 1 : 0;
			if (bFlushed != bExpectFlush)
			{
				Checks.Error(FString::Printf(TEXT("%s: light %s flushed %d, model expects %d"), Context, *LightName, bFlushed, bExpectFlush));
			}
		}

		const FString SetDifference = CheckPairSets(Scene, Light, ScenePairs, Checks.NumListedPairs);
		if (!SetDifference.IsEmpty())
		{
			Checks.Error(FString::Printf(TEXT("%s: light %s %s"), Context, *LightName, *SetDifference));
		}

		Snapshot.Pairs = ScenePairs;
		Snapshot.FlushingPrimitives = GetFlushingPrimitives(Scene, ScenePairs);
		Snapshot.bArmed = bParticipates;
		if (bParticipates)
		{
			Harness.Probe->Arm(Light.Id);
		}
	};

	for (int32 Index = 0; Index < World.Lights.Num(); ++Index)
	{
		if (FLightSceneInfo* Light = World.GetLightSceneInfo(Index))
		{
			VerifyLight(*Light, Index, Harness.bLightMoved[Index], Harness.bLightMovedThisRound.IsValidIndex(Index) && Harness.bLightMovedThisRound[Index]);
		}
		else
		{
			Harness.Snapshots.Remove(Index);
		}
	}

	for (int32 Index = 0; Index < World.DirectionalLights.Num(); ++Index)
	{
		if (FLightSceneInfo* Light = World.GetDirectionalLightSceneInfo(Index))
		{
			// Directional lights of the harness never move.
			const bool bMoved = false;
			VerifyLight(*Light, DirectionalKeyBase + Index, bMoved, bMoved);
		}
	}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (Scene.NumUncachedStaticLightingInteractions != SceneUnbuilt)
	{
		Checks.Error(FString::Printf(TEXT("%s: scene counts %d unbuilt interactions, the lights' pairs %d"), Context, Scene.NumUncachedStaticLightingInteractions, SceneUnbuilt));
	}

	// The development audit (r.Shadow.LightPrimitivePairs.Audit) agrees with the reference on every round: no false positives under random edits.
	const UE::Shadow::FLightPrimitivePairSceneExtension::FAuditResult Audit = GetLightPrimitivePairs(Scene).Audit();
	++Checks.NumAudits;
	if (Audit.HasErrors())
	{
		Checks.Error(FString::Printf(TEXT("%s: audit reports %d structure, %d counter errors, %d missing pairs; first: %s"), Context, Audit.NumStructureErrors,
			Audit.NumCounterErrors, Audit.NumMissingPairs, *Audit.FirstError));
	}
#endif

	// Primitive -> lights equals the stored pairs, which match the reference above.
	TSet<int32> FromPairs;
	for (const FPrimitiveSceneInfo* Primitive : Primitives)
	{
		FromPairs.Reset();
		GetLightPrimitivePairs(Scene).ForEachInteractingLight(*Primitive, [&FromPairs](const FLightSceneInfo& Light)
		{
			FromPairs.Add(Light.Id.GetIndex());
		});
		const TSet<int32>* Expected = InteractingLightsPerPrimitive.Find(Primitive->GetSceneDataId().GetIndex());
		const bool bEqual = Expected ? (FromPairs.Num() == Expected->Num() && FromPairs.Includes(*Expected)) : FromPairs.IsEmpty();
		++Checks.NumPrimitiveChecks;
		if (!bEqual)
		{
			Checks.Error(FString::Printf(TEXT("%s: primitive %d: pairs %d lights, reference %d"), Context, Primitive->GetSceneDataId().GetIndex(), FromPairs.Num(), Expected ? Expected->Num() : 0));
		}
	}

	if (Scene.GetShadingPath() == EShadingPath::Mobile)
	{
		for (const FPrimitiveSceneInfo* Primitive : Primitives)
		{
			++Checks.NumMobileChecks;
			const int32* Expected = ExpectedMobileCounts.Find(Primitive->GetSceneDataId().GetIndex());
			if (Primitive->NumMobileDynamicLocalLights != (Expected ? *Expected : 0))
			{
				Checks.Error(FString::Printf(TEXT("%s: primitive %d has %d mobile dynamic local lights, its pairs %d"), Context, Primitive->GetSceneDataId().GetIndex(),
					Primitive->NumMobileDynamicLocalLights, Expected ? *Expected : 0));
			}
		}
	}
}

}

/**
 * Random primitive and light edits through a real scene (local lights of every type and mobility, stationary and movable directional lights):
 * per light, the scene's pairs equal the brute-force reference (lights moved since their add: unless bExactPairsAfterLightMove, a superset),
 * the unbuilt counters equal the pairs' unbuilt flags, the mobile local light counts equal the pairs of mobile lights, and a still light's
 * cached shadow is invalidated exactly when the flush model says so. Run on the mobile shading path (-game -featureleveles31) for the mobile counts.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShadowCasterPairsMatchReference, "System.Renderer.Shadow.LightPrimitivePairs.PairsMatchReference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FShadowCasterPairsMatchReference::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow::CasterPairTests;

	// Local light pairs exist on every platform (the platform gate is not under test); 2, the default, turns them off in MegaLights projects.
	FScopedCVar<int32> LocalLightPairs(TEXT("r.Visibility.LocalLightPrimitiveInteraction"), 1);
	FChecks Checks;
	for (int32 Seed = 1; Seed <= 2; ++Seed)
	{
		FHarness Harness(Seed);
		const FString Error = Harness.Populate(300, 30);
		if (!Error.IsEmpty())
		{
			AddWarning(FString::Printf(TEXT("Skipped seed %d and later: %s"), Seed, *Error));
			break;
		}

		RunOnRenderThread([&Harness, &Checks]() { Verify(Harness, Checks, TEXT("populate")); });
		RunOnRenderThread([&Harness, &Checks, Seed]()
		{
			const FLightSceneInfo* FarLight = Harness.World.GetLightSceneInfo(Harness.FarLightIndex);
			if (!FarLight)
			{
				Checks.Error(FString::Printf(TEXT("seed %d: the light beyond the octree roots is not in the scene"), Seed));
				return;
			}

			const FPairMap FarPairs = GetScenePairs(*Harness.World.Scene, *FarLight);
			for (int32 Caster = 0; Caster < Harness.FarCasters.Num(); ++Caster)
			{
				const FPrimitiveSceneInfo* SceneInfo = Harness.World.GetSceneInfo(Harness.FarCasters[Caster]);
				const bool bInRange = Caster < Harness.NumFarCastersInRange;
				const bool bPaired = SceneInfo && FarPairs.Contains(SceneInfo->GetSceneDataId().GetIndex());
				if (bPaired != bInRange)
				{
					Checks.Error(FString::Printf(TEXT("seed %d: far caster %d paired %d, expected %d"), Seed, Caster, bPaired, bInRange));
				}
			}
		});

		// The first move reaches the fourth caster; the second leaves everything the first move could reach and reaches the fifth.
		Harness.MoveFarLight(FVector(1500.0, 0.0, 0.0));
		RunOnRenderThread([&Harness, &Checks]() { Verify(Harness, Checks, TEXT("far light move")); });
		Harness.MoveFarLight(FVector(6000.0, 0.0, 0.0));
		RunOnRenderThread([&Harness, &Checks]() { Verify(Harness, Checks, TEXT("far light second move")); });

		// A primitive appears beside the far light while local light pairs are off; a short light move after they are back on pairs it.
		{
			FScopedCVar<int32> NoLocalLightPairs(TEXT("r.Visibility.LocalLightPrimitiveInteraction"), 0);
			FPrimitiveDesc HiddenPrimitive;
			HiddenPrimitive.Center = Harness.FarCenter + FVector(6300.0, 300.0, 0.0);
			Harness.World.AddPrimitive(HiddenPrimitive);
			Harness.World.UpdateScene();
		}

		Harness.MoveFarLight(FVector(6100.0, 0.0, 0.0));
		RunOnRenderThread([&Harness, &Checks]() { Verify(Harness, Checks, TEXT("far light move after local light pairs were off")); });

		// A primitive appears just out of the far light's reach; a light move short enough to keep what it could reach before then reaches it.
		FPrimitiveDesc NearPrimitive;
		NearPrimitive.Center = Harness.FarCenter + FVector(8300.0, 0.0, 0.0);
		Harness.World.AddPrimitive(NearPrimitive);
		Harness.World.UpdateScene();
		Harness.MoveFarLight(FVector(6400.0, 0.0, 0.0));
		RunOnRenderThread([&Harness, &Checks]() { Verify(Harness, Checks, TEXT("short far light move to a primitive added since")); });

		// The light rebuilds its candidate list at P0, then moves by exactly its candidate margin so its sphere face lands on the query box face,
		// onto a primitive whose box exactly touches the moved sphere. At these offsets the query box crosses 2^21 in X,
		// where its center/extent form rounds the face inward. Margin must equal the extension's candidate margin: Radius * CandidateMarginScale + CandidateBoxSlack.
		{
			const double Radius = 2000.0;
			const double Margin = Radius * 0.25 + 1.0;
			const double OffsetsX[] = { 94663.84505124224, 94985.19468738635, 95336.1204513453, 95650.94651493726, 95953.33060308013, 96266.97220813783, 96577.90209513843, 96892.7024935206 };
			int32 Trial = 0;
			for (const double OffsetX : OffsetsX)
			{
				const FVector P0(OffsetX, 3000.0, 0.0);
				const FVector P1 = P0 + FVector(Margin, 0.0, 0.0);
				Harness.MoveFarLight(P0 + FVector(0.0, 100000.0, 0.0));

				FPrimitiveDesc TouchingPrimitive;
				TouchingPrimitive.Extent = FVector(50.0);
				TouchingPrimitive.Center = Harness.FarCenter + P1 + FVector(Radius + TouchingPrimitive.Extent.X, 0.0, 0.0);
				const int32 TouchingIndex = Harness.World.AddPrimitive(TouchingPrimitive);
				Harness.World.UpdateScene();

				Harness.MoveFarLight(P0);
				Harness.MoveFarLight(P1);
				const FString Context = FString::Printf(TEXT("seed %d margin move onto a touching primitive, trial %d"), Seed, Trial);
				RunOnRenderThread([&Harness, &Checks, &Context, TouchingIndex]()
				{
					Verify(Harness, Checks, *Context);

					const FLightSceneInfo* FarLight = Harness.World.GetLightSceneInfo(Harness.FarLightIndex);
					const FPrimitiveSceneInfo* Touching = Harness.World.GetSceneInfo(TouchingIndex);
					const bool bPaired = FarLight && Touching && GetScenePairs(*Harness.World.Scene, *FarLight).Contains(Touching->GetSceneDataId().GetIndex());
					if (!bPaired)
					{
						Checks.Error(FString::Printf(TEXT("%s: the touching primitive is not paired with the far light"), *Context));
					}
				});
				++Trial;
			}
		}

		for (int32 Round = 0; Round < 8; ++Round)
		{
			Harness.ApplyRandomEdits(Round >= 4);
			const FString Context = FString::Printf(TEXT("seed %d round %d"), Seed, Round);
			RunOnRenderThread([&Harness, &Checks, &Context]() { Verify(Harness, Checks, *Context); });
		}

		// Memory of the pairs for this scene (storage audit numbers in the report).
		RunOnRenderThread([this, &Harness, Seed]()
		{
			const FScene& Scene = *Harness.World.Scene;
			const UE::Shadow::FLightPrimitivePairSceneExtension& LightPrimitivePairs = Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>();
			int32 NumLights = 0;
			for (const SceneData::FLightId LightId : Scene.LightSceneData.GetIdView())
			{
				NumLights += LightPrimitivePairs.HasLight(LightId) ? 1 : 0;
			}

			AddInfo(FString::Printf(TEXT("seed %d: relation %llu bytes for %d primitives, %d lights with state"), Seed, uint64(LightPrimitivePairs.GetAllocatedSize()),
				Scene.PrimitiveData.Num(), NumLights));
		});

		// An explicit flush (FLightPrimitivePairSceneExtension::InvalidatePrimitive) invalidates exactly the lights the primitive casts a static shadow for.
		RunOnRenderThread([&Harness, &Checks]()
		{
			FScene& Scene = *Harness.World.Scene;
			int32 PrimitiveIndex = INDEX_NONE;
			for (const TPair<int32, FLightSnapshot>& Snapshot : Harness.Snapshots)
			{
				if (!Snapshot.Value.FlushingPrimitives.IsEmpty())
				{
					PrimitiveIndex = *Snapshot.Value.FlushingPrimitives.CreateConstIterator();
					break;
				}
			}

			if (PrimitiveIndex == INDEX_NONE)
			{
				Checks.Error(TEXT("InvalidatePrimitive: no light has a static shadow caster"));
				return;
			}

			for (const TPair<int32, FLightSnapshot>& Snapshot : Harness.Snapshots)
			{
				if (Snapshot.Value.bArmed)
				{
					Harness.Probe->Arm(GetSnapshotLight(Harness, Snapshot.Key)->Id);
				}
			}

			Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>().InvalidatePrimitive(*Scene.GetPrimitiveSceneInfo(SceneData::FPrimitiveId(PrimitiveIndex)));
			for (const TPair<int32, FLightSnapshot>& Snapshot : Harness.Snapshots)
			{
				if (!Snapshot.Value.bArmed)
				{
					continue;
				}

				const FLightSceneInfo& Light = *GetSnapshotLight(Harness, Snapshot.Key);
				const bool bExpected = Snapshot.Value.FlushingPrimitives.Contains(PrimitiveIndex);
				const bool bFlushed = Harness.Probe->WasFlushed(Light.Id);
				if (bFlushed != bExpected)
				{
					Checks.Error(FString::Printf(TEXT("InvalidatePrimitive %d: light %s flushed %d, expected %d"), PrimitiveIndex, *Light.Proxy->GetOwnerNameOrLabel(), bFlushed, bExpected));
				}

				Harness.Probe->Arm(Light.Id);
			}
		});

		// A world origin rebase moves every local light's bounds with the world and changes no pair, revision or cached shadow; offset and back
		// on the scene's pairs. FScene::ApplyWorldOffset itself is not called: on a scene that never renders it trips GPU scene light validation,
		// unrelated to the pairs.
		RunOnRenderThread([&Harness, &Checks, Seed]()
		{
			FScene& Scene = *Harness.World.Scene;
			UE::Shadow::FLightPrimitivePairSceneExtension& LightPrimitivePairs = Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>();
			TMap<int32, FVector> CentersBefore;
			for (const SceneData::FLightId LightId : Scene.LightSceneData.GetIdView())
			{
				const FSphere* Bounds = LightPrimitivePairs.FindLocalLightBounds(LightId);
				if (Bounds)
				{
					CentersBefore.Add(LightId.GetIndex(), Bounds->Center);
				}
			}

			if (CentersBefore.IsEmpty())
			{
				Checks.Error(FString::Printf(TEXT("seed %d world offset: no local light has bounds"), Seed));
			}

			const FVector Offset(123456.0, -65432.0, 789.0);
			LightPrimitivePairs.ApplyWorldOffset(Offset);
			for (const TPair<int32, FVector>& Before : CentersBefore)
			{
				const FSphere* After = LightPrimitivePairs.FindLocalLightBounds(SceneData::FLightId(Before.Key));
				if (!After || !After->Center.Equals(Before.Value + Offset, 0.01))
				{
					Checks.Error(FString::Printf(TEXT("seed %d world offset: local light %d bounds did not move with the world"), Seed, Before.Key));
					break;
				}
			}

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
			// Every light is found at its shifted bounds.
			const UE::Shadow::FLightPrimitivePairSceneExtension::FAuditResult ShiftedAudit = LightPrimitivePairs.Audit();
			if (ShiftedAudit.NumStructureErrors > 0)
			{
				Checks.Error(FString::Printf(TEXT("seed %d world offset: %s"), Seed, *ShiftedAudit.FirstError));
			}
#endif

			LightPrimitivePairs.ApplyWorldOffset(-Offset);
			Harness.TouchedPrimitives.Reset();
			Harness.bLightMovedThisRound.Init(false, Harness.World.Lights.Num());
			Verify(Harness, Checks, *FString::Printf(TEXT("seed %d world offset and back"), Seed));
		});
	}

	AddInfo(FString::Printf(TEXT("pairs %lld, exact checks %lld, moved-light checks %lld, flush checks %lld (%lld flushed), unbuilt pairs %lld, mobile checks %lld, listed pairs %lld, primitive checks %lld, audits %lld"),
		Checks.NumPairs, Checks.NumExactChecks, Checks.NumMovedLightChecks, Checks.NumFlushChecks, Checks.NumFlushes, Checks.NumUnbuiltPairs, Checks.NumMobileChecks,
		Checks.NumListedPairs, Checks.NumPrimitiveChecks, Checks.NumAudits));
	for (const FString& Message : Checks.Errors)
	{
		AddError(Message);
	}

	TestTrue(TEXT("The reference saw pairs"), Checks.NumPairs > 0);
	TestTrue(TEXT("Still lights were flushed at least once"), Checks.NumFlushes > 0);
	TestTrue(TEXT("The pair sets held pairs"), Checks.NumListedPairs > 0);
	return true;
}

/**
 * An instanced static mesh under a stationary light loses its instances while its proxy lives, then is destroyed: the light's counters equal its
 * pairs, the audit is clean and the freed primitive is no longer one of the light's static shadow casters.
 * FInstancedStaticMeshSceneProxy::GetLightRelevance answers not relevant at 0 instances; in this unrendered world the new count does not reach
 * the proxy (the pair flags after the removal are logged), so the relevance change itself is not exercised here (MISSING: no test world path
 * changes a live proxy's relevance).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShadowCasterInstancedMeshClearKeepsBalance, "System.Renderer.Shadow.LightPrimitivePairs.InstancedMeshClearKeepsBalance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FShadowCasterInstancedMeshClearKeepsBalance::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow::CasterPairTests;
	FScopedCVar<int32> LocalLightPairs(TEXT("r.Visibility.LocalLightPrimitiveInteraction"), 1);
	// Unbuilt pairs cast in game too, so the instanced mesh is one of the light's static shadow casters.
	FScopedCVar<int32> UnbuiltPreview(TEXT("r.Shadow.UnbuiltPreviewInGame"), 1);
	FTestWorld World;
	const FString Error = World.Initialize();
	if (!Error.IsEmpty())
	{
		AddWarning(FString::Printf(TEXT("Skipped: %s"), *Error));
		return true;
	}

	FLightDesc LightDesc;
	LightDesc.Mobility = EComponentMobility::Stationary;
	LightDesc.Radius = 2000.0f;
	const int32 LightIndex = World.AddLight(LightDesc);
	FPrimitiveDesc CasterDesc;
	CasterDesc.Center = FVector(300.0, 0.0, 0.0);
	World.AddPrimitive(CasterDesc);

	TStrongObjectPtr<UInstancedStaticMeshComponent> Instanced(NewObject<UInstancedStaticMeshComponent>(World.World.Get(), NAME_None, RF_Transient));
	Instanced->SetMobility(EComponentMobility::Static);
	Instanced->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Instanced->SetCanEverAffectNavigation(false);
	Instanced->bDisallowNanite = true;

	Instanced->SetStaticMesh(World.Cube);
	Instanced->AddInstance(FTransform(FVector(-300.0, 0.0, 0.0)));
	Instanced->AddInstance(FTransform(FVector(-300.0, 200.0, 0.0)));
	Instanced->RegisterComponentWithWorld(World.World.Get());
	World.UpdateScene();

	auto IsStaticCaster = [&World](const FLightSceneInfo& Light, int32 PrimitiveIndex)
	{
		for (const UE::Shadow::FLightPrimitivePair& Pair : World.Scene->GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>().GetPairs(Light.Id, UE::Shadow::EPairSet::StaticCasters))
		{
			if (Pair.Primitive.GetIndex() == PrimitiveIndex)
			{
				return true;
			}
		}

		return false;
	};

	int32 InstancedIndex = INDEX_NONE;
	RunOnRenderThread([this, &World, &Instanced, &IsStaticCaster, &InstancedIndex, LightIndex]()
	{
		const FLightSceneInfo& Light = *World.GetLightSceneInfo(LightIndex);
		InstancedIndex = Instanced->GetSceneProxy()->GetPrimitiveSceneInfo()->GetSceneDataId().GetIndex();
		const FPairMap Pairs = GetScenePairs(*World.Scene, Light);
		const UE::Shadow::FPairDecision* Decision = Pairs.Find(InstancedIndex);
		TestTrue(TEXT("The instanced mesh pairs with the stationary light and casts"), Decision && Decision->CastsShadow());
		TestTrue(TEXT("The instanced mesh is a static shadow caster of the light"), IsStaticCaster(Light, InstancedIndex));
	});

	// Instance removals update the live proxy (no recreation), then the scene update re-adds the primitive.
	Instanced->RemoveInstance(1);
	Instanced->RemoveInstance(0);
	World.UpdateScene();
	RunOnRenderThread([this, &World, &Instanced, LightIndex]()
	{
		const FPairMap Pairs = GetScenePairs(*World.Scene, *World.GetLightSceneInfo(LightIndex));
		const FPrimitiveSceneProxy* Proxy = Instanced->GetSceneProxy();
		const UE::Shadow::FPairDecision* Decision = Proxy ? Pairs.Find(Proxy->GetPrimitiveSceneInfo()->GetSceneDataId().GetIndex()) : nullptr;
		// Evidence of whether the relevance changed in this world (the instance count may only reach the proxy with a rendered frame).
		AddInfo(FString::Printf(TEXT("after removing the instances: pair %s"), Decision ? *DescribeDecision(*Decision) : TEXT("none")));
	});
	Instanced->DestroyComponent();
	Instanced.Reset();
	World.UpdateScene();

	RunOnRenderThread([this, &World, &IsStaticCaster, InstancedIndex, LightIndex]()
	{
		const FScene& Scene = *World.Scene;
		const FLightSceneInfo& Light = *World.GetLightSceneInfo(LightIndex);
		int32 NumUnbuilt = 0;
		for (const TPair<int32, UE::Shadow::FPairDecision>& Pair : GetScenePairs(Scene, Light))
		{
			NumUnbuilt += EnumHasAnyFlags(Pair.Value.Status, UE::Shadow::EPairStatus::UnbuiltShadow) ? 1 : 0;
		}
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		TestEqual(TEXT("The light's unbuilt count equals its unbuilt pairs"), Light.NumUnbuiltInteractions, NumUnbuilt);
		TestEqual(TEXT("The scene's unbuilt count equals the light's unbuilt pairs"), int32(Scene.NumUncachedStaticLightingInteractions), NumUnbuilt);
		const UE::Shadow::FLightPrimitivePairSceneExtension::FAuditResult Audit = Scene.GetExtension<UE::Shadow::FLightPrimitivePairSceneExtension>().Audit();
		TestFalse(TEXT("Audit errors"), Audit.HasErrors());
		if (!Audit.FirstError.IsEmpty())
		{
			AddInfo(Audit.FirstError);
		}
#endif
		TestFalse(TEXT("The destroyed primitive is no static shadow caster of the light"), IsStaticCaster(Light, InstancedIndex));
	});
	return true;
}

/** The spatial relation is the box test then the sphere test: box-vs-sphere alone and sphere-vs-sphere alone both disagree with it on these cases. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLightPrimitiveSpatialRelationTest, "System.Renderer.Shadow.LightPrimitivePairs.SpatialRelation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FLightPrimitiveSpatialRelationTest::RunTest(const FString& Parameters)
{
	const FSphere Light(FVector::ZeroVector, 1000.0);

	// Flat primitive above the light: spheres touch, the box misses the light box (no pair).
	const FCompactBoxSphereBounds Flat(FBoxSphereBounds(FVector(0.0, 0.0, 1500.0), FVector(1000.0, 1000.0, 10.0), 1414.3));
	TestFalse(TEXT("Spheres intersect but the box misses the light box"), UE::Shadow::IntersectLightSphere(Light, Flat));

	// Box corner region: the box overlaps the light box, the spheres do not touch (no pair).
	const FCompactBoxSphereBounds Corner(FBoxSphereBounds(FVector(1150.0, 1150.0, 1150.0), FVector(200.0), 346.5));
	TestFalse(TEXT("Boxes overlap but the spheres do not"), UE::Shadow::IntersectLightSphere(Light, Corner));

	// Sphere larger than the box (rotated mesh): the box misses the light sphere but touches its box, and the spheres intersect
	// (a pair; a box-vs-sphere test would miss it).
	const FCompactBoxSphereBounds Rotated(FBoxSphereBounds(FVector(950.0, 950.0, 0.0), FVector(200.0, 200.0, 200.0), 600.0));
	TestTrue(TEXT("Box misses the light sphere, box overlaps the light box and spheres intersect"), UE::Shadow::IntersectLightSphere(Light, Rotated));

	// Touching exactly is inclusive in both tests.
	const FCompactBoxSphereBounds Touching(FBoxSphereBounds(FVector(1500.0, 0.0, 0.0), FVector(500.0, 10.0, 10.0), 500.0));
	TestTrue(TEXT("Touching bounds pair"), UE::Shadow::IntersectLightSphere(Light, Touching));

	// Far from the origin the test still includes a caster touching the light.
	const FVector FarOrigin(1.0e12, 0.0, 0.0);
	const FCompactBoxSphereBounds FarCaster(FBoxSphereBounds(FarOrigin, FVector(50.09, 10.0, 10.0), 52.0));
	TestTrue(TEXT("Touching caster far from the origin"), UE::Shadow::IntersectLightSphere(FSphere(FarOrigin + FVector(550.0, 0.0, 0.0), 499.91), FarCaster));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

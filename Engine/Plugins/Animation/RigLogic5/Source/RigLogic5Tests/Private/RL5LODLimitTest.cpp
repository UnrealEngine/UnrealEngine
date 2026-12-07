// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DNA3Asset.h"
#include "DNA3AssetDetails.h"
#include "DNA3AssetTestSeam.h"
#include "DNA3Image.h"
#include "DNA3ImageBulkData.h"
#include "DNA3Module.h"
#include "DNA3RigLODs.h"
#include "RL5AuthoredRig.h"
#include "RL5Configuration.h"
#include "RL5RigLogic.h"
#include "RL5Settings.h"
#include "RL5SharedRig.h"
#include "RL5SharedRigsTestSeam.h"
#include "RL5StoredAsset.h"
#include "RL5StreamedImage.h"

#include "CoreMinimal.h"
#include "Engine/Engine.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "UObject/Package.h"

#include <dna3/DNA.h>
#include <dna3/Filters.h>
#include <dna3/Fragment.h>
#include <n2io/Filter.h>
#include <n2io/Unit.h>

namespace UE::RL5Module::LODLimitTests
{
	using namespace UE::RL5Module::Tests;

	// What every cook here asks on every platform: the cooking machine's joints block layout, so no cook warns of a set it
	// lacks, and Float; so a cook for any platform dumps the same compiled units and carries the same configuration.
	struct FOneDumpOnEveryPlatform
	{
		FOneDumpOnEveryPlatform()
			: LayoutWas(GetMutableDefault<URL5Settings>()->JointsLayout)
			, TypeWas(GetMutableDefault<URL5Settings>()->FloatingPointType)
		{
			URL5Settings* Settings = GetMutableDefault<URL5Settings>();
			Settings->JointsLayout = FPerPlatformRL5JointsLayout();
			Settings->JointsLayout.Default = static_cast<int32>(ERL5CookedJointsLayout::FollowTheCookingMachine);
			Settings->FloatingPointType = FPerPlatformRL5FloatingPointType();
			Settings->FloatingPointType.Default = static_cast<int32>(ERL5CookedFloatingPointType::Float);
		}

		~FOneDumpOnEveryPlatform()
		{
			URL5Settings* Settings = GetMutableDefault<URL5Settings>();
			Settings->JointsLayout = LayoutWas;
			Settings->FloatingPointType = TypeWas;
		}

		FOneDumpOnEveryPlatform(const FOneDumpOnEveryPlatform&) = delete;
		FOneDumpOnEveryPlatform& operator=(const FOneDumpOnEveryPlatform&) = delete;

		const FPerPlatformRL5JointsLayout LayoutWas;
		const FPerPlatformRL5FloatingPointType TypeWas;
	};

	// An asset of Rig's image, Eager, under FinestLOD and CoarsestLOD as their defaults.
	UDNA3Asset* ImportEager(const FAuthoredRig& Rig, int32 Finest, int32 Coarsest)
	{
		UDNA3Asset* Asset = NewObject<UDNA3Asset>(GetTransientPackage(), NAME_None, RF_Transient);
		if (!Asset->Import(Rig.Image.ToSharedRef()))
		{
			Asset->MarkAsGarbage();
			return nullptr;
		}
		Asset->ResidencyPolicy = EDNA3ResidencyPolicy::Eager;
		Asset->FinestLOD.Default = Finest;
		Asset->CoarsestLOD.Default = Coarsest;
		return Asset;
	}

	// The details panel's rows under a group, "name: value", in order; a row whose group is not the limit's on Platform,
	// or whose tooltip is not that group's, stands as its group's name.
	TArray<FString> LODLimitRowsOf(const UDNA3Asset& Asset, const FString& Platform)
	{
		const FString Group = FString::Printf(TEXT("LOD Limit on %s"), *Platform);
		const FString ToolTip = FString::Printf(TEXT("The rig LOD the rig evaluates at for each LOD a mesh asks for, under this asset's Minimum LOD and Maximum LOD for %s."), *Platform);
		TArray<FString> Rows;
		for (const FDNA3AssetDetailsRow& Row : FDNA3AssetDetails::MakeRows(Asset))
		{
			if (!Row.Group.IsEmpty())
			{
				Rows.Add(Row.Group.ToString() == Group && Row.ToolTip.ToString() == ToolTip ? Row.Name.ToString() + TEXT(": ") + Row.Value.ToString() : Row.Group.ToString());
			}
		}
		return Rows;
	}

	// Asset cooked for Target and read back as a game reads it, its rig taken; none where either refuses. ReadLanded (optional) is handed the locked image the first use's ended task hands back,
	// ahead of the take: behind it the units but the inline ones are unloaded, so what the fetch brought is read there.
	TSharedPtr<FRL5SharedRig> CookedRigOf(UDNA3Asset& Asset, const ITargetPlatform* Target, UDNA3Asset*& OutInAGame, TFunction<void(const FDNA3LockedImage& Landed)> ReadLanded = nullptr)
	{
		OutInAGame = nullptr;
		URL5SharedRigs* Rigs = GEngine->GetEngineSubsystem<URL5SharedRigs>();
		TArray<uint8> Cooked;
		if (Rigs == nullptr || !CookSave(Asset, Cooked, Target))
		{
			return nullptr;
		}
		const FStreamInEditor AsAGame;
		OutInAGame = LoadFrom(Cooked, true);
		const TSharedPtr<FRL5Residency> Residency = Rigs->GetResidency(*OutInAGame);
		if (!Residency.IsValid())
		{
			return nullptr;
		}
		Residency->KeepAlive(FRL5MeshLOD{0});
		const double Now = FPlatformTime::Seconds();
		// A streamed image's Advance launches the first use's task behind its fetch; the next one takes it.
		Residency->Advance(Now);
		Residency->WaitForTask();
		if (ReadLanded && Residency->IsTaskComplete())
		{
			ReadLanded(FRL5SharedRigsTestSeam::GetLockedOfTheEndedTask(*Residency));
		}
		FFrameEndPump Pump;
		while (Pump.GoesOn(Residency->Advance(Now)))
		{
			Residency->WaitForTask();
		}
		return Residency->TakeRig().Rig;
	}

	// A rig of NumLODs LODs holding units no rig reads, of DNA3's geometry preset and outside it: its first mesh holds a
	// geometry, and its root joint a symmetry.
	FAuthoredRig AuthorRigBeyondWhatItReads(FAutomationTestBase& Test, uint32 NumLODs)
	{
		return AuthorRig(Test, NumLODs, [](dna3::Fragment& Fragment)
		{
			const n2io::PersistentId Mesh = Fragment.meshes(0u).ids()[0];
			auto Geometries = Fragment.meshGeometries(0u).geometries();
			Geometries.resize(1u);
			Geometries[0].meshId() = Mesh;
			const n2io::PersistentId Root[] = {Fragment.joints(0u).ids()[0]};
			const dna3::SymmetrySide Center[] = {dna3::SymmetrySide::Center};
			auto Symmetries = Fragment.jointSymmetries(0u);
			SetList(Symmetries.jointIds(), Root);
			SetList(Symmetries.mirrorJointIds(), Root);
			SetList(Symmetries.sides(), Center);
		});
	}

	// A rig of three LODs that LOD 1 evaluates: its objects at chunk 1, whose standard set is LODs 0 and 1, and units no
	// window of LOD 1 holds at chunk 0, which states LOD 0 alone: a joint under the root and its symmetry, beside it in its
	// owner's unit. AuthorMore (optional) authors more into the fragment ahead of the image.
	FAuthoredRig AuthorRigEvaluatedAtLOD1(FAutomationTestBase& Test, TFunction<void(dna3::Fragment&, const FAuthoredRig&)> AuthorMore = nullptr)
	{
		FAuthoredRig Rig;
		auto Fragment = AuthorRigFragment(Rig, 1u, 0u, 3u, 1u, TEXT(""));
		const n2io::PersistentId Fine[] = {AuthorJointUnderTheRoot(*Fragment, Rig, 0u, TEXT("lod0_only"))};
		const dna3::SymmetrySide Center[] = {dna3::SymmetrySide::Center};
		auto Symmetries = Fragment->jointSymmetries(0u);
		SetList(Symmetries.jointIds(), Fine);
		SetList(Symmetries.mirrorJointIds(), Fine);
		SetList(Symmetries.sides(), Center);
		if (AuthorMore)
		{
			AuthorMore(*Fragment, Rig);
		}
		Rig.Image = ToImage(Test, MoveTemp(Fragment));
		return Rig;
	}

	// The bytes BulkData holds: its inline data and every payload.
	int64 NumHeld(const FDNA3ImageBulkData& BulkData)
	{
		int64 Held = BulkData.GetInlineData().Num();
		for (int32 Payload = 0; Payload < BulkData.GetNumPayloads(); ++Payload)
		{
			Held += BulkData.GetPayload(Payload).GetBulkDataSize();
		}
		return Held;
	}

	// The image bytes BulkData's ranges with no bytes span.
	int64 NumLeftOut(const FDNA3ImageBulkData& BulkData)
	{
		const TConstArrayView<FDNA3StoredRange> Ranges = BulkData.GetRanges();
		int64 LeftOut = 0;
		for (int32 Index = 0; Index < Ranges.Num(); ++Index)
		{
			const uint64 End = Index + 1 < Ranges.Num() ? Ranges[Index + 1].ImageOffset : static_cast<uint64>(BulkData.GetImageSize());
			LeftOut += Ranges[Index].Payload == FDNA3StoredRange::NoBytes ? static_cast<int64>(End - Ranges[Index].ImageOffset) : 0;
		}
		return LeftOut;
	}

	// The Num bytes BulkData holds from image byte Offset on, inside one range; none where that range holds no bytes.
	TOptional<TArray<uint8>> HeldBytesOf(const FDNA3ImageBulkData& BulkData, uint64 Offset, uint64 Num)
	{
		const TOptional<FDNA3FoundRange> Found = BulkData.FindRange(Offset);
		if (!Found.IsSet() || Found->Size < Num || Found->Range->Payload == FDNA3StoredRange::NoBytes)
		{
			return {};
		}
		const uint64 From = Found->Range->PayloadOffset + (Offset - Found->Range->ImageOffset);
		TArray<uint8> Bytes;
		if (Found->Range->Payload == INDEX_NONE)
		{
			Bytes.Append(BulkData.GetInlineData().GetData() + From, static_cast<int32>(Num));
			return Bytes;
		}
		const FByteBulkData& Payload = BulkData.GetPayload(Found->Range->Payload);
		Bytes.Append(static_cast<const uint8*>(Payload.LockReadOnly()) + From, static_cast<int32>(Num));
		Payload.Unlock();
		return Bytes;
	}

	// Each level with the name a test's words give it, in the order each keeps all the one before keeps.
	struct FNamedLevel
	{
		EDNA3CookedContent Level;
		const TCHAR* Name;
	};

	// The rigs of two cooked packages read as a game reads them evaluate every LOD of NumLODs bit for bit alike; the
	// packages' assets are handed out to OutInAGame, for the caller to drop.
	bool RigsEvaluateAlike(TArray<uint8>& First, TArray<uint8>& Second, uint32 NumLODs, TArray<UDNA3Asset*>& OutInAGame)
	{
		URL5SharedRigs* Rigs = GEngine->GetEngineSubsystem<URL5SharedRigs>();
		if (Rigs == nullptr)
		{
			return false;
		}
		const FStreamInEditor AsAGame;
		UDNA3Asset* FirstInAGame = LoadFrom(First, true);
		UDNA3Asset* SecondInAGame = LoadFrom(Second, true);
		OutInAGame.Add(FirstInAGame);
		OutInAGame.Add(SecondInAGame);
		const TSharedPtr<FRL5SharedRig> FirstRig = FRL5SharedRigsTestSeam::TakeRig(*Rigs, *FirstInAGame).Rig;
		const TSharedPtr<FRL5SharedRig> SecondRig = FRL5SharedRigsTestSeam::TakeRig(*Rigs, *SecondInAGame).Rig;
		bool bEqual = FirstRig.IsValid() && SecondRig.IsValid();
		for (uint32 LOD = 0; bEqual && LOD < NumLODs; ++LOD)
		{
			const TArray<float> Values = EvaluatedAt(FirstRig->GetRigLogic(), LOD);
			bEqual = !Values.IsEmpty() && Values == EvaluatedAt(SecondRig->GetRigLogic(), LOD);
		}
		return bEqual;
	}

	// Whether every Ready unit of Fragment is inline or one Window keeps, and some unit of it lies outside Window.
	struct FHeldToTheSpan final : public n2io::Enumerator
	{
		FHeldToTheSpan(const dna3::Fragment& InFragment, const n2io::ImageFilter& InWindow)
			: Fragment(InFragment)
			, Window(InWindow)
		{
		}

		virtual bool visit(n2io::Unit Unit) override
		{
			const n2io::UnitRangeQuery Bare(Unit.type(), n2io::VersionType(), n2io::UnitId(), n2io::UnitId(), n2io::AssetId(), n2io::FragmentId());
			const n2io::UnitRangeQuery Query(Unit.type(), Unit.version(), Unit.id(), Unit.id(), Fragment.assetId(), Fragment.fragmentId());
			const bool bInSpan = FDNA3Module::Get().GetInlineUnits().isUnitRangeNeeded(Bare, nullptr)
				|| dna3::filters::evaluate(&Window, &Fragment, Query) == dna3::filters::Outcome::Kept;
			bReadyOutside = bReadyOutside || (!bInSpan && Unit.status() == n2io::UnitStatus::Ready);
			bOutside = bOutside || !bInSpan;
			return true;
		}

		const dna3::Fragment& Fragment;
		const n2io::ImageFilter& Window;
		bool bReadyOutside = false;
		bool bOutside = false;
	};
}

// A rig under FinestLOD 1 and CoarsestLOD 1 of three LODs evaluates every asked LOD, finer, in, or past the span, at LOD 1,
// equal bit for bit, object by object, to its twin cooked with no limit evaluated at that LOD: a rig made from a window
// holds slots of its window's objects alone. Eager makes it whole from LOD 1, and the first use's fetch, read ahead of the
// take that unloads it, brings no unit outside the span, which the image holds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5LODLimitARigUnderALimitEvaluatesAsItsTwinAtTheLODTheLimitMapsTo,
	"RigLogic5.RL5.LODLimit.ARigUnderALimitEvaluatesEachAskedLODAsItsTwinAtTheLODTheLimitMapsItToAndFetchesNothingOutsideIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5LODLimitARigUnderALimitEvaluatesAsItsTwinAtTheLODTheLimitMapsTo::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FOneDumpOnEveryPlatform Settings;
	const FAuthoredRig Rig = AuthorRigEvaluatedAtLOD1(*this);
	const ITargetPlatform* Running = GetRunningTargetPlatform();
	UDNA3Asset* Twin = Rig.Image.IsValid() ? ImportEager(Rig, 0, 255) : nullptr;
	UDNA3Asset* Limited = Rig.Image.IsValid() ? ImportEager(Rig, 1, 1) : nullptr;
	if (!TestNotNull(TEXT("the running platform's target"), Running))
	{
		return false;
	}
	if (!TestNotNull(TEXT("the twin asset taking the image"), Twin))
	{
		return false;
	}
	if (!TestNotNull(TEXT("the limited asset taking the image"), Limited))
	{
		return false;
	}
	UDNA3Asset* TwinInAGame = nullptr;
	UDNA3Asset* LimitedInAGame = nullptr;
	const TSharedPtr<FRL5SharedRig> TwinRig = CookedRigOf(*Twin, Running, TwinInAGame);
	// What the first use's fetch brought, read ahead of the take.
	bool bLanded = false;
	bool bReadyOutside = false;
	bool bOutside = false;
	const TSharedPtr<FRL5SharedRig> LimitedRig = CookedRigOf(*Limited, Running, LimitedInAGame, [&](const FDNA3LockedImage& Landed)
	{
		bLanded = Landed.IsValid();
		const dna3::filters::LODFilter Window(1u, 1u);
		for (const dna3::Fragment* Fragment : bLanded ? Landed.GetDNA().fragments() : av::ArrayView<const dna3::Fragment* const>())
		{
			FHeldToTheSpan Walk(*Fragment, Window);
			Fragment->enumerate(&Walk);
			bReadyOutside = bReadyOutside || Walk.bReadyOutside;
			bOutside = bOutside || Walk.bOutside;
		}
	});
	if (TestTrue(TEXT("each cooked asset makes its rig in a game, the limited one carrying its limit"), TwinRig.IsValid() && LimitedRig.IsValid()
		&& LimitedInAGame->GetLODLimit().Finest == 1u && LimitedInAGame->GetLODLimit().Coarsest == 1u))
	{
		const FDNA3LODLimit& Held = LimitedRig->GetLODLimit();
		TestTrue(TEXT("held to the rig, LODs 1 to 1, unmarked; Eager makes it whole from LOD 1"), Held.Finest == 1u && Held.Coarsest == 1u && !Held.bHeldToTheRig && LimitedRig->GetFirstLOD().Value == 1u);
		for (int32 Asked = 0; Asked <= 3; ++Asked)
		{
			const FRL5RigLOD Evaluated = ToRigLOD(FRL5MeshLOD{Asked}, Held);
			const TArray<float> Values = OutputsByIdAt(LimitedRig->GetRigLogic(), Rig, Evaluated.Value);
			const TArray<float> TwinValues = OutputsByIdAt(TwinRig->GetRigLogic(), Rig, Evaluated.Value);
			int32 FirstDiffering = INDEX_NONE;
			for (int32 Index = 0; FirstDiffering == INDEX_NONE && Index < FMath::Min(Values.Num(), TwinValues.Num()); ++Index)
			{
				FirstDiffering = FMemory::Memcmp(&Values[Index], &TwinValues[Index], sizeof(float)) != 0 ? Index : INDEX_NONE;
			}
			// The objects LOD 1 holds: the authored rig's joints, channels and animated map; the joint of chunk 0 is none.
			const int32 NumObjects = FAuthoredRig::NumJoints + FAuthoredRig::NumControls + 1;
			TestTrue(*FString::Printf(TEXT("asked LOD %d evaluates at LOD 1, bit for bit by object id its twin's there (at LOD %u; %d objects; %d and %d outputs; first differing %d: %.9g and %.9g)"),
				Asked, Evaluated.Value, NumObjects, Values.Num(), TwinValues.Num(), FirstDiffering,
				FirstDiffering != INDEX_NONE ? Values[FirstDiffering] : 0.0f, FirstDiffering != INDEX_NONE ? TwinValues[FirstDiffering] : 0.0f),
				Evaluated.Value == 1u && Values.Num() > 0 && AreTheSameValues(Values, TwinValues));
		}
		if (TestTrue(TEXT("the first use's task ended, its locked image read ahead of the take"), bLanded))
		{
			TestTrue(TEXT("no unit outside LODs 1 to 1 is fetched, and the image holds units outside them"), !bReadyOutside && bOutside);
		}
	}
	for (UDNA3Asset* Each : {Twin, Limited, TwinInAGame, LimitedInAGame})
	{
		if (Each != nullptr)
		{
			Each->MarkAsGarbage();
		}
	}
	return true;
}

// A joint whose id table lies at the chunk that states no LOD (chunk 3 of three LODs in the standard sets) is held by the
// rig a game makes of the cooked asset under FinestLOD 1 and CoarsestLOD 1, as by the rig of the whole image: the
// library's rig units filter keeps that table whatever LODs it selects, and the residency's window narrows LODs alone.
// Every joint of the whole rig, that one among them, evaluates at LOD 1 bit for bit by object id as the whole rig's; every
// unit Ready behind the first use's fetch, ahead of the take, is inline or one the library's filter keeps at LOD 1, the
// no-LOD table among them, and chunk 0's is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5LODLimitARigUnderALimitHoldsAnIdTableAtTheChunkThatStatesNoLOD,
	"RigLogic5.RL5.LODLimit.ARigUnderALimitHoldsEveryJointOfTheWholeRigAnIdTableAtTheChunkThatStatesNoLODAmongThemAndFetchesWhatTheLibrarysFilterNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5LODLimitARigUnderALimitHoldsAnIdTableAtTheChunkThatStatesNoLOD::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FOneDumpOnEveryPlatform Settings;
	n2io::PersistentId NoLODJoint;
	const FAuthoredRig Rig = AuthorRigEvaluatedAtLOD1(*this, [&NoLODJoint](dna3::Fragment& Fragment, const FAuthoredRig& Authored)
	{
		NoLODJoint = AuthorJointUnderTheRoot(Fragment, Authored, 3u, TEXT("no_lod"));
	});
	URL5SharedRigs* Rigs = GEngine->GetEngineSubsystem<URL5SharedRigs>();
	const ITargetPlatform* Running = GetRunningTargetPlatform();
	UDNA3Asset* Whole = Rig.Image.IsValid() ? ImportEager(Rig, 0, 255) : nullptr;
	UDNA3Asset* Limited = Rig.Image.IsValid() ? ImportEager(Rig, 1, 1) : nullptr;
	if (!TestNotNull(TEXT("the shared rigs subsystem"), Rigs))
	{
		return false;
	}
	if (!TestNotNull(TEXT("the running platform's target"), Running))
	{
		return false;
	}
	if (!TestNotNull(TEXT("the whole asset taking the image"), Whole))
	{
		return false;
	}
	if (!TestNotNull(TEXT("the limited asset taking the image"), Limited))
	{
		return false;
	}
	// An editor asset hands its image out whole: the rig of the whole file.
	const TSharedPtr<FRL5SharedRig> WholeRig = FRL5SharedRigsTestSeam::TakeRig(*Rigs, *Whole).Rig;
	UDNA3Asset* LimitedInAGame = nullptr;
	// What the first use's fetch brought, read ahead of the take.
	bool bLanded = false;
	bool bReadyOutside = false;
	bool bOutside = false;
	bool bNoLODTableReady = false;
	bool bChunk0TableReady = false;
	const TSharedPtr<FRL5SharedRig> LimitedRig = CookedRigOf(*Limited, Running, LimitedInAGame, [&](const FDNA3LockedImage& Landed)
	{
		const TOptional<FRL5Configuration> Configuration = FRL5Configuration::OfAsset(*LimitedInAGame, nullptr);
		bLanded = Landed.IsValid() && Configuration.IsSet();
		if (!bLanded)
		{
			return;
		}
		const rl5::RigUnitsFilter Named = FRL5RigLogic::MakeUnitsFilter(Landed, Configuration.GetValue(), dna3::LODRange{1u, 1u}, rl5::UnitRepresentation::Compiled);
		for (const dna3::Fragment* Fragment : Landed.GetDNA().fragments())
		{
			FHeldToTheSpan Walk(*Fragment, Named);
			Fragment->enumerate(&Walk);
			bReadyOutside = bReadyOutside || Walk.bReadyOutside;
			bOutside = bOutside || Walk.bOutside;
			const n2io::Unit NoLODTable = Fragment->unit(dna3::units::jointIdTable, 3u);
			const n2io::Unit Chunk0Table = Fragment->unit(dna3::units::jointIdTable, 0u);
			bNoLODTableReady = bNoLODTableReady || (NoLODTable && NoLODTable.status() == n2io::UnitStatus::Ready);
			bChunk0TableReady = bChunk0TableReady || (Chunk0Table && Chunk0Table.status() == n2io::UnitStatus::Ready);
		}
	});
	if (TestTrue(TEXT("the whole rig and the limited rig a game makes"), WholeRig.IsValid() && LimitedRig.IsValid() && LimitedRig->GetFirstLOD().Value == 1u))
	{
		// The root's place taken by the no-LOD joint: the root is compared in the first.
		FAuthoredRig WithTheNoLODJoint = Rig;
		WithTheNoLODJoint.JointIds[0] = NoLODJoint;
		const FAuthoredRig* const Compared[] = {&Rig, &WithTheNoLODJoint};
		for (const FAuthoredRig* Each : Compared)
		{
			const TArray<float> Values = OutputsByIdAt(LimitedRig->GetRigLogic(), *Each, 1u);
			const TArray<float> WholeValues = OutputsByIdAt(WholeRig->GetRigLogic(), *Each, 1u);
			TestTrue(*FString::Printf(TEXT("every joint the whole rig holds%s, bit for bit by object id at LOD 1 (%d and %d outputs)"),
				Each == &Rig ? TEXT("") : TEXT(", the no-LOD one"), Values.Num(), WholeValues.Num()),
				Values.Num() > 0 && AreTheSameValues(Values, WholeValues));
		}
		if (TestTrue(TEXT("the first use's task ended, its locked image read ahead of the take, and the configuration the game's asset carries"), bLanded))
		{
			TestTrue(TEXT("no unit the library's filter does not name at LOD 1 is fetched, and the image holds one"), !bReadyOutside && bOutside);
			TestTrue(*FString::Printf(TEXT("the joint table at the chunk that states no LOD is fetched (%s), chunk 0's is not (%s)"),
				bNoLODTableReady ? TEXT("fetched") : TEXT("not fetched"), bChunk0TableReady ? TEXT("fetched") : TEXT("not fetched")),
				bNoLODTableReady && !bChunk0TableReady);
		}
	}
	for (UDNA3Asset* Each : {Whole, Limited, LimitedInAGame})
	{
		if (Each != nullptr)
		{
			Each->MarkAsGarbage();
		}
	}
	return true;
}

// The one map, differential: on a rig of four LODs, every limit FinestLOD <= CoarsestLOD and every asked LOD 0 to 5
// against the clamp spelled here; held to the rig, a CoarsestLOD past it is its last, marked, the default unmarked; a
// FinestLOD coarser than the CoarsestLOD is held to it, marked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5LODLimitTheOneMapIsTheClampToTheLimit,
	"RigLogic5.RL5.LODLimit.EveryAskedLODMapsToTheNearestLODOfTheLimitHeldToTheRig",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5LODLimitTheOneMapIsTheClampToTheLimit::RunTest(const FString& Parameters)
{
	bool bEvery = true;
	for (uint32 Finest = 0; Finest < 4u; ++Finest)
	{
		for (uint32 Coarsest = Finest; Coarsest < 4u; ++Coarsest)
		{
			FDNA3LODLimit Limit;
			Limit.Finest = Finest;
			Limit.Coarsest = Coarsest;
			const FDNA3LODLimit Held = Limit.HeldTo(4u);
			for (int32 Asked = -1; Asked <= 5; ++Asked)
			{
				const uint32 Expected = Asked <= static_cast<int32>(Finest) ? Finest : Asked >= static_cast<int32>(Coarsest) ? Coarsest : static_cast<uint32>(Asked);
				bEvery = bEvery && !Held.bHeldToTheRig && ToRigLOD(FRL5MeshLOD{Asked}, Held).Value == Expected;
			}
		}
	}
	TestTrue(TEXT("every limit within the rig maps every asked LOD to the nearest of its span, unmarked"), bEvery);
	const FDNA3LODLimit Every = FDNA3LODLimit().HeldTo(4u);
	TestTrue(TEXT("the default is every LOD of the rig, unmarked"), Every.Finest == 0u && Every.Coarsest == 3u && !Every.bHeldToTheRig);
	FDNA3LODLimit Past;
	Past.Coarsest = 6u;
	const FDNA3LODLimit PastHeld = Past.HeldTo(4u);
	TestTrue(TEXT("a CoarsestLOD past the rig is its last, marked"), PastHeld.Coarsest == 3u && PastHeld.bHeldToTheRig);
	FDNA3LODLimit Crossed;
	Crossed.Finest = 2u;
	Crossed.Coarsest = 1u;
	const FDNA3LODLimit CrossedHeld = Crossed.HeldTo(4u);
	TestTrue(TEXT("a FinestLOD coarser than the CoarsestLOD is held to it, marked"), CrossedHeld.Finest == 1u && CrossedHeld.Coarsest == 1u && CrossedHeld.bHeldToTheRig);
	return true;
}

// A FinestLOD coarser than the CoarsestLOD for the cook's target fails its cook in words naming the asset and the
// platform; the editor's validation of the asset says the same of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5LODLimitAFinestLODCoarserThanTheCoarsestIsAnError,
	"RigLogic5.RL5.LODLimit.AFinestLODCoarserThanTheCoarsestFailsTheCookAndTheValidationInWords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5LODLimitAFinestLODCoarserThanTheCoarsestIsAnError::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FOneDumpOnEveryPlatform Settings;
	const FAuthoredRig Rig = AuthorRig(*this, 3u);
	const ITargetPlatform* Running = GetRunningTargetPlatform();
	UDNA3Asset* Crossed = Rig.Image.IsValid() ? ImportEager(Rig, 2, 1) : nullptr;
	if (!TestNotNull(TEXT("the running platform's target"), Running) || !TestNotNull(TEXT("an asset takes the image"), Crossed))
	{
		return false;
	}
	AddExpectedErrorPlain(FString::Printf(TEXT("%s: the image is not cooked: its Minimum LOD for %s, 2, is coarser than its Maximum LOD, 1"), *Crossed->GetPathName(), *Running->IniPlatformName()),
		EAutomationExpectedErrorFlags::Contains, 1);
	TArray<uint8> Cooked;
	TestFalse(TEXT("the cook's save fails"), CookSave(*Crossed, Cooked, Running));
	FDataValidationContext Context;
	TestTrue(TEXT("the editor's validation refuses the asset"), Crossed->IsDataValid(Context) == EDataValidationResult::Invalid && Context.GetNumErrors() == 1);
	Crossed->MarkAsGarbage();
	return true;
}

// A CoarsestLOD past the rig's LODs is held to its last with one warning naming the asset and the platform, and the
// rig evaluates every LOD; the details panel's group of the limit on the running platform says which LOD each span of
// asked ones evaluates at.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5LODLimitAValuePastTheRigIsHeldWithAWarning,
	"RigLogic5.RL5.LODLimit.AValuePastTheRigIsHeldToItWithOneWarningAndThePanelSaysWhatEachAskedLODEvaluatesAt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5LODLimitAValuePastTheRigIsHeldWithAWarning::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FAuthoredRig Rig = AuthorRig(*this, 3u);
	URL5SharedRigs* Rigs = GEngine->GetEngineSubsystem<URL5SharedRigs>();
	UDNA3Asset* Past = Rig.Image.IsValid() ? ImportEager(Rig, 1, 5) : nullptr;
	if (!TestNotNull(TEXT("the shared rigs subsystem"), Rigs) || !TestNotNull(TEXT("an asset takes the image"), Past))
	{
		return false;
	}
	const FString On = FPlatformProperties::IniPlatformName();
	TestTrue(TEXT("the panel: asked LOD 0 evaluates at LOD 1, 1 and 2 at their own, on the running platform"), LODLimitRowsOf(*Past, On) == TArray<FString>({
		TEXT("LOD 0: evaluates at LOD 1 (Minimum LOD)"), TEXT("LOD 1 to 2: each evaluates at its own LOD")}));
	AddExpectedMessagePlain(FString::Printf(TEXT("%s: its Minimum LOD and Maximum LOD for %s name no LODs of its rig's 0 to 2 in order: LODs 1 to 2 are evaluated"), *Past->GetPathName(), *On),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const FRL5RigResult Taken = FRL5SharedRigsTestSeam::TakeRig(*Rigs, *Past);
	TestTrue(TEXT("the rig evaluates LODs 1 to 2, marked held"), Taken.Rig.IsValid() && Taken.Rig->GetLODLimit().Finest == 1u && Taken.Rig->GetLODLimit().Coarsest == 2u && Taken.Rig->GetLODLimit().bHeldToTheRig);
	Past->MarkAsGarbage();
	return true;
}

// The details panel's group of the limit states only what the limit changes: under the default span one row, every LOD
// at its own; under a span inside the rig one row a span of LODs the limit treats alike, those below the Minimum LOD,
// those at their own LOD and those above the Maximum LOD.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5LODLimitThePanelStatesWhatTheLimitChanges,
	"RigLogic5.RL5.LODLimit.ThePanelsGroupOfTheLimitHasOneRowASpanOfLODsTheLimitTreatsAlike",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5LODLimitThePanelStatesWhatTheLimitChanges::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FAuthoredRig Rig = AuthorRig(*this, 6u);
	UDNA3Asset* Every = Rig.Image.IsValid() ? ImportEager(Rig, 0, 255) : nullptr;
	UDNA3Asset* Clamped = Rig.Image.IsValid() ? ImportEager(Rig, 2, 3) : nullptr;
	if (!TestNotNull(TEXT("an asset takes the image under the default span"), Every) || !TestNotNull(TEXT("and under a span inside the rig"), Clamped))
	{
		return false;
	}
	const FString On = FPlatformProperties::IniPlatformName();
	TestTrue(TEXT("the default span: one row, every LOD at its own"), LODLimitRowsOf(*Every, On) == TArray<FString>({TEXT("LOD 0 to 5: each evaluates at its own LOD")}));
	TestTrue(TEXT("LODs 2 to 3: those below at 2, those at their own, those above at 3"), LODLimitRowsOf(*Clamped, On) == TArray<FString>({
		TEXT("LOD 0 to 1: evaluates at LOD 2 (Minimum LOD)"), TEXT("LOD 2 to 3: each evaluates at its own LOD"), TEXT("LOD 4 to 5: evaluates at LOD 3 (Maximum LOD)")}));
	Every->MarkAsGarbage();
	Clamped->MarkAsGarbage();
	return true;
}

// A cook for a game at each CookedContent level holds every unit the level keeps byte for byte as the editor image, the
// twin cooked for the editor's target, and lays every other in a range with no bytes, holding exactly those ranges' bytes
// fewer: Runtime leaves the mesh geometry and the joint symmetry out alike, Everything neither. The default is Runtime. The game target's cook key is one at every level: the cooked image the derived data
// cache holds does not depend on it. Read as a game reads it, the package's rig evaluates every LOD bit for bit as the
// twin's at every level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CookedContentEachLevelKeepsItsUnitsAsTheEditorImage,
	"RigLogic5.DNA3.Cook.EachCookedContentLevelHoldsTheUnitsItKeepsAsTheEditorImageLeavesTheRestWithNoBytesAndItsRigEqualsItsTwins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CookedContentEachLevelKeepsItsUnitsAsTheEditorImage::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FOneDumpOnEveryPlatform Settings;
	const FAuthoredRig Rig = AuthorRigBeyondWhatItReads(*this, 2u);
	const ITargetPlatform* Running = GetRunningTargetPlatform();
	const ITargetPlatform* Game = GameTarget();
	UDNA3Asset* Source = Rig.Image.IsValid() ? ImportEager(Rig, 0, 255) : nullptr;
	if (!TestNotNull(TEXT("the running platform's target"), Running) || !TestNotNull(TEXT("a game's target of the running platform"), Game)
		|| !TestNotNull(TEXT("an asset takes the image"), Source))
	{
		return false;
	}
	TestTrue(TEXT("a new asset keeps what the rig reads on every platform"),
		Source->CookedContent.Default == static_cast<int32>(EDNA3CookedContent::Runtime) && Source->CookedContent.PerPlatform.IsEmpty());
	const FString GameKey = FDNA3AssetTestSeam::GetCookKey(FDNA3AssetTestSeam::GetCookKeyInputs(*Source, Game));
	TArray<uint8> TwinCooked;
	TArray<uint8> DefaultCooked;
	const bool bCooked = CookSave(*Source, TwinCooked, Running) && CookSave(*Source, DefaultCooked, Game);
	const TSharedPtr<const FDNA3ImageBulkData> TwinLayout = bCooked ? FDNA3AssetTestSeam::GetCookedLayout(*Source, Running) : nullptr;
	const TSharedPtr<const FDNA3ImageBulkData> DefaultLayout = bCooked ? FDNA3AssetTestSeam::GetCookedLayout(*Source, Game) : nullptr;
	const TOptional<TArray<uint8>> Whole = TwinLayout.IsValid() ? FDNA3AssetTestSeam::ReadWhole(TwinLayout.ToSharedRef()) : TOptional<TArray<uint8>>();
	if (!TestTrue(TEXT("the twin cooked for the editor's target holds every byte, and the default cooks for the game target"),
		Whole.IsSet() && TwinLayout->HoldsEveryByte() && DefaultLayout.IsValid()))
	{
		Source->MarkAsGarbage();
		return false;
	}
	const FNamedLevel Levels[] = {
		{EDNA3CookedContent::Runtime, TEXT("Runtime")},
		{EDNA3CookedContent::Everything, TEXT("Everything")},
	};
	TArray<UDNA3Asset*> InAGame;
	for (const FNamedLevel& Each : Levels)
	{
		Source->CookedContent.PerPlatform.Add(FName(*Game->IniPlatformName()), static_cast<int32>(Each.Level));
		TestTrue(FString::Printf(TEXT("%s: the game target's cook key is the default's"), Each.Name),
			FDNA3AssetTestSeam::GetCookKey(FDNA3AssetTestSeam::GetCookKeyInputs(*Source, Game)) == GameKey);
		TArray<uint8> GameCooked;
		const TSharedPtr<const FDNA3ImageBulkData> GameLayout = CookSave(*Source, GameCooked, Game) ? FDNA3AssetTestSeam::GetCookedLayout(*Source, Game) : nullptr;
		if (!TestTrue(FString::Printf(TEXT("%s: the cook for the game target saves its layout"), Each.Name), GameLayout.IsValid()))
		{
			continue;
		}
		bool bEachAsTheLevelSays = GameLayout->GetImageSize() == TwinLayout->GetImageSize();
		bool bGeometryKept = false;
		bool bSymmetryKept = false;
		int32 NumSeen = 0;
		for (const FUnitExtent& Extent : ExtentsOf(*Whole))
		{
			const bool bKept = IsKeptAt(Each.Level, Extent.Entry);
			const TOptional<FDNA3FoundRange> Found = GameLayout->FindRange(Extent.Offset);
			const TOptional<TArray<uint8>> Held = HeldBytesOf(*GameLayout, Extent.Offset, Extent.Entry.size);
			const TConstArrayView<uint8> Edited = TConstArrayView<uint8>(*Whole).Mid(static_cast<int32>(Extent.Offset), static_cast<int32>(Extent.Entry.size));
			bEachAsTheLevelSays = bEachAsTheLevelSays && Found.IsSet()
				&& (bKept ? Held.IsSet() && HoldSameBytes(*Held, Edited) : Found->Range->Payload == FDNA3StoredRange::NoBytes);
			const bool bGeometry = Extent.Entry.type == dna3::units::meshGeometry;
			const bool bSymmetry = Extent.Entry.type == dna3::units::jointSymmetry;
			NumSeen += (bGeometry ? 1 : 0) + (bSymmetry ? 1 : 0);
			bGeometryKept = bGeometryKept || (bGeometry && bKept && Held.IsSet());
			bSymmetryKept = bSymmetryKept || (bSymmetry && bKept && Held.IsSet());
		}
		TestTrue(FString::Printf(TEXT("%s: every unit the level keeps is held as the editor image's bytes, every other lies in a range with no bytes"), Each.Name), bEachAsTheLevelSays);
		TestTrue(FString::Printf(TEXT("%s: the mesh geometry and the joint symmetry are held at Everything alone"), Each.Name),
			NumSeen == 2 && bGeometryKept == (Each.Level == EDNA3CookedContent::Everything) && bSymmetryKept == (Each.Level == EDNA3CookedContent::Everything));
		TestTrue(FString::Printf(TEXT("%s: the layout holds the image's bytes but its ranges with no bytes, and every byte at Everything alone"), Each.Name),
			NumHeld(*GameLayout) == GameLayout->GetImageSize() - NumLeftOut(*GameLayout) && GameLayout->HoldsEveryByte() == (Each.Level == EDNA3CookedContent::Everything));
		if (Each.Level == EDNA3CookedContent::Runtime)
		{
			const TConstArrayView<FDNA3StoredRange> Ranges = GameLayout->GetRanges();
			const TConstArrayView<FDNA3StoredRange> ByDefault = DefaultLayout->GetRanges();
			bool bAsTheDefault = Ranges.Num() == ByDefault.Num() && NumHeld(*GameLayout) == NumHeld(*DefaultLayout);
			for (int32 Index = 0; bAsTheDefault && Index < Ranges.Num(); ++Index)
			{
				bAsTheDefault = Ranges[Index].ImageOffset == ByDefault[Index].ImageOffset && Ranges[Index].PayloadOffset == ByDefault[Index].PayloadOffset
					&& Ranges[Index].Payload == ByDefault[Index].Payload;
			}
			TestTrue(TEXT("Runtime: the layout is the default's"), bAsTheDefault);
		}
		TestTrue(FString::Printf(TEXT("%s: read as a game reads it, the package's rig evaluates every LOD bit for bit as its twin's"), Each.Name),
			RigsEvaluateAlike(TwinCooked, GameCooked, 2u, InAGame));
	}
	InAGame.Add(Source);
	for (UDNA3Asset* Each : InAGame)
	{
		Each->MarkAsGarbage();
	}
	return true;
}

// A cook for a game on a platform whose CookedContent keeps everything holds the geometry's units: a game's own fetch by the
// library's geometry filter, through the image the asset hands out, makes every geometry unit resident; nothing of the
// plugin's fetches one. The package's rig evaluates every LOD bit for bit as the twin's cooked for the editor's target.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CookedContentAGameFetchesTheGeometryItKeeps,
	"RigLogic5.DNA3.Cook.AGameFetchesTheGeometryItsPlatformsCookedContentKeepsThroughTheImageTheAssetHandsOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CookedContentAGameFetchesTheGeometryItKeeps::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FOneDumpOnEveryPlatform Settings;
	const FAuthoredRig Rig = AuthorRigBeyondWhatItReads(*this, 2u);
	const ITargetPlatform* Running = GetRunningTargetPlatform();
	const ITargetPlatform* Game = GameTarget();
	UDNA3Asset* Source = Rig.Image.IsValid() ? ImportEager(Rig, 0, 255) : nullptr;
	if (!TestNotNull(TEXT("the running platform's target"), Running) || !TestNotNull(TEXT("a game's target of the running platform"), Game)
		|| !TestNotNull(TEXT("an asset takes the image"), Source))
	{
		return false;
	}
	Source->CookedContent.PerPlatform.Add(FName(*Game->IniPlatformName()), static_cast<int32>(EDNA3CookedContent::Everything));
	TArray<uint8> TwinCooked;
	TArray<uint8> GameCooked;
	if (!TestTrue(TEXT("the two cooks save"), CookSave(*Source, TwinCooked, Running) && CookSave(*Source, GameCooked, Game)))
	{
		Source->MarkAsGarbage();
		return false;
	}
	bool bFetchedByAGame = false;
	UDNA3Asset* Fetching = nullptr;
	{
		const FStreamInEditor AsAGame;
		Fetching = LoadFrom(GameCooked, true);
		const TSharedPtr<FDNA3Image> Image = Fetching->GetImage();
		if (Image.IsValid() && Image->IsStreamed())
		{
			const n2io::UnitTypeFilter Geometry(dna3::filters::presets::geometry());
			FDNA3FetchLock Locked = Image->TryLockToFetch();
			const UE::Tasks::FTaskEvent Fetched(UE_SOURCE_LOCATION);
			Locked.ExpectFetch(Fetched).Fetch(&Geometry, Fetched);
			bFetchedByAGame = Fetched.IsCompleted() && Locked.Commit() == n2io::ReadResult::Status::Done;
			bool bTheMeshGeometry = false;
			for (const FUnitState& Unit : UnitsOf(Locked))
			{
				const bool bGeometry = Geometry.holdsType(Unit.Type);
				bTheMeshGeometry = bTheMeshGeometry || Unit.Type == dna3::units::meshGeometry;
				bFetchedByAGame = bFetchedByAGame && (!bGeometry || Unit.Status == n2io::UnitStatus::Ready);
			}
			bFetchedByAGame = bFetchedByAGame && bTheMeshGeometry;
		}
	}
	TestTrue(TEXT("read as a game reads it, a fetch by the library's geometry filter through the image the asset hands out makes every geometry unit resident, the mesh geometry among them"), bFetchedByAGame);
	TArray<UDNA3Asset*> InAGame;
	TestTrue(TEXT("read as a game reads it, the package's rig evaluates every LOD bit for bit as its twin's"), RigsEvaluateAlike(TwinCooked, GameCooked, 2u, InAGame));
	InAGame.Add(Source);
	InAGame.Add(Fetching);
	for (UDNA3Asset* Each : InAGame)
	{
		Each->MarkAsGarbage();
	}
	return true;
}

// Two game platforms of one asset at two levels, the running one at the default Runtime and the other at Everything,
// cook packages that differ by the left-out ranges alone: the same image length and carried configuration, every unit
// at bytes in the one keeping everything, and in the other every unit Runtime keeps at the same bytes, every other in a
// range with no bytes, holding exactly those ranges' bytes fewer; their rigs evaluate every LOD bit for bit alike.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5CookedContentTwoPlatformsAtTwoLevelsDifferByTheLeftOutRangesAlone,
	"RigLogic5.DNA3.Cook.TwoGamePlatformsAtTwoCookedContentLevelsCookPackagesThatDifferByTheLeftOutRangesAlone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FRL5CookedContentTwoPlatformsAtTwoLevelsDifferByTheLeftOutRangesAlone::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::LODLimitTests;

	const FOneDumpOnEveryPlatform Settings;
	const ITargetPlatform* Game = GameTarget();
	if (!TestNotNull(TEXT("a game's target of the running platform"), Game))
	{
		return false;
	}
	ITargetPlatform* const* Other = GetTargetPlatformManagerRef().GetTargetPlatforms().FindByPredicate([Game](const ITargetPlatform* Target)
	{
		return Target->RequiresCookedData() && Target->IniPlatformName() != Game->IniPlatformName();
	});
	if (Other == nullptr)
	{
		AddWarning(TEXT("skipped: the editor knows no game target of a second platform"));
		return true;
	}
	const FAuthoredRig Rig = AuthorRigBeyondWhatItReads(*this, 2u);
	UDNA3Asset* Source = Rig.Image.IsValid() ? ImportEager(Rig, 0, 255) : nullptr;
	if (!TestNotNull(TEXT("an asset takes the image"), Source))
	{
		return false;
	}
	Source->CookedContent.PerPlatform.Add(FName(*(*Other)->IniPlatformName()), static_cast<int32>(EDNA3CookedContent::Everything));
	TArray<uint8> RuntimeCooked;
	TArray<uint8> EverythingCooked;
	const bool bCooked = CookSave(*Source, RuntimeCooked, Game) && CookSave(*Source, EverythingCooked, *Other);
	const TSharedPtr<const FDNA3ImageBulkData> RuntimeLayout = bCooked ? FDNA3AssetTestSeam::GetCookedLayout(*Source, Game) : nullptr;
	const TSharedPtr<const FDNA3ImageBulkData> EverythingLayout = bCooked ? FDNA3AssetTestSeam::GetCookedLayout(*Source, *Other) : nullptr;
	if (!TestTrue(TEXT("the two cooks save, each its layout"), RuntimeLayout.IsValid() && EverythingLayout.IsValid()))
	{
		Source->MarkAsGarbage();
		return false;
	}
	const TOptional<TArray<uint8>> Whole = FDNA3AssetTestSeam::ReadWhole(EverythingLayout.ToSharedRef());
	bool bEachAsTheLevelsSay = Whole.IsSet() && EverythingLayout->HoldsEveryByte() && !RuntimeLayout->HoldsEveryByte()
		&& RuntimeLayout->GetImageSize() == EverythingLayout->GetImageSize();
	for (const FUnitExtent& Extent : Whole.IsSet() ? ExtentsOf(*Whole) : TArray<FUnitExtent>())
	{
		const TOptional<TArray<uint8>> InEverything = HeldBytesOf(*EverythingLayout, Extent.Offset, Extent.Entry.size);
		const TOptional<TArray<uint8>> InRuntime = HeldBytesOf(*RuntimeLayout, Extent.Offset, Extent.Entry.size);
		const TOptional<FDNA3FoundRange> Found = RuntimeLayout->FindRange(Extent.Offset);
		bEachAsTheLevelsSay = bEachAsTheLevelsSay && InEverything.IsSet() && Found.IsSet()
			&& (IsKeptAt(EDNA3CookedContent::Runtime, Extent.Entry) ? InRuntime.IsSet() && *InRuntime == *InEverything : Found->Range->Payload == FDNA3StoredRange::NoBytes);
	}
	TestTrue(TEXT("every unit lies at bytes in the package keeping everything; in the other, every unit Runtime keeps at the same bytes and every other in a range with no bytes"), bEachAsTheLevelsSay);
	TestTrue(TEXT("the package keeping everything holds every byte; the other exactly its left-out ranges' bytes fewer"),
		NumHeld(*EverythingLayout) == EverythingLayout->GetImageSize() && NumHeld(*RuntimeLayout) == RuntimeLayout->GetImageSize() - NumLeftOut(*RuntimeLayout)
		&& NumLeftOut(*RuntimeLayout) > 0);
	TArray<UDNA3Asset*> InAGame;
	const bool bEqual = RigsEvaluateAlike(RuntimeCooked, EverythingCooked, 2u, InAGame);
	TestTrue(TEXT("read as a game reads them, the two carry one configuration and their rigs evaluate every LOD bit for bit alike"),
		bEqual && !InAGame[0]->GetCookedConfiguration().IsEmpty() && InAGame[0]->GetCookedConfiguration() == InAGame[1]->GetCookedConfiguration());
	InAGame.Add(Source);
	for (UDNA3Asset* Each : InAGame)
	{
		Each->MarkAsGarbage();
	}
	return true;
}

#endif

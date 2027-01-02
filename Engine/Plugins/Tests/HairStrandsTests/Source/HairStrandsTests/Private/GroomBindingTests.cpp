// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "Engine/StaticMesh.h"
#include "GeometryCache.h"
#include "GroomAsset.h"
#include "GroomAssetCards.h"
#include "GroomBindingAsset.h"
#include "GroomBindingCompiler.h"
#include "GroomGolden.h"
#include "GroomResources.h"
#include "GroomTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HairStrandsInterface.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "ScopedTransaction.h"
#include "SkeletalMeshBuildData.h"
#include "Templates/Function.h"
#include "Tests/ScopedTestTransactionBuffer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::Groom::Test
{
	static int32 GetGuideCount(const UGroomAsset& Groom)
	{
		return int32(Groom.GetHairGroupsPlatformData()[0].Guides.BulkData.GetNumCurves());
	}

	/** Platform data, not resources: those need an RHI. */
	static bool HasCardsRoots(const UGroomBindingAsset& Binding, int32 CardsLODIndex)
	{
		const TArray<TArray<FHairStrandsRootBulkData>>& CardsRoots = Binding.GetHairGroupsPlatformData()[0].CardsRootBulkDatas;
		return CardsRoots.IsValidIndex(CardsLODIndex) && !CardsRoots[CardsLODIndex].IsEmpty();
	}

	/** LOD 0 strands, LOD 1 cards from CardsMesh. The binding builder reads the cards source (ImportedMesh) live, not the built cards LOD. */
	static UGroomAsset* CreateCardsGroom(UStaticMesh* CardsMesh, int32 CurveCount = 4)
	{
		TArray<int32> CurveVertexCounts;
		CurveVertexCounts.Init(4, CurveCount);
		return CreateGroomAsset(MakeHairDescription(CurveVertexCounts, MakeDDCSalt()), [CardsMesh](UGroomAsset& Groom)
		{
			TArray<FHairLODSettings>& LODs = Groom.GetHairGroupsLOD()[0].LODs;
			LODs.SetNum(2);
			LODs[1].GeometryType = EGroomGeometryType::Cards;
			FHairGroupsCardsSourceDescription& Desc = Groom.GetHairGroupsCards().AddDefaulted_GetRef();
			Desc.GroupIndex = 0;
			Desc.LODIndex = 1;
			Desc.ImportedMesh = CardsMesh;
		});
	}

	TEST_CLASS_WITH_FLAGS(Binding, "Editor.Groom", GroomReproTestFlags)
	{
		TStrongObjectPtr<UGroomAsset> Groom;
		TStrongObjectPtr<USkeletalMesh> Mesh;

		BEFORE_EACH()
		{
			Groom.Reset(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			Mesh.Reset(CreateSkeletalMesh(2));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			ASSERT_THAT(IsNotNull(Mesh.Get()));
			ASSERT_THAT(IsNotNull(Mesh->GetResourceForRendering(), TEXT("Test mesh has render data")));
		}

		// UE-411130: int32 -1 reaches FPointsSampler as SetNum(-1)
		TEST_METHOD(NegativeInterpolationPoints)
		{
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded, TEXT("Baseline build with default interpolation points")));
			ASSERT_THAT(IsTrue(BindingAsset->IsValid()));

			BindingAsset->SetNumInterpolationPoints(-1);
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) != EBuildOutcome::NotCompleted));
			ASSERT_THAT(IsFalse(BindingAsset->IsCompiling()));
		}

		// Collab Hub groom-68a: BeginCacheDerivedDatas returns on a failed mesh context init with the async property locks held, so the binding
		// reports IsCompiling() until the next successful build. Not proven to be the UE-386691 cook deadlock.
		TEST_METHOD(FailedBuildReleasesLocks)
		{
			USkeletalMesh* EmptyMesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), EmptyMesh);

			TestRunner->AddExpectedError(TEXT("has no render data"), EAutomationExpectedErrorFlags::Contains, 1);
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Failed));
			ASSERT_THAT(IsFalse(BindingAsset->IsCompiling(), TEXT("Async property locks released")));

			BindingAsset->SetTargetSkeletalMesh(Mesh.Get());
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			ASSERT_THAT(IsTrue(BindingAsset->IsValid()));
		}

		// RBF must be off without samples: the GPU RBF reads 4 polynomial weights whose buffer is not allocated at SampleCount 0
		TEST_METHOD(ZeroInterpolationPointsHasNoRBFSamples)
		{
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			const FHairStrandsRestRootResource* SimRoot = BindingAsset->GetHairGroupResources()[0].SimRootResources;
			ASSERT_THAT(IsTrue(SimRoot && SimRoot->HasAnyRBFSamples(), TEXT("Default interpolation points produce samples")));

			BindingAsset->SetNumInterpolationPoints(0);
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			SimRoot = BindingAsset->GetHairGroupResources()[0].SimRootResources;
			ASSERT_THAT(IsNotNull(SimRoot));
			ASSERT_THAT(IsFalse(SimRoot->HasAnyRBFSamples()));
		}

		// Build() calls Reset(), which drops the platform data but keeps CachedDerivedDataKey: the unchanged key then skips the rebuild,
		// leaving a valid binding with no roots and no resources
		TEST_METHOD(RebuildSameInputs)
		{
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			ASSERT_THAT(AreEqual(BindingAsset->GetGroupInfos()[0].SimRootCount, GetGuideCount(*Groom)));
			ASSERT_THAT(IsNotNull(BindingAsset->GetHairGroupResources().IsEmpty() ? nullptr : BindingAsset->GetHairGroupResources()[0].SimRootResources));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Groom.Get(), BindingAsset, false)));
		}

		// UpdateGroomBindingAssetInfos reads root counts from mesh LOD 0, which is left empty when the target min LOD is above 0:
		// counts read 0, so IsCompatible(groom) fails and components drop the binding
		TEST_METHOD(MinLODGroupInfos)
		{
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			BindingAsset->SetTargetMeshRequestedMinLOD(1);
			ASSERT_THAT(IsTrue(BuildBinding(BindingAsset) == EBuildOutcome::Succeeded));
			ASSERT_THAT(AreEqual(BindingAsset->GetGroupInfos()[0].SimRootCount, GetGuideCount(*Groom)));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Groom.Get(), BindingAsset, false)));
		}

		// UE-409888: the async builder read the cards source twice, at root init and at projection. A source set in between was projected into
		// root data never initialized: check(MeshLODCount == OutRootData.Num()). Timing based: the write sweeps the build duration.
		TEST_METHOD(CardsSourceSetDuringAsyncBuild)
		{
			if (!IsHairStrandsEnabled(EHairStrandsShaderType::Cards))
			{
				TestRunner->AddWarning(TEXT("Skipped: cards disabled by r.HairStrands.Cards"));
				return;
			}
			ON_SCOPE_EXIT { FGroomBindingCompilingManager::Get().FinishAllCompilation(); };
			FScopedCVar<int32> AsyncCompilation(TEXT("Editor.AsyncGroomBindingCompilation"), 1, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("Editor.AsyncGroomBindingCompilation"), 1)));
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Streaming"), 0), TEXT("Streaming forces sync binding builds")));

			// Many strands on a mesh wide enough to hold them: the strands projection between the two reads widens the window
			FTestGridMesh Grid;
			Grid.Extent = 4096.0f;
			const TStrongObjectPtr<USkeletalMesh> WideMesh(CreateSkeletalMesh(2, Grid));
			const TStrongObjectPtr<UStaticMesh> CardsMesh(CreateStaticMesh());
			const TStrongObjectPtr<UGroomAsset> CardsGroom(CreateCardsGroom(CardsMesh.Get(), 4096));
			ASSERT_THAT(IsTrue(WideMesh && CardsMesh && CardsGroom));
			ASSERT_THAT(IsTrue(CardsGroom->GetHairGroupsPlatformData()[0].Cards.IsValid(1), TEXT("Cards LOD 1 built")));

			UGroomBindingAsset* Binding = CreateBinding(CardsGroom.Get(), WideMesh.Get());
			const double StartSeconds = FPlatformTime::Seconds();
			ASSERT_THAT(IsTrue(BuildBinding(Binding) == EBuildOutcome::Succeeded));
			const double BuildSeconds = FPlatformTime::Seconds() - StartSeconds;

			TObjectPtr<UStaticMesh>& Source = CardsGroom->GetHairGroupsCards()[0].ImportedMesh;
			int32 StepsWithCardsRoots = 0;
			constexpr int32 StepCount = 32;
			for (int32 Step = 0; Step < StepCount; ++Step)
			{
				Source = nullptr;
				// New key per step, baseline's 100 included: an unchanged one skips the build
				Binding->SetNumInterpolationPoints(101 + Step);
				Binding->Build(FOnGroomBindingAssetBuildCompleteNative());
				ASSERT_THAT(IsTrue(Binding->IsCompiling(), TEXT("Async build in flight")));
				const double WriteSeconds = FPlatformTime::Seconds() + BuildSeconds * Step / StepCount;
				while (FPlatformTime::Seconds() < WriteSeconds)
				{
					FPlatformProcess::Yield();
				}
				// Unsynchronized, as the pipeline regenerating cards meshes writes it
				Source = CardsMesh.Get();
				FGroomBindingCompilingManager::Get().FinishCompilation({ Binding });
				ASSERT_THAT(IsTrue(Binding->IsValid(), FString::Printf(TEXT("Step %d"), Step)));
				StepsWithCardsRoots += HasCardsRoots(*Binding, 1) ? 1 : 0;
			}
			// Both outcomes seen: the sweep crossed the init read
			ASSERT_THAT(IsTrue(StepsWithCardsRoots > 0 && StepsWithCardsRoots < StepCount, FString::Printf(TEXT("%d/%d steps with cards roots"), StepsWithCardsRoots, StepCount)));
		}
	};

	/**
	 * A rebuild whose key equals CachedDerivedDataKey is skipped (GroomBindingAsset.cpp ExecuteCacheDerivedDatas), and a fresh binding with that key
	 * reads the DDC: any build input missing from the key serves a stale binding.
	 */
	TEST_CLASS_WITH_FLAGS(BindingBuild, "Editor.Groom", GroomTestFlags)
	{
		TStrongObjectPtr<UGroomAsset> Groom;
		TStrongObjectPtr<USkeletalMesh> Mesh;

		BEFORE_EACH()
		{
			Groom.Reset(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			Mesh.Reset(CreateSkeletalMesh(2));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			ASSERT_THAT(IsNotNull(Mesh.Get()));
			ASSERT_THAT(IsTrue(IsHairStrandsBindingEnable(), TEXT("IsCompatible passes everything with binding disabled")));
			ASSERT_THAT(IsTrue(IsHairStrandsEnabled(EHairStrandsShaderType::Strands), TEXT("Strands roots are built and compared")));
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("r.HairStrands.Log.BindingBuilderWarning"), 1), TEXT("Matching-material fallback warning is expected")));
		}

		UGroomBindingAsset* CreateBuiltBinding(USkeletalMesh* SourceMesh = nullptr)
		{
			UGroomBindingAsset* Binding = CreateBinding(Groom.Get(), Mesh.Get());
			Binding->SetSourceSkeletalMesh(SourceMesh);
			return BuildBinding(Binding) == EBuildOutcome::Succeeded ? Binding : nullptr;
		}

		/** Before: key read ahead of the mutation, as a mutation may already rebuild the binding through its delegates. */
		void CheckRebuildChangesKey(UGroomBindingAsset& Binding, const TArray<FString>& Before, const TCHAR* Input)
		{
			ASSERT_THAT(IsTrue(BuildBinding(&Binding) == EBuildOutcome::Succeeded, Input));
			ASSERT_THAT(IsTrue(Binding.CachedDerivedDataKey != Before, FString::Printf(TEXT("Key ignores %s"), Input)));
		}

		TOptional<FScopedCVar<int32>> AsyncBuilds;

		AFTER_EACH()
		{
			// A failed assert can leave a build in flight: its log would land in the next test, and GC could free the binding under it
			FGroomBindingCompilingManager::Get().FinishAllCompilation();
			AsyncBuilds.Reset();
		}

		bool EnableAsyncBuilds()
		{
			AsyncBuilds.Emplace(TEXT("Editor.AsyncGroomBindingCompilation"), 1, CVarTag);
			return Assert.IsTrue(HasCVarValue(TEXT("Editor.AsyncGroomBindingCompilation"), 1))
				&& Assert.IsTrue(HasCVarValue(TEXT("r.HairStrands.Streaming"), 0), TEXT("Streaming forces sync binding builds"));
		}

		bool StartAsyncBuild(UGroomBindingAsset& Binding)
		{
			Binding.Build(FOnGroomBindingAssetBuildCompleteNative());
			return Assert.IsTrue(Binding.IsCompiling(), TEXT("Async build in flight"));
		}

		static FProperty* FindBindingProperty(const TCHAR* Name)
		{
			return FindFProperty<FProperty>(UGroomBindingAsset::StaticClass(), Name);
		}

		/** PreEditChange waits for the in-flight build: a test groom builds in milliseconds, so this trips on a wait on unrelated work. A hang is left to the job timeout. */
		static constexpr double MaxEditStallSeconds = 5.0;

		/** Source set, so SourceMeshRequestedLOD reaches the key. Not transactional: Modify would serialize, and Serialize finishes the build even without PreEditChange. */
		UGroomBindingAsset* CreateEditBinding()
		{
			UGroomBindingAsset* Binding = CreateBinding(Groom.Get(), Mesh.Get());
			Binding->SetSourceSkeletalMesh(Mesh.Get());
			return Binding;
		}

		/** False if the build is still in flight: a write would race it. Without the PreEditChange fix, this is the check that fails. */
		bool TimedPreEditChange(UGroomBindingAsset& Binding, FProperty* Property)
		{
			const double StartSeconds = FPlatformTime::Seconds();
			Binding.PreEditChange(Property);
			const double StallSeconds = FPlatformTime::Seconds() - StartSeconds;
			const bool bFinished = Assert.IsFalse(Binding.IsCompiling(), TEXT("PreEditChange finishes the in-flight build"));
			return Assert.IsTrue(StallSeconds < MaxEditStallSeconds, FString::Printf(TEXT("PreEditChange stalled %.2fs"), StallSeconds)) && bFinished;
		}

		/** Direct write, as the Details panel and Python set_editor_property do. Value in text form, e.g. an object path. */
		bool WriteProperty(UGroomBindingAsset& Binding, FProperty* Property, const FString& Value)
		{
			return Assert.IsNotNull(Property->ImportText_InContainer(*Value, &Binding, &Binding, PPF_None), *Value);
		}

		static void PostEditChange(UGroomBindingAsset& Binding, FProperty* Property, EPropertyChangeType::Type ChangeType = EPropertyChangeType::ValueSet)
		{
			FPropertyChangedEvent Event(Property, ChangeType);
			Binding.PostEditChangeProperty(Event);
		}

		bool EditProperty(UGroomBindingAsset& Binding, FProperty* Property, const FString& Value, EPropertyChangeType::Type ChangeType = EPropertyChangeType::ValueSet)
		{
			if (!TimedPreEditChange(Binding, Property) || !WriteProperty(Binding, Property, Value))
			{
				return false;
			}
			PostEditChange(Binding, Property, ChangeType);
			return true;
		}

		/**
		 * Binding built from its current inputs: data matches an in-memory build, key matches a fresh binding with the same edit, if any.
		 * The fresh binding builds last: first, its DDC entry would stand in for the binding's own build. The key only catches a missing rebuild.
		 */
		void CheckBuiltAs(UGroomBindingAsset& Binding, FProperty* Property = nullptr, const FString& Value = FString())
		{
			FGroomBindingCompilingManager::Get().FinishCompilation({ &Binding });
			ASSERT_THAT(IsTrue(Binding.IsValid()));
			CheckBindingAssetMatchesBuild(*TestRunner, Binding);
			UGroomBindingAsset* Reference = CreateEditBinding();
			ASSERT_THAT(IsTrue(!Property || WriteProperty(*Reference, Property, Value)));
			ASSERT_THAT(IsTrue(BuildBinding(Reference) == EBuildOutcome::Succeeded));
			ASSERT_THAT(IsTrue(Binding.CachedDerivedDataKey == Reference->CachedDerivedDataKey, TEXT("Built from the edited inputs")));
			ASSERT_THAT(AreEqual(Binding.GetGroupInfos().Num(), Reference->GetGroupInfos().Num()));
			for (int32 GroupIndex = 0; GroupIndex < Binding.GetGroupInfos().Num(); ++GroupIndex)
			{
				const FGoomBindingGroupInfo& Actual = Binding.GetGroupInfos()[GroupIndex];
				const FGoomBindingGroupInfo& Expected = Reference->GetGroupInfos()[GroupIndex];
				ASSERT_THAT(IsTrue(Actual.RenRootCount == Expected.RenRootCount && Actual.RenLODCount == Expected.RenLODCount
					&& Actual.SimRootCount == Expected.SimRootCount && Actual.SimLODCount == Expected.SimLODCount, TEXT("GroupInfos rebuilt")));
			}
		}

		TEST_METHOD(KeyCompleteness)
		{
			// New UPROPERTYs must be classified here
			const TSet<FString> KeyInputs = { TEXT("Groom"), TEXT("SourceSkeletalMesh"), TEXT("SourceMeshRequestedLOD"), TEXT("TargetSkeletalMesh"),
				TEXT("TargetMeshRequestedMinLOD"), TEXT("NumInterpolationPoints"), TEXT("MatchingSection"), TEXT("TargetBindingAttribute") };
			const TSet<FString> GeometryCacheInputs = { TEXT("GroomBindingType"), TEXT("SourceGeometryCache"), TEXT("TargetGeometryCache") }; // GeometryCacheTarget
			const TSet<FString> Outputs = { TEXT("SourceMeshUsedLOD"), TEXT("TargetMeshUsedMinLOD"), TEXT("GroupInfos"), TEXT("ThumbnailInfo") };
			for (TFieldIterator<FProperty> It(UGroomBindingAsset::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				const FString Name = It->GetName();
				ASSERT_THAT(IsTrue(KeyInputs.Contains(Name) || GeometryCacheInputs.Contains(Name) || Outputs.Contains(Name), FString::Printf(TEXT("Unclassified UPROPERTY %s"), *Name)));
			}

			// Mutated in sequence: a requested LOD only reaches the key once its mesh is set
			UGroomBindingAsset* Binding = CreateBuiltBinding();
			ASSERT_THAT(IsNotNull(Binding));
			const TStrongObjectPtr<UGroomAsset> OtherGroom(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			const TStrongObjectPtr<USkeletalMesh> SourceMesh(CreateSkeletalMesh(2));
			const TStrongObjectPtr<USkeletalMesh> TargetMesh(CreateSkeletalMesh(2));
			UGroomAsset* NewGroom = OtherGroom.Get();
			USkeletalMesh* NewSource = SourceMesh.Get();
			USkeletalMesh* NewTarget = TargetMesh.Get();
			const TPair<const TCHAR*, TFunction<void()>> Mutations[] =
			{
				{ TEXT("Groom"), [Binding, NewGroom]() { Binding->SetGroom(NewGroom); } },
				{ TEXT("SourceSkeletalMesh"), [Binding, NewSource]() { Binding->SetSourceSkeletalMesh(NewSource); } },
				{ TEXT("SourceMeshRequestedLOD"), [Binding]() { Binding->SetSourceMeshRequestedLOD(1); } },
				{ TEXT("TargetSkeletalMesh"), [Binding, NewTarget]() { Binding->SetTargetSkeletalMesh(NewTarget); } },
				{ TEXT("TargetMeshRequestedMinLOD"), [Binding]() { Binding->SetTargetMeshRequestedMinLOD(1); } },
				{ TEXT("NumInterpolationPoints"), [Binding]() { Binding->SetNumInterpolationPoints(32); } },
				{ TEXT("MatchingSection"), [Binding]() { Binding->SetMatchingSection(1); } },
				{ TEXT("TargetBindingAttribute"), [Binding]() { Binding->SetTargetBindingAttribute(TEXT("HairStrandsTestsAttribute")); } },
				{ TEXT("Source mesh DDC key"), [NewSource]() { NewSource->InvalidateDeriveDataCacheGUID(); } },
				{ TEXT("Target mesh DDC key"), [NewTarget]() { NewTarget->InvalidateDeriveDataCacheGUID(); } },
				{ TEXT("Groom DDC key"), [NewGroom]()
				{
					NewGroom->GetHairGroupsInterpolation()[0].InterpolationSettings.HairToGuideDensity = 0.5f;
					NewGroom->CacheDerivedDatas();
				} },
			};
			TestRunner->AddExpectedError(TEXT("will not respect the requested 'Matching material'"), EAutomationExpectedErrorFlags::Contains, 0);
			int32 NumMutatedInputs = 0;
			for (const TPair<const TCHAR*, TFunction<void()>>& Mutation : Mutations)
			{
				NumMutatedInputs += KeyInputs.Contains(Mutation.Key) ? 1 : 0;
				const TArray<FString> Before = Binding->CachedDerivedDataKey;
				Mutation.Value();
				CheckRebuildChangesKey(*Binding, Before, Mutation.Key);
			}
			ASSERT_THAT(AreEqual(NumMutatedInputs, KeyInputs.Num(), TEXT("Every key input is mutated")));
		}

		TEST_METHOD(SourceEqualsTarget)
		{
			UGroomBindingAsset* Direct = CreateBuiltBinding();
			UGroomBindingAsset* Transferred = CreateBuiltBinding(Mesh.Get());
			ASSERT_THAT(IsNotNull(Direct));
			ASSERT_THAT(IsNotNull(Transferred));
			CheckBindingBuildsMatch(*TestRunner, *Direct, *Transferred);
		}

		// Root counts at min LOD > 0: Binding.MinLODGroupInfos
		TEST_METHOD(LODClamp)
		{
			UGroomBindingAsset* Binding = CreateBinding(Groom.Get(), Mesh.Get());
			Binding->SetSourceSkeletalMesh(Mesh.Get());
			Binding->SetSourceMeshRequestedLOD(5);
			Binding->SetTargetMeshRequestedMinLOD(5);
			ASSERT_THAT(IsTrue(BuildBinding(Binding) == EBuildOutcome::Succeeded));
			ASSERT_THAT(AreEqual(Binding->GetSourceMeshUsedLOD(), 1));
			ASSERT_THAT(AreEqual(Binding->GetTargetMeshUsedMinLOD(), 1));
			ASSERT_THAT(AreEqual(Binding->GetGroupInfos()[0].SimLODCount, 2, TEXT("One root LOD per mesh LOD, min LOD included")));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Mesh.Get(), Binding, false)));
		}

		TEST_METHOD(IsCompatibleMismatch)
		{
			const UGroomBindingAsset* Binding = CreateBuiltBinding();
			ASSERT_THAT(IsNotNull(Binding));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsBindingAssetValid(Binding, false, false)));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Mesh.Get(), Binding, false)));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Groom.Get(), Binding, false)));

			const TStrongObjectPtr<USkeletalMesh> OtherLODCount(CreateSkeletalMesh(3));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsCompatible(OtherLODCount.Get(), Binding, false), TEXT("Mesh LOD count")));

			// Transient grooms share an invalid PrimaryAssetId, so the curve count check is the one that fires
			const TStrongObjectPtr<UGroomAsset> OtherCurveCount(CreateGroomAsset(MakeHairDescription({ 4, 4, 4 }, MakeDDCSalt())));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsCompatible(OtherCurveCount.Get(), Binding, false), TEXT("Groom curve count")));

			const TStrongObjectPtr<UGeometryCache> Cache(CreateGeometryCache(1));
			ASSERT_THAT(IsNotNull(Cache.Get()));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsCompatible(Cache.Get(), Binding, false), TEXT("Binding type")));

			const UGroomBindingAsset* NoTarget = CreateBinding(Groom.Get(), nullptr);
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsCompatible(Mesh.Get(), NoTarget, false), TEXT("No target")));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsBindingAssetValid(NoTarget, false, false), TEXT("Never built")));
		}

		TEST_METHOD(MatchingSectionFallback)
		{
			const TStrongObjectPtr<USkeletalMesh> SourceMesh(CreateSkeletalMesh(2));
			UGroomBindingAsset* Reference = CreateBuiltBinding(SourceMesh.Get());
			ASSERT_THAT(IsNotNull(Reference));

			// Section 3 does not exist: source, target and RBF sampling fall back to section 0
			UGroomBindingAsset* Binding = CreateBinding(Groom.Get(), Mesh.Get());
			Binding->SetSourceSkeletalMesh(SourceMesh.Get());
			Binding->SetMatchingSection(3);
			TestRunner->AddExpectedError(TEXT("will not respect the requested 'Matching material'"), EAutomationExpectedErrorFlags::Contains, 0);
			ASSERT_THAT(IsTrue(BuildBinding(Binding) == EBuildOutcome::Succeeded));
			CheckBindingBuildsMatch(*TestRunner, *Reference, *Binding);
		}

		// An attribute no mesh LOD has is ignored: no transfer, same roots as NAME_None
		TEST_METHOD(UnknownBindingAttribute)
		{
			UGroomBindingAsset* Reference = CreateBuiltBinding();
			ASSERT_THAT(IsNotNull(Reference));
			UGroomBindingAsset* Binding = CreateBinding(Groom.Get(), Mesh.Get());
			Binding->SetTargetBindingAttribute(TEXT("HairStrandsTestsAttribute"));
			ASSERT_THAT(IsTrue(BuildBinding(Binding) == EBuildOutcome::Succeeded));
			CheckBindingBuildsMatch(*TestRunner, *Reference, *Binding);
		}

		TEST_METHOD(AsyncMatchesSync)
		{
			for (const int32 Async : { 1, 0 })
			{
				FScopedCVar<int32> AsyncCompilation(TEXT("Editor.AsyncGroomBindingCompilation"), Async, CVarTag);
				ASSERT_THAT(IsTrue(HasCVarValue(TEXT("Editor.AsyncGroomBindingCompilation"), Async)));
				// Own salted groom per mode: a shared key would let the second build read the first one's DDC entry
				const TStrongObjectPtr<UGroomAsset> ModeGroom(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
				ASSERT_THAT(IsNotNull(ModeGroom.Get()));
				UGroomBindingAsset* Binding = CreateBinding(ModeGroom.Get(), Mesh.Get());
				bool bWasCompiling = false;
				ASSERT_THAT(IsTrue(BuildBinding(Binding, &bWasCompiling) == EBuildOutcome::Succeeded));
				// r.HairStrands.Streaming forces a sync build
				ASSERT_THAT(AreEqual(bWasCompiling, Async == 1, TEXT("Requested compilation mode is used")));
				CheckBindingAssetMatchesBuild(*TestRunner, *Binding);
			}
		}

		// UE-396518: editor/Python edits write the property directly. Groom set first starts an async build without a target (min LOD INDEX_NONE);
		// a target written while it runs was read by that build: BuildGroupPlatformData index -1.
		TEST_METHOD(EditTargetDuringAsyncBuild)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			UGroomBindingAsset* Binding = CreateBinding(Groom.Get(), nullptr);
			TestRunner->AddExpectedError(TEXT("has no valid skel./geom cache. target"), EAutomationExpectedErrorFlags::Contains, 1);
			TestRunner->AddExpectedError(TEXT("couldn't be built"), EAutomationExpectedErrorFlags::Contains, 1);

			FObjectProperty* GroomProperty = FindFProperty<FObjectProperty>(UGroomBindingAsset::StaticClass(), TEXT("Groom"));
			FObjectProperty* TargetProperty = FindFProperty<FObjectProperty>(UGroomBindingAsset::StaticClass(), TEXT("TargetSkeletalMesh"));
			ASSERT_THAT(IsNotNull(GroomProperty));
			ASSERT_THAT(IsNotNull(TargetProperty));
			FPropertyChangedEvent GroomEvent(GroomProperty);
			Binding->PostEditChangeProperty(GroomEvent);
			ASSERT_THAT(IsTrue(Binding->IsCompiling(), TEXT("Async build without target in flight")));

			Binding->PreEditChange(TargetProperty);
			ASSERT_THAT(IsFalse(Binding->IsCompiling(), TEXT("PreEditChange finishes the in-flight build")));
			ASSERT_THAT(IsFalse(Binding->IsValid(), TEXT("The no-target build completed before the write")));
			TargetProperty->SetObjectPropertyValue_InContainer(Binding, Mesh.Get());
			FPropertyChangedEvent TargetEvent(TargetProperty);
			Binding->PostEditChangeProperty(TargetEvent);
			FGroomBindingCompilingManager::Get().FinishCompilation({ Binding });

			ASSERT_THAT(IsTrue(Binding->IsValid()));
			ASSERT_THAT(AreEqual(Binding->GetGroupInfos()[0].SimRootCount, GetGuideCount(*Groom)));
		}

		TEST_METHOD(EditDuringAsyncBuild)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			// Curve and LOD counts differ: a same-shape asset would build the same data
			const TStrongObjectPtr<UGroomAsset> OtherGroom(CreateGroomAsset(MakeHairDescription({ 4, 4, 4 }, MakeDDCSalt())));
			const TStrongObjectPtr<USkeletalMesh> OtherMesh(CreateSkeletalMesh(3));
			ASSERT_THAT(IsNotNull(OtherGroom.Get()));
			ASSERT_THAT(IsNotNull(OtherMesh.Get()));
			const TMap<FString, FString> Edits =
			{
				{ TEXT("Groom"), OtherGroom->GetPathName() },
				{ TEXT("SourceSkeletalMesh"), OtherMesh->GetPathName() },
				{ TEXT("SourceMeshRequestedLOD"), TEXT("1") },
				{ TEXT("TargetSkeletalMesh"), OtherMesh->GetPathName() },
				{ TEXT("TargetMeshRequestedMinLOD"), TEXT("1") },
				// Unknown attribute: same roots (UnknownBindingAttribute), only the key tells
				{ TEXT("TargetBindingAttribute"), TEXT("HairStrandsTestsAttribute") },
				// Build output the worker writes too: a write-write race; the rebuild overwrites it
				{ TEXT("GroupInfos"), TEXT("((RenRootCount=1,RenLODCount=1,SimRootCount=1,SimLODCount=1))") },
			};
			// New editable UPROPERTYs must be covered here
			for (TFieldIterator<FProperty> It(UGroomBindingAsset::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				const bool bEditable = It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_EditConst);
				ASSERT_THAT(IsTrue(!bEditable || Edits.Contains(It->GetName()), FString::Printf(TEXT("Uncovered editable UPROPERTY %s"), *It->GetName())));
			}

			for (const TPair<FString, FString>& Edit : Edits)
			{
				FProperty* Property = FindBindingProperty(*Edit.Key);
				UGroomBindingAsset* Binding = CreateEditBinding();
				ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
				ASSERT_THAT(IsTrue(EditProperty(*Binding, Property, Edit.Value), *Edit.Key));
				CheckBuiltAs(*Binding, Property, Edit.Value);
			}
		}

		// Multi-select Details edit: PreEditChange on every object, then the writes, then PostEditChangeProperty on every object
		TEST_METHOD(MultiBindingEditDuringAsyncBuild)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			const TStrongObjectPtr<USkeletalMesh> OtherMesh(CreateSkeletalMesh(3));
			ASSERT_THAT(IsNotNull(OtherMesh.Get()));
			FProperty* Property = FindBindingProperty(TEXT("TargetSkeletalMesh"));
			const FString Value = OtherMesh->GetPathName();
			UGroomBindingAsset* Bindings[] = { CreateEditBinding(), CreateEditBinding() };
			for (UGroomBindingAsset* Binding : Bindings)
			{
				ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
			}
			for (UGroomBindingAsset* Binding : Bindings)
			{
				ASSERT_THAT(IsTrue(TimedPreEditChange(*Binding, Property)));
			}
			for (UGroomBindingAsset* Binding : Bindings)
			{
				ASSERT_THAT(IsTrue(WriteProperty(*Binding, Property, Value)));
			}
			for (UGroomBindingAsset* Binding : Bindings)
			{
				PostEditChange(*Binding, Property);
			}
			for (UGroomBindingAsset* Binding : Bindings)
			{
				CheckBuiltAs(*Binding, Property, Value);
			}
		}

		// Slider drag: each value change calls PreEditChange (PropertyHandleImpl.cpp) and starts a rebuild the next change waits for
		TEST_METHOD(InteractiveEditDuringAsyncBuild)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			FProperty* Property = FindBindingProperty(TEXT("TargetMeshRequestedMinLOD"));
			UGroomBindingAsset* Binding = CreateEditBinding();
			ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
			for (const TCHAR* Value : { TEXT("1"), TEXT("0"), TEXT("1") })
			{
				ASSERT_THAT(IsTrue(EditProperty(*Binding, Property, Value, EPropertyChangeType::Interactive)));
				ASSERT_THAT(IsTrue(Binding->IsCompiling(), TEXT("Interactive change rebuilds")));
			}
			ASSERT_THAT(IsTrue(EditProperty(*Binding, Property, TEXT("1"))));
			CheckBuiltAs(*Binding, Property, TEXT("1"));
		}

		// Undo/redo while a build is in flight: PreEditUndo calls PreEditChange(nullptr). Passes without the fix too: under a transaction, Serialize finishes the build.
		TEST_METHOD(UndoRedoDuringAsyncBuild)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			ASSERT_THAT(IsNotNull(GEditor));
			const FScopedTestTransactionBuffer TransactionBuffer;
			ASSERT_THAT(IsTrue(TransactionBuffer.IsActive()));
			UTransactor& Trans = TransactionBuffer.GetBuffer();
			const TStrongObjectPtr<USkeletalMesh> OtherMesh(CreateSkeletalMesh(3));
			ASSERT_THAT(IsNotNull(OtherMesh.Get()));
			FProperty* Property = FindBindingProperty(TEXT("TargetSkeletalMesh"));
			const FString Value = OtherMesh->GetPathName();
			UGroomBindingAsset* Binding = CreateEditBinding();
			ASSERT_THAT(IsTrue(BuildBinding(Binding) == EBuildOutcome::Succeeded));
			Binding->SetFlags(RF_Transactional);
			const FText Title = INVTEXT("HairStrandsTests.UndoRedoDuringAsyncBuild");
			{
				FScopedTransaction Transaction(Title);
				ASSERT_THAT(IsTrue(EditProperty(*Binding, Property, Value)));
			}
			ASSERT_THAT(IsTrue(Trans.GetUndoContext().Title.EqualTo(Title), TEXT("Test transaction recorded")));
			ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
			// Buffer, not GEditor->UndoTransaction: that commits pending UI edits first
			ASSERT_THAT(IsTrue(Trans.Undo()));
			CheckBuiltAs(*Binding);

			ASSERT_THAT(IsTrue(Trans.GetRedoContext().Title.EqualTo(Title)));
			ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
			ASSERT_THAT(IsTrue(Trans.Redo()));
			CheckBuiltAs(*Binding, Property, Value);
		}

		// BeginCacheDerivedDatas returns early without a groom
		TEST_METHOD(NullGroomDuringAsyncBuild)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			FProperty* Property = FindBindingProperty(TEXT("Groom"));
			UGroomBindingAsset* Binding = CreateEditBinding();
			ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
			ASSERT_THAT(IsTrue(EditProperty(*Binding, Property, TEXT("None"))));
			ASSERT_THAT(IsTrue(EditProperty(*Binding, Property, Groom->GetPathName())));
			CheckBuiltAs(*Binding);
		}

		// Cancelled edit: PreEditChange without a write or PostEditChangeProperty
		TEST_METHOD(PreEditWithoutPostEdit)
		{
			ASSERT_THAT(IsTrue(EnableAsyncBuilds()));
			UGroomBindingAsset* Binding = CreateEditBinding();
			ASSERT_THAT(IsTrue(StartAsyncBuild(*Binding)));
			ASSERT_THAT(IsTrue(TimedPreEditChange(*Binding, FindBindingProperty(TEXT("TargetSkeletalMesh")))));
			CheckBuiltAs(*Binding);
		}

		// Editor path: PostEditChangeProperty broadcasts, the binding rebuilds through its delegates without an explicit Build
		TEST_METHOD(InvalidateOnGroomEdit)
		{
			UGroomBindingAsset* Binding = CreateBuiltBinding();
			ASSERT_THAT(IsNotNull(Binding));
			const int32 GuidesBefore = Binding->GetGroupInfos()[0].SimRootCount;

			// No imported guides: guides are generated from density
			Groom->GetHairGroupsInterpolation()[0].InterpolationSettings.HairToGuideDensity = 0.5f;
			FPropertyChangedEvent Event(FindFProperty<FProperty>(FHairInterpolationSettings::StaticStruct(), GET_MEMBER_NAME_CHECKED(FHairInterpolationSettings, HairToGuideDensity)));
			Groom->PostEditChangeProperty(Event);
			FGroomBindingCompilingManager::Get().FinishCompilation({ Binding });

			const int32 GroomGuides = GetGuideCount(*Groom);
			ASSERT_THAT(IsTrue(GroomGuides != GuidesBefore, TEXT("Edit changes the guide count")));
			ASSERT_THAT(AreEqual(Binding->GetGroupInfos()[0].SimRootCount, GroomGuides));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Groom.Get(), Binding, false)));
		}

		TEST_METHOD(InvalidateOnMeshEdit)
		{
			UGroomBindingAsset* Binding = CreateBuiltBinding();
			ASSERT_THAT(IsNotNull(Binding));
			const TArray<FString> Before = Binding->CachedDerivedDataKey;

			FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(0);
			LODInfo->BuildSettings.bUseFullPrecisionUVs = !LODInfo->BuildSettings.bUseFullPrecisionUVs;
			Mesh->PostEditChange();
			FGroomBindingCompilingManager::Get().FinishCompilation({ Binding });

			ASSERT_THAT(IsTrue(Binding->IsValid()));
			ASSERT_THAT(IsTrue(Binding->CachedDerivedDataKey != Before, TEXT("Rebuilt on OnPostMeshCached")));
		}

		// A built cards LOD without a readable source has no roots; with one, its roots are projected
		TEST_METHOD(CardsRoots)
		{
			if (!IsHairStrandsEnabled(EHairStrandsShaderType::Cards))
			{
				TestRunner->AddWarning(TEXT("Skipped: cards disabled by r.HairStrands.Cards"));
				return;
			}
			const TStrongObjectPtr<UStaticMesh> CardsMesh(CreateStaticMesh());
			ASSERT_THAT(IsNotNull(CardsMesh.Get()));
			for (const bool bHasSource : { true, false })
			{
				// Own groom per case: a shared key would let the second binding read the first one's DDC entry
				const TStrongObjectPtr<UGroomAsset> CardsGroom(CreateCardsGroom(CardsMesh.Get()));
				ASSERT_THAT(IsNotNull(CardsGroom.Get()));
				ASSERT_THAT(IsTrue(CardsGroom->GetHairGroupsPlatformData()[0].Cards.IsValid(1), TEXT("Cards LOD 1 built")));
				if (!bHasSource)
				{
					CardsGroom->GetHairGroupsCards()[0].ImportedMesh = nullptr;
				}
				UGroomBindingAsset* Binding = CreateBinding(CardsGroom.Get(), Mesh.Get());
				ASSERT_THAT(IsTrue(BuildBinding(Binding) == EBuildOutcome::Succeeded));
				ASSERT_THAT(AreEqual(HasCardsRoots(*Binding, 1), bHasSource, TEXT("Cards LOD 1 roots")));
			}
		}

		TEST_METHOD(GeometryCacheTarget)
		{
			const TStrongObjectPtr<UGeometryCache> Flattened(CreateGeometryCache(1));
			const TStrongObjectPtr<UGeometryCache> OtherFlattened(CreateGeometryCache(1));
			const TStrongObjectPtr<UGeometryCache> MultiTrack(CreateGeometryCache(2));
			ASSERT_THAT(IsTrue(Flattened && OtherFlattened && MultiTrack));

			UGroomBindingAsset* Binding = CreateBuiltBinding();
			ASSERT_THAT(IsNotNull(Binding));
			// The cache hashes replace the mesh keys, so this step alone does not prove GroomBindingType is keyed
			TArray<FString> Before = Binding->CachedDerivedDataKey;
			Binding->SetGroomBindingType(EGroomBindingMeshType::GeometryCache);
			Binding->SetTargetGeometryCache(Flattened.Get());
			CheckRebuildChangesKey(*Binding, Before, TEXT("Switch to GeometryCache"));
			ASSERT_THAT(AreEqual(Binding->GetGroupInfos()[0].SimRootCount, GetGuideCount(*Groom)));
			ASSERT_THAT(IsTrue(UGroomBindingAsset::IsCompatible(Flattened.Get(), Binding, false)));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsCompatible(Mesh.Get(), Binding, false), TEXT("Binding type")));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsCompatible(MultiTrack.Get(), Binding, false), TEXT("Non-flattened")));

			Before = Binding->CachedDerivedDataKey;
			Binding->SetTargetGeometryCache(OtherFlattened.Get());
			CheckRebuildChangesKey(*Binding, Before, TEXT("TargetGeometryCache"));
			Before = Binding->CachedDerivedDataKey;
			Binding->SetSourceGeometryCache(Flattened.Get());
			CheckRebuildChangesKey(*Binding, Before, TEXT("SourceGeometryCache"));

			UGroomBindingAsset* MultiTrackBinding = CreateBinding(Groom.Get(), nullptr);
			MultiTrackBinding->SetGroomBindingType(EGroomBindingMeshType::GeometryCache);
			MultiTrackBinding->SetTargetGeometryCache(MultiTrack.Get());
			TestRunner->AddExpectedError(TEXT("Cannot use non-flattened GeometryCache"), EAutomationExpectedErrorFlags::Contains, 1);
			TestRunner->AddExpectedError(TEXT("Target mesh is not valid"), EAutomationExpectedErrorFlags::Contains, 1);
			TestRunner->AddExpectedError(TEXT("couldn't be built"), EAutomationExpectedErrorFlags::Contains, 1);
			ASSERT_THAT(IsTrue(BuildBinding(MultiTrackBinding) == EBuildOutcome::Failed));
			ASSERT_THAT(IsFalse(MultiTrackBinding->IsValid()));
			ASSERT_THAT(IsFalse(MultiTrackBinding->IsCompiling(), TEXT("Async property locks released")));
			ASSERT_THAT(IsFalse(UGroomBindingAsset::IsBindingAssetValid(MultiTrackBinding, false, false)));
		}
	};

	/**
	 * UE-386691 cook deadlock. Cooking a binding for a non-running platform runs FGroomBindingBuilder on the game thread inside
	 * FScopedSkeletalMeshRenderData, i.e. USkeletalMesh::LockPropertiesUntil. Taking that lock while the mesh, or a binding depending on it,
	 * is still compiling deadlocked on 5.6; Main finishes those compilations first (SkeletalMesh.cpp, LockPropertiesUntil).
	 * These tests take the lock directly because the binding cook path flushes compilation earlier and would hide a regression.
	 * A deadlock shows as a hang: run with a process timeout.
	 */
	TEST_CLASS_WITH_FLAGS(MeshLock, "Editor.Groom", GroomReproTestFlags)
	{
		TOptional<FScopedCVar<int32>> AsyncMeshCompilation;
		TOptional<FScopedCVar<int32>> AsyncBindingCompilation;
		TStrongObjectPtr<UGroomAsset> Groom;
		TStrongObjectPtr<USkeletalMesh> Mesh;
		const ITargetPlatform* CookPlatform = nullptr;

		BEFORE_EACH()
		{
			AsyncMeshCompilation.Emplace(TEXT("Editor.AsyncSkinnedAssetCompilation"), 1, CVarTag);
			AsyncBindingCompilation.Emplace(TEXT("Editor.AsyncGroomBindingCompilation"), 1, CVarTag);
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("Editor.AsyncSkinnedAssetCompilation"), 1)));
			ASSERT_THAT(IsTrue(HasCVarValue(TEXT("Editor.AsyncGroomBindingCompilation"), 1)));

			ITargetPlatformManagerModule& PlatformManager = GetTargetPlatformManagerRef();
			CookPlatform = PlatformManager.FindTargetPlatform(TEXT("Windows"));
			ASSERT_THAT(IsNotNull(CookPlatform));
			ASSERT_THAT(IsTrue(CookPlatform != PlatformManager.GetRunningTargetPlatform()));

			Groom.Reset(CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt())));
			Mesh.Reset(CreateSkeletalMesh(2));
			ASSERT_THAT(IsNotNull(Groom.Get()));
			ASSERT_THAT(IsNotNull(Mesh.Get()));
		}

		AFTER_EACH()
		{
			AsyncMeshCompilation.Reset();
			AsyncBindingCompilation.Reset();
		}

		/** Cook-path lock: lock the mesh, cache its render data for CookPlatform, then run InWhileLocked before unlocking. */
		bool LockAndCacheCookPlatform(TFunctionRef<void()> InWhileLocked)
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			FScopedSkeletalMeshRenderData ScopedData(Mesh.Get());
			{
				// As in BuildHairRootGroupData: without this scope the game thread waits on its own lock
				FSkinnedAssetAsyncBuildScope AsyncBuildScope(Mesh.Get());
				FSkeletalMeshBuildData::GetPlatformSkeletalMeshRenderData(CookPlatform, ScopedData);
			}
			InWhileLocked();
			return ScopedData.GetData() != nullptr;
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		// Without the compilation flush at the top of LockPropertiesUntil this hits its check(AsyncTask == nullptr)
		TEST_METHOD(LockWhileMeshCompiling)
		{
			// Build() rather than PostEditChange(), which waits for the build it starts
			FSkeletalMeshLODInfo* LODInfo = Mesh->GetLODInfo(0);
			LODInfo->BuildSettings.bUseFullPrecisionUVs = !LODInfo->BuildSettings.bUseFullPrecisionUVs;
			Mesh->Build();
			ASSERT_THAT(IsTrue(Mesh->IsCompiling(), TEXT("Async mesh rebuild in flight")));

			ASSERT_THAT(IsTrue(LockAndCacheCookPlatform([]() {})));
			ASSERT_THAT(IsFalse(Mesh->IsCompiling()));
		}

		// HANGS on Main. FGroomBindingCompilingManager::FinishCompilation first finishes the binding's skeletal meshes when they report
		// IsCompiling(), and a mesh held by LockPropertiesUntil does, until the scope that holds it ends on this same thread.
		// So any game-thread wait on a binding of a locked mesh is a cycle. Production caller inside the cook lock: not identified yet.
		TEST_METHOD(FinishBindingCompilationWhileMeshLocked)
		{
			UGroomBindingAsset* BindingAsset = CreateBinding(Groom.Get(), Mesh.Get());
			BindingAsset->Build(FOnGroomBindingAssetBuildCompleteNative());
			ASSERT_THAT(IsTrue(BindingAsset->IsCompiling(), TEXT("Async binding build in flight")));

			ASSERT_THAT(IsTrue(LockAndCacheCookPlatform([BindingAsset]() { FGroomBindingCompilingManager::Get().FinishCompilation({ BindingAsset }); })));
			ASSERT_THAT(IsFalse(BindingAsset->IsCompiling()));
			ASSERT_THAT(IsTrue(BindingAsset->IsValid()));
		}

		// Production cook path (DDC miss, game-thread builder, source != target) while a sibling binding of both meshes builds async.
		// Passes on Main: locking the source flushes the sibling, which is registered on both meshes, before the target is locked.
		TEST_METHOD(CookWhileSiblingBindingCompiling)
		{
			TStrongObjectPtr<USkeletalMesh> SourceMesh(CreateSkeletalMesh(1));
			UGroomBindingAsset* CookedBinding = CreateBinding(Groom.Get(), Mesh.Get());
			CookedBinding->SetSourceSkeletalMesh(SourceMesh.Get());
			ASSERT_THAT(IsTrue(BuildBinding(CookedBinding) == EBuildOutcome::Succeeded));

			// New mesh key so the cook build misses the DDC and runs the locked builder path
			Mesh->InvalidateDeriveDataCacheGUID();

			UGroomBindingAsset* SiblingBinding = CreateBinding(Groom.Get(), Mesh.Get());
			SiblingBinding->SetSourceSkeletalMesh(SourceMesh.Get());
			SiblingBinding->Build(FOnGroomBindingAssetBuildCompleteNative());
			ASSERT_THAT(IsTrue(SiblingBinding->IsCompiling(), TEXT("Sibling binding build in flight")));

			CookedBinding->BeginCacheForCookedPlatformData(CookPlatform);
			ASSERT_THAT(IsNotNull(CookedBinding->GetCachedCookedPlatformData(CookPlatform)));
			CookedBinding->ClearAllCachedCookedPlatformData();
			FGroomBindingCompilingManager::Get().FinishCompilation({ SiblingBinding });
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS

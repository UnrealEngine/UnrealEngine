// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetAsyncCompileUtils.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomBindingCompiler.h"
#include "GroomResources.h"
#include "GroomTestUtils.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Groom::Test
{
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
		struct FCVarOverride
		{
			IConsoleVariable* Var = nullptr;
			int32 RestoreValue = 0;
			uint32 RestoreSetBy = 0;

			void Set(const TCHAR* Name, int32 Value)
			{
				Var = IConsoleManager::Get().FindConsoleVariable(Name);
				if (Var)
				{
					RestoreValue = Var->GetInt();
					RestoreSetBy = uint32(Var->GetFlags()) & ECVF_SetByMask;
					Var->Set(Value, ECVF_SetByCode);
				}
			}

			// Restores the priority too, else later lower-priority writers (e.g. editor settings at SetByProjectSetting) are ignored
			void Restore()
			{
				if (Var)
				{
					Var->Set(RestoreValue, ECVF_SetByCode);
					Var->SetFlags(EConsoleVariableFlags((uint32(Var->GetFlags()) & ~uint32(ECVF_SetByMask)) | RestoreSetBy));
				}
			}
		};

		FCVarOverride AsyncMeshCompilation;
		FCVarOverride AsyncBindingCompilation;
		TStrongObjectPtr<UGroomAsset> Groom;
		TStrongObjectPtr<USkeletalMesh> Mesh;
		const ITargetPlatform* CookPlatform = nullptr;

		BEFORE_EACH()
		{
			AsyncMeshCompilation.Set(TEXT("Editor.AsyncSkinnedAssetCompilation"), 1);
			AsyncBindingCompilation.Set(TEXT("Editor.AsyncGroomBindingCompilation"), 1);
			ASSERT_THAT(IsNotNull(AsyncMeshCompilation.Var));
			ASSERT_THAT(IsNotNull(AsyncBindingCompilation.Var));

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
			AsyncMeshCompilation.Restore();
			AsyncBindingCompilation.Restore();
		}

		/** Cook-path lock: lock the mesh, cache its render data for CookPlatform, then run InWhileLocked before unlocking. */
		bool LockAndCacheCookPlatform(TFunctionRef<void()> InWhileLocked)
		{
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			FScopedSkeletalMeshRenderData ScopedData(Mesh.Get());
			{
				// As in BuildHairRootGroupData: without this scope the game thread waits on its own lock
				FSkinnedAssetAsyncBuildScope AsyncBuildScope(Mesh.Get());
				USkeletalMesh::GetPlatformSkeletalMeshRenderData(CookPlatform, ScopedData);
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

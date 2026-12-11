// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if AUTORTFMTESTS_WITH_ASSETREGISTRY
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#endif
#include "AutoRTFM.h"
#include "AutoRTFMTestUtils.h"
#include "ScopedGuard.h"
#include "AutoRTFM/Testing.h"
#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Modules/ModuleManager.h"
#include "MyAutoRTFMTestObject.h"
#include "MyAutoRTFMTestObjectWithPostLoad.h"
#include "IO/PackageId.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeLock.h"
#include "Serialization/AsyncPackageLoader.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectGlobalsInternal.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealNames.h"

#include "Catch2Includes.h"

TEST_CASE("UPackage.SetPackageFlagsTo")
{
	SECTION("Commit")
	{
		UPackage* Package = NewObject<UPackage>();
		Package->SetPackageFlagsTo(PKG_None);

		AutoRTFM::Testing::Commit([&]
		{
			Package->SetPackageFlagsTo(PKG_TransientFlags);
		});

		REQUIRE(Package->GetPackageFlags() == PKG_TransientFlags);
	}

	SECTION("Abort")
	{
		UPackage* Package = NewObject<UPackage>();
		Package->SetPackageFlagsTo(PKG_None);

		AutoRTFM::Testing::Abort([&]
		{
			Package->SetPackageFlagsTo(PKG_TransientFlags);
			REQUIRE(Package->GetPackageFlags() == PKG_TransientFlags);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Package->GetPackageFlags() == PKG_None);
	}
}

TEST_CASE("UPackage.SetPackageFlags")
{
	SECTION("Commit")
	{
		UPackage* Package = NewObject<UPackage>();
		Package->SetPackageFlagsTo(PKG_RuntimeGenerated);

		AutoRTFM::Testing::Commit([&]
		{
			Package->SetPackageFlags(PKG_TransientFlags);
		});

		REQUIRE(Package->GetPackageFlags() == (PKG_RuntimeGenerated | PKG_TransientFlags));
	}

	SECTION("Abort")
	{
		UPackage* Package = NewObject<UPackage>();
		Package->SetPackageFlagsTo(PKG_RuntimeGenerated);

		AutoRTFM::Testing::Abort([&]
		{
			Package->SetPackageFlags(PKG_TransientFlags);
			REQUIRE(Package->GetPackageFlags() == (PKG_RuntimeGenerated | PKG_TransientFlags));
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Package->GetPackageFlags() == PKG_RuntimeGenerated);
	}
}

TEST_CASE("UPackage.ClearPackageFlags")
{
	SECTION("Commit")
	{
		UPackage* Package = NewObject<UPackage>();
		Package->SetPackageFlagsTo(PKG_RuntimeGenerated | PKG_TransientFlags);

		AutoRTFM::Testing::Commit([&]
		{
			Package->ClearPackageFlags(PKG_TransientFlags);
		});

		REQUIRE(Package->GetPackageFlags() == PKG_RuntimeGenerated);
	}

	SECTION("Abort")
	{
		UPackage* Package = NewObject<UPackage>();
		Package->SetPackageFlagsTo(PKG_RuntimeGenerated | PKG_TransientFlags);

		AutoRTFM::Testing::Abort([&]
		{
			Package->ClearPackageFlags(PKG_TransientFlags);
			REQUIRE(Package->GetPackageFlags() == PKG_RuntimeGenerated);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(Package->GetPackageFlags() == (PKG_RuntimeGenerated | PKG_TransientFlags));
	}
}

static const TCHAR* ObjectName = TEXT("TestObject");

// Based on `Engine\Private\Tests\Loading\AsyncLoadingTests_Shared.h`, we use similar logic
// here to make a package that the loader will see and be able to actually load!
enum class EShouldDeferPackageCreation : bool
{
	Yes = true,
	No = false,
};

template<typename UObjectTypeToMake>
struct AUTORTFM_DISABLE TPackageScopedMaker final
{
	FString PackageName;
	FString PackagePath;
	EShouldDeferPackageCreation ShouldDeferPackageCreation;

	TPackageScopedMaker(FString InPackageName, EShouldDeferPackageCreation InShouldDeferPackageCreation = EShouldDeferPackageCreation::No) :
		PackageName(InPackageName),
		PackagePath(FPackageName::LongPackageNameToFilename(*InPackageName, FPackageName::GetAssetPackageExtension())),
		ShouldDeferPackageCreation(InShouldDeferPackageCreation)
	{
		// We need to remove any previous package of the same name (could have occurred if a previous test ran segfaulted for instance).
		if (FPackageName::DoesPackageExist(PackageName))
		{
			REQUIRE(IPlatformFile::GetPlatformPhysical().SetReadOnly(*PackagePath, false));
			REQUIRE(IPlatformFile::GetPlatformPhysical().DeleteFile(*PackagePath));
		}

		if (ShouldDeferPackageCreation == EShouldDeferPackageCreation::No)
		{
			// `MakePackage` will assert that we were deferring package creation (so that if a user calls it later,
			// they actually asked to defer package creation before hand!). So we just switch it to yes to let
			// `MakePackage` succeed, which will switch it back anyways.
			ShouldDeferPackageCreation = EShouldDeferPackageCreation::Yes;
			MakePackage();
		}
	}

	void MakePackage()
	{
		check(ShouldDeferPackageCreation == EShouldDeferPackageCreation::Yes);

		// Ensure that async loading is done.
		FlushAsyncLoading();

		// Create a package.
		UPackage* const Package = CreatePackage(*PackageName);

		UObject* const Object = NewObject<UObjectTypeToMake>(Package, ObjectName, RF_Public | RF_Standalone);

		// Need to mark it is loaded.
		Package->MarkAsFullyLoaded();

		// Save the package to the file-system.
		REQUIRE(UPackage::SavePackage(Package, Object, *PackagePath, FSavePackageArgs()));

		// Make sure the package existed in our tables before.
		REQUIRE(FindObject<UObject>(nullptr, *PackageName) != nullptr);

		// GC and make sure everything gets cleaned up before loading.
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		// Then make sure the package is no longer loaded in our tables after.
		REQUIRE(FindObject<UObject>(nullptr, *PackageName) == nullptr);

		ShouldDeferPackageCreation = EShouldDeferPackageCreation::No;
	}
};

using FPackageScopedMaker = TPackageScopedMaker<UMyAutoRTFMTestObject>;

// Creates a .uasset on disk whose only export is a UObjectRedirector pointing
// at the given destination. Mirrors FPackageScopedMaker -- save, verify, then
// GC out of memory so subsequent loads exercise the real loader path.
struct AUTORTFM_DISABLE FRedirectorScopedMaker final
{
	FString PackageName;
	FString PackagePath;

	FRedirectorScopedMaker(FString InPackageName, UObject* DestinationObject) :
		PackageName(InPackageName),
		PackagePath(FPackageName::LongPackageNameToFilename(*InPackageName, FPackageName::GetAssetPackageExtension()))
	{
		if (FPackageName::DoesPackageExist(PackageName))
		{
			REQUIRE(IPlatformFile::GetPlatformPhysical().SetReadOnly(*PackagePath, false));
			REQUIRE(IPlatformFile::GetPlatformPhysical().DeleteFile(*PackagePath));
		}

		FlushAsyncLoading();

		UPackage* const Package = CreatePackage(*PackageName);
		UObjectRedirector* const Redirector = NewObject<UObjectRedirector>(Package, ObjectName, RF_Public | RF_Standalone);
		Redirector->DestinationObject = DestinationObject;
		Package->MarkAsFullyLoaded();

		REQUIRE(UPackage::SavePackage(Package, Redirector, *PackagePath, FSavePackageArgs()));
		REQUIRE(FindObject<UObject>(nullptr, *PackageName) != nullptr);

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		REQUIRE(FindObject<UObject>(nullptr, *PackageName) == nullptr);
	}
};

static const TArray<EAsyncLoadingProgress> SucceededMilestones =
{
	EAsyncLoadingProgress::Started,
	EAsyncLoadingProgress::Read,
	EAsyncLoadingProgress::Serialized,
	EAsyncLoadingProgress::FullyLoaded
};

static const TArray<EAsyncLoadingProgress> MissingMilestones =
{
	EAsyncLoadingProgress::Failed
};

// Records the progress milestones and completion of async package loads. Records are written in
// the open so that callbacks made by an attempt that is later aborted still count, and under a lock
// because the loader can report progress from the async loading thread.
struct FProgressRecorder final
{
	UE::FMutex Mutex;
	TArray<EAsyncLoadingProgress> Milestones;
	int32 NumClosedMilestones = 0;
	int32 NumCompletions = 0;
	int32 NumMilestonesAtCompletion = INDEX_NONE;
	EAsyncLoadingResult::Type CompletionResult = EAsyncLoadingResult::Canceled;

	[[nodiscard]] TSharedPtr<FLoadPackageAsyncProgressDelegate> MakeProgressDelegate()
	{
		return MakeShared<FLoadPackageAsyncProgressDelegate>(
			FLoadPackageAsyncProgressDelegate::DelegateType::CreateLambda([this](FLoadPackageAsyncProgressParams& Params)
			{
				const bool bIsClosed = AutoRTFM::IsClosed();
				const EAsyncLoadingProgress Milestone = Params.ProgressType;

				AutoRTFM::Open([this, bIsClosed, Milestone]
				{
					UE::TScopeLock _(Mutex);
					Milestones.Add(Milestone);
					NumClosedMilestones += bIsClosed ? 1 : 0;
				});
			}));
	}

	[[nodiscard]] TUniquePtr<FLoadPackageAsyncDelegate> MakeCompletionDelegate()
	{
		TUniquePtr<FLoadPackageAsyncDelegate> CompletionDelegate = MakeUnique<FLoadPackageAsyncDelegate>();
		CompletionDelegate->BindLambda([this](const FName&, UPackage*, EAsyncLoadingResult::Type Result)
		{
			AutoRTFM::Open([this, Result]
			{
				UE::TScopeLock _(Mutex);
				NumCompletions++;
				NumMilestonesAtCompletion = Milestones.Num();
				CompletionResult = Result;
			});
		});
		return CompletionDelegate;
	}

	TArray<EAsyncLoadingProgress> GetMilestones()
	{
		UE::TScopeLock _(Mutex);
		return Milestones;
	}
};

TEST_CASE("UPackage.AsyncLoading")
{
	SECTION("DoesPackageExist")
	{
		AutoRTFM::Testing::Commit([&]
		{
			FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
			REQUIRE(!FPackageName::DoesPackageExist(Name));
		});
		
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(FPackageName::DoesPackageExist(Name));
		});
	}

	SECTION("LoadPackageAsync")
	{
		int32 RequestId = -1;

		AutoRTFM::Testing::Commit([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			RequestId = LoadPackageAsync(Name);
		});

		FlushAsyncLoading(RequestId);
	}

	SECTION("LoadPackageAsync With Unrelated Transactional Retry")
	{
		int32 RequestId = -1;

		bool bFirst = true;

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(!IsAsyncLoading());
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			RequestId = LoadPackageAsync(Name);

			if (bFirst)
			{
				AutoRTFM::Open([&]
				{
					bFirst = false;
				});

				// Check that this unrelated cascading retry doesn't leave the transactionally safe
				// async loading code in a bad state.
				AutoRTFM::CascadingRetryTransaction();
			}
		});

		FlushAsyncLoading(RequestId);
		REQUIRE(!IsAsyncLoading());
	}

	SECTION("IsAsyncLoading")
	{
		REQUIRE(!IsAsyncLoading());

		int32 RequestId = -1;

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(!IsAsyncLoading());

			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			RequestId = LoadPackageAsync(Name);

			REQUIRE(IsAsyncLoading());
		});

		FlushAsyncLoading(RequestId);
	}

	SECTION("FlushAsyncLoading")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);
		int32 RequestId = LoadPackageAsync(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading(RequestId);
		});

		REQUIRE(FindObject<UPackage>(nullptr, *Name) != nullptr);
	}

	SECTION("FlushAsyncLoading Package Missing")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name, EShouldDeferPackageCreation::Yes);
		int32 RequestId = LoadPackageAsync(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading(RequestId);
		});

		REQUIRE(FindObject<UPackage>(nullptr, *Name) == nullptr);
	}

	SECTION("FlushAsyncLoading With Unrelated Transactional Retry")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);
		int32 RequestId = LoadPackageAsync(Name);

		bool bFirst = true;

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading(RequestId);

			if (bFirst)
			{
				AutoRTFM::Open([&]
				{
					bFirst = false;
				});

				// Check that this unrelated cascading retry doesn't leave the transactionally safe
				// async loading code in a bad state.
				AutoRTFM::CascadingRetryTransaction();
			}
		});

		REQUIRE(FindObject<UPackage>(nullptr, *Name) != nullptr);
	}

	SECTION("FlushAsyncLoading Empty")
	{
		FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
		int32 RequestId = LoadPackageAsync(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading();
		});
	}

	SECTION("FlushAsyncLoading One In One Out")
	{
		FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
		int32 RequestId1 = LoadPackageAsync(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			int32 RequestId2 = LoadPackageAsync(Name);
			TArray<int32> RequestIds;
			RequestIds.Add(RequestId1);
			RequestIds.Add(RequestId2);
			FlushAsyncLoading(RequestIds);
		});
	}

	SECTION("CompletionDelegate is called closed")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { REQUIRE(AutoRTFM::IsClosed()); });
			int RequestId = LoadPackageAsync(Name, CompletionDelegate);
			FlushAsyncLoading(RequestId);
			AutoRTFM::AbortTransaction();
		});
	}
	
	SECTION("CompletionDelegate aborts")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { AutoRTFM::AbortTransaction(); });
			int RequestId = LoadPackageAsync(Name, CompletionDelegate);
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate is called closed")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { REQUIRE(AutoRTFM::IsClosed()); });
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			AutoRTFM::AbortTransaction();
		});
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate aborts")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) { AutoRTFM::AbortTransaction(); });
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate creates UObject")
	{
		UMyAutoRTFMTestObject* OpenObject = nullptr;
		UMyAutoRTFMTestObject* ClosedObject = nullptr;

		AutoRTFM::Testing::Abort([&]
		{
			ClosedObject = NewObject<UMyAutoRTFMTestObject>();
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type)
			{
				OpenObject = NewObject<UMyAutoRTFMTestObject>();
				AutoRTFM::AbortTransaction();
			});
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});

		REQUIRE(nullptr == ClosedObject);
		REQUIRE(nullptr == OpenObject);
	}
	
	SECTION("FLoadPackageAsyncOptionalParams::CompletionDelegate calls another LoadPackageAsync")
	{
		AutoRTFM::Testing::Abort([&]
		{
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate.Reset(new FLoadPackageAsyncDelegate());
			Params.CompletionDelegate->BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type)
			{
				int RequestId = LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), MoveTemp(Params));
				AutoRTFM::AbortTransaction();
			});
			int RequestId = LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate is called closed")
	{
		FProgressRecorder Recorder;

		AutoRTFM::Testing::Abort([&Recorder]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.ProgressDelegate = Recorder.MakeProgressDelegate();
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			AutoRTFM::AbortTransaction();
		});

		const TArray<EAsyncLoadingProgress> Milestones = Recorder.GetMilestones();
		REQUIRE(!Milestones.IsEmpty());
		REQUIRE(Milestones.Num() == Recorder.NumClosedMilestones);
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate aborts")
	{
		AutoRTFM::Testing::Abort([]
		{
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.ProgressDelegate = MakeShared<FLoadPackageAsyncProgressDelegate>(
				FLoadPackageAsyncProgressDelegate::DelegateType::CreateLambda([](FLoadPackageAsyncProgressParams&)
				{
					AutoRTFM::AbortTransaction();
				}));
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate creates UObject")
	{
		UMyAutoRTFMTestObject* OpenObject = nullptr;
		UMyAutoRTFMTestObject* ClosedObject = nullptr;

		AutoRTFM::Testing::Abort([&OpenObject, &ClosedObject]
		{
			ClosedObject = NewObject<UMyAutoRTFMTestObject>();
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			FLoadPackageAsyncOptionalParams Params;
			Params.ProgressDelegate = MakeShared<FLoadPackageAsyncProgressDelegate>(
				FLoadPackageAsyncProgressDelegate::DelegateType::CreateLambda([&OpenObject](FLoadPackageAsyncProgressParams&)
				{
					OpenObject = NewObject<UMyAutoRTFMTestObject>();
					AutoRTFM::AbortTransaction();
				}));
			int RequestId = LoadPackageAsync(Name, MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});

		REQUIRE(nullptr == ClosedObject);
		REQUIRE(nullptr == OpenObject);
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate calls another LoadPackageAsync")
	{
		AutoRTFM::Testing::Abort([]
		{
			FLoadPackageAsyncOptionalParams Params;
			Params.ProgressDelegate = MakeShared<FLoadPackageAsyncProgressDelegate>(
				FLoadPackageAsyncProgressDelegate::DelegateType::CreateLambda([&Params](FLoadPackageAsyncProgressParams&)
				{
					LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), MoveTemp(Params));
					AutoRTFM::AbortTransaction();
				}));
			int RequestId = LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), MoveTemp(Params));
			FlushAsyncLoading(RequestId);
			FAIL("Unreachable!");
		});
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate is replayed closed on a package cache hit")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		FProgressRecorder Recorder;

		AutoRTFM::Transact([&Recorder, &Name]
		{
			// The flush retries the transaction, so the delegate allocated by the first attempt is
			// rolled back and only the retried attempt's delegate sees the package cache hit.
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate = Recorder.MakeCompletionDelegate();
			Params.ProgressDelegate = Recorder.MakeProgressDelegate();
			FlushAsyncLoading(LoadPackageAsync(Name, MoveTemp(Params)));
		});

		const TArray<EAsyncLoadingProgress> Milestones = Recorder.GetMilestones();
		REQUIRE(Milestones == SucceededMilestones);
		REQUIRE(SucceededMilestones.Num() == Recorder.NumClosedMilestones);
		REQUIRE(1 == Recorder.NumCompletions);
		REQUIRE(EAsyncLoadingResult::Succeeded == Recorder.CompletionResult);

		// The replay reports completion between Serialized and FullyLoaded, matching the real loader for a fresh load.
		REQUIRE(3 == Recorder.NumMilestonesAtCompletion);
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate is replayed as failed for a missing package")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker Scope(Name, EShouldDeferPackageCreation::Yes);

		FProgressRecorder Recorder;

		AutoRTFM::Transact([&Recorder, &Name]
		{
			FLoadPackageAsyncOptionalParams Params;
			Params.CompletionDelegate = Recorder.MakeCompletionDelegate();
			Params.ProgressDelegate = Recorder.MakeProgressDelegate();
			FlushAsyncLoading(LoadPackageAsync(Name, MoveTemp(Params)));
		});

		const TArray<EAsyncLoadingProgress> Milestones = Recorder.GetMilestones();
		REQUIRE(Milestones == MissingMilestones);
		REQUIRE(1 == Recorder.NumClosedMilestones);
		REQUIRE(1 == Recorder.NumCompletions);
		REQUIRE(1 == Recorder.NumMilestonesAtCompletion);
		REQUIRE(EAsyncLoadingResult::FailedMissing == Recorder.CompletionResult);
	}

	SECTION("FLoadPackageAsyncOptionalParams::ProgressDelegate of an aborted child is dropped when the parent commits")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		FString Name1(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _1(Name1);

		FString Name2(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _2(Name2);

		FProgressRecorder ParentRecorder;
		FProgressRecorder ChildRecorder;

		AutoRTFM::Testing::Commit([&ParentRecorder, &ChildRecorder, &Name1, &Name2]
		{
			FLoadPackageAsyncOptionalParams ParentParams;
			ParentParams.CompletionDelegate = ParentRecorder.MakeCompletionDelegate();
			ParentParams.ProgressDelegate = ParentRecorder.MakeProgressDelegate();
			LoadPackageAsync(Name1, MoveTemp(ParentParams));

			AutoRTFM::Testing::Abort([&ChildRecorder, &Name2]
			{
				FLoadPackageAsyncOptionalParams ChildParams;
				ChildParams.CompletionDelegate = ChildRecorder.MakeCompletionDelegate();
				ChildParams.ProgressDelegate = ChildRecorder.MakeProgressDelegate();
				LoadPackageAsync(Name2, MoveTemp(ChildParams));

				AutoRTFM::AbortTransaction();
			});

			// Both loads are deferred to the commit.
			AutoRTFM::Open([&ParentRecorder]
			{
				REQUIRE(ParentRecorder.GetMilestones().IsEmpty());
			});
		});

		FlushAsyncLoading();

		const TArray<EAsyncLoadingProgress> ParentMilestones = ParentRecorder.GetMilestones();
		REQUIRE(ParentMilestones == SucceededMilestones);
		REQUIRE(0 == ParentRecorder.NumClosedMilestones);
		REQUIRE(1 == ParentRecorder.NumCompletions);
		REQUIRE(EAsyncLoadingResult::Succeeded == ParentRecorder.CompletionResult);

		// The commit still issues the child's deferred load, but without the delegates the abort reset.
		REQUIRE(ChildRecorder.GetMilestones().IsEmpty());
		REQUIRE(0 == ChildRecorder.NumCompletions);
	}

	SECTION("Multiple retries because of multiple loads with commit")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		int NumCompletionCallbacks = 0;
		AutoRTFM::Testing::Commit([&]
		{
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) 
			{
				// Do this open so we can check how many retries occurred.
				AutoRTFM::Open([&] { NumCompletionCallbacks++; });
			});

			TArray<int32> RequestIds;
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));

			FlushAsyncLoading(RequestIds);
			REQUIRE(3 == NumCompletionCallbacks);
		});
	}

	SECTION("Multiple retries because of multiple loads with abort")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		int NumCompletionCallbacks = 0;
		AutoRTFM::Testing::Abort([&]
		{
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type) 
			{
				// Do this open so we can check how many retries occurred.
				AutoRTFM::Open([&] { NumCompletionCallbacks++; });
			});

			TArray<int32> RequestIds;
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));
			RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__), CompletionDelegate));

			FlushAsyncLoading(RequestIds);
			REQUIRE(3 == NumCompletionCallbacks);

			AutoRTFM::AbortTransaction();
		});
	}

	SECTION("Multiple retries because of multiple loads with commit (ProgressDelegate)")
	{
		AutoRTFMTestUtils::FScopedRetry Retry(AutoRTFM::ForTheRuntime::EAutoRTFMRetryTransactionState::NoRetry);

		FProgressRecorder Recorder;

		AutoRTFM::Testing::Commit([&Recorder]
		{
			const TSharedPtr<FLoadPackageAsyncProgressDelegate> ProgressDelegate = Recorder.MakeProgressDelegate();

			TArray<int32> RequestIds;

			for (int32 LoadIndex = 0; LoadIndex < 3; LoadIndex++)
			{
				FLoadPackageAsyncOptionalParams Params;
				Params.ProgressDelegate = ProgressDelegate;
				RequestIds.Add(LoadPackageAsync(FString::Printf(TEXT("/AutoRTFMTestPackage%d_%d"), __LINE__, LoadIndex), MoveTemp(Params)));
			}

			FlushAsyncLoading(RequestIds);

			AutoRTFM::Open([&Recorder]
			{
				REQUIRE(3 == Recorder.GetMilestones().Num());
			});
		});

		REQUIRE(3 == Recorder.NumClosedMilestones);
	}

	SECTION("Stack Local Linker Instancing Context")
	{
		int32 RequestId = -1;

		AutoRTFM::Testing::Commit([&]
		{
			FLinkerInstancingContext Context;
			FLoadPackageAsyncOptionalParams Params;
			Params.InstancingContext = &Context;
			FString Name(FString::Printf(TEXT("/AutoRTFMTestPackage%d"), __LINE__));
			RequestId = LoadPackageAsync(Name, MoveTemp(Params));
		});

		FlushAsyncLoading(RequestId);
	}

	SECTION("Trashed Package")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);
			
		TrashObject(Package);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const ReloadedPackage = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(ReloadedPackage);
			REQUIRE(ReloadedPackage->GetFName() == Name);

			REQUIRE(Package != ReloadedPackage);
		});
	}

	SECTION("Find Package Loaded In Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			// Make sure the package doesn't exist.
			REQUIRE(FindObject<UObject>(nullptr, *Name) == nullptr);

			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);

			TArray<UObject*> Objects;

			REQUIRE(StaticFindAllObjects(Objects, UObject::StaticClass(), *Name));
			REQUIRE(Objects.Num() == 1);
			REQUIRE(Objects[0] == Package);
		});
	}

	SECTION("Sync load of never-loaded package registers under its real package id")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		// Make sure the package doesn't exist.
		REQUIRE(FindObject<UPackage>(nullptr, *Name) == nullptr);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);
			REQUIRE(Package->GetFName() == FName(*Name));
		});

		UPackage* const Package = FindObject<UPackage>(nullptr, *Name);
		REQUIRE(Package);

		// Make sure the package IDs match.
		REQUIRE(Package->GetPackageId() == FPackageId::FromName(Package->GetFName()));
	}

	SECTION("Package reloaded over a trashed package registers under a synthetic package id")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		UPackage* ReloadedPackage = nullptr;

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);

			TrashObject(Package);

			ReloadedPackage = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(ReloadedPackage);
			REQUIRE(ReloadedPackage->GetFName() == Name);

			REQUIRE(Package != ReloadedPackage);
		});

		UPackage* const Package = FindObject<UPackage>(nullptr, *Name);
		REQUIRE(Package);
		REQUIRE(Package == ReloadedPackage);

		// #jira SOL-9674 - We can't assert this yet because a package trashed and reloaded in a transaction won't necessarily have the correct `FPackageId`.
		// REQUIRE(Package->GetPackageId() == FPackageId::FromName(Package->GetFName()));
	}

	SECTION("Trash Package that was created in same transaction as reloaded")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);
			
			TrashObject(Package);

			UPackage* const ReloadedPackage = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(ReloadedPackage);
			REQUIRE(ReloadedPackage->GetFName() == Name);

			REQUIRE(Package != ReloadedPackage);
		});
	}

	SECTION("Trash Package that was found in the same transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);
		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const FoundPackage = FindObject<UPackage>(nullptr, *Name);
			REQUIRE(Package == FoundPackage);
			
			TrashObject(Package);

			UPackage* const ReloadedPackage = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(ReloadedPackage);
			REQUIRE(ReloadedPackage->GetFName() == Name);

			REQUIRE(Package != ReloadedPackage);
		});

		UPackage* const FoundPackage = FindObject<UPackage>(nullptr, *Name);
		REQUIRE(Package != FoundPackage);
	}

	SECTION("Multiple retries to load multiple packages")
	{
		FString Name1(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _1(Name1);

		FString Name2(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _2(Name2);

		FString Name3(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _3(Name3);

		FString Name4(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _4(Name4);

		TArray<FString> PackagesToLoad({Name1, Name2, Name3, Name4});

		AutoRTFM::Testing::Commit([&]
		{
			for (const FString& Name : PackagesToLoad)
			{
				UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
				REQUIRE(Package);
			}
		});
	}

	SECTION("Multiple retries to load multiple packages with trashing")
	{
		FString Name1(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _1(Name1);

		FString Name2(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _2(Name2);

		FString Name3(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _3(Name3);

		FString Name4(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _4(Name4);

		TArray<FString> PackagesToLoad({Name1, Name2, Name3, Name4});

		AutoRTFM::Testing::Commit([&]
		{
			for (const FString& Name : PackagesToLoad)
			{
				UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
				REQUIRE(Package);

				TrashObject(Package);

				UPackage* const ReloadedPackage = LoadPackage(nullptr, *Name, LOAD_None);
				REQUIRE(ReloadedPackage);
				REQUIRE(ReloadedPackage->GetFName() == Name);

				REQUIRE(Package != ReloadedPackage);
			}
		});
	}

	SECTION("Multiple async loads")
	{
		FString Name1(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _1(Name1);

		FString Name2(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _2(Name2);

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(FindObject<UPackage>(nullptr, *Name1) == nullptr);
			REQUIRE(FindObject<UPackage>(nullptr, *Name2) == nullptr);

			FLoadPackageAsyncDelegate Delegate;
			const int32 Id1 = LoadPackageAsync(Name1, Delegate);
			const int32 Id2 = LoadPackageAsync(Name2, Delegate);
			FlushAsyncLoading(Id2);
			
			REQUIRE(FindObject<UPackage>(nullptr, *Name2) != nullptr);
		});
	}

	SECTION("Load With Custom Name")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FName CustomName("CustomName", 1);

			FLoadPackageAsyncDelegate Delegate;

			Delegate.BindLambda([&](const FName& Name, UPackage* const Package, EAsyncLoadingResult::Type Result)
			{
				REQUIRE(EAsyncLoadingResult::Succeeded == Result);
				REQUIRE(Package->GetFName() == Name);
				REQUIRE(CustomName == Name);
			});

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), CustomName, Delegate));
		});
	}

	SECTION("Trash And Load With Custom Name")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		bool bHit = false;

		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);

		AutoRTFM::Testing::Commit([&]
		{
			TrashObject(Package);

			FName CustomName("CustomName", 2);

			FLoadPackageAsyncDelegate Delegate;

			Delegate.BindLambda([&](const FName& Name, UPackage* const Package, EAsyncLoadingResult::Type Result)
			{
				REQUIRE(AutoRTFM::IsClosed());
				REQUIRE(EAsyncLoadingResult::Succeeded == Result);
				REQUIRE(Package->GetFName() == Name);
				REQUIRE(CustomName == Name);
				bHit = true;
			});

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), CustomName, Delegate));
		});

		REQUIRE(bHit);
	}

	SECTION("Transactionally allocated shared pointer captured by value in completion delegate")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Transact([&]
		{
			TSharedRef<bool> TransactionallyCreatedPtr = MakeShared<bool>(false);

			bool bHit = false;
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&bHit, TransactionallyCreatedPtr](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});
	}

	SECTION("Transactionally allocated shared pointer to shared from this captured by value in completion delegate")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Transact([&]
		{
			struct FThing final : TSharedFromThis<FThing>
			{
				FThing(bool bInMember) : bMember(bInMember) {}
				bool bMember = false;
			};
			TSharedRef<FThing> TransactionallyCreatedPtr = MakeShared<FThing>(false);

			bool bHit = false;
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&bHit, TransactionallyCreatedPtr](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});
	}

	SECTION("Transactionally allocated weak pointer captured by value in completion delegate")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Transact([&]
		{
			TSharedRef<bool> TransactionallyCreatedPtr = MakeShared<bool>(false);

			TWeakPtr<bool> WeakPtr = TransactionallyCreatedPtr;

			bool bHit = false;
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&bHit, WeakPtr](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});
	}

	SECTION("Transactionally allocated weak pointer to shared from this captured by value in completion delegate")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Transact([&]
		{
			struct FThing final : TSharedFromThis<FThing>
			{
				FThing(bool bInMember) : bMember(bInMember) {}
				bool bMember = false;
			};
			TSharedRef<FThing> TransactionallyCreatedPtr = MakeShared<FThing>(false);

			TWeakPtr<FThing> WeakPtr = TransactionallyCreatedPtr;

			bool bHit = false;
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&bHit, WeakPtr](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});
	}

	SECTION("Transactionally allocated shared pointer captured by value in completion delegate in a child")
	{
		FString Name1(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _1(Name1);

		FString Name2(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _2(Name2);

		AutoRTFM::Transact([&]
		{
			FLoadPackageAsyncDelegate CompletionDelegate;
			LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name1), NAME_None, CompletionDelegate);

			AutoRTFM::Transact([&]
			{
				TSharedRef<bool> TransactionallyCreatedPtr = MakeShared<bool>(false);

				FLoadPackageAsyncDelegate CompletionDelegate;
				CompletionDelegate.BindLambda([TransactionallyCreatedPtr](const FName&, UPackage*, EAsyncLoadingResult::Type Type) {});

				LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name2), NAME_None, CompletionDelegate);

				AutoRTFM::AbortTransaction();
			});

			AutoRTFM::AbortTransaction();
		});
	}

	SECTION("First Time Load Package, Second Time Don't")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		bool bHit = false;

		bool bFirst = true;

		FName CustomName("CustomName", 3);

		FLoadPackageAsyncDelegate Delegate;

		Delegate.BindLambda([&] AUTORTFM_ENABLE (const FName& Name, UPackage* const Package, EAsyncLoadingResult::Type Result)
		{
			REQUIRE(!AutoRTFM::IsTransactional());
			REQUIRE(EAsyncLoadingResult::Succeeded == Result);
			REQUIRE(Package->GetFName() == Name);
			REQUIRE(CustomName == Name);
			bHit = true;
		});

		AutoRTFM::Testing::Commit([&]
		{
			if (!bFirst)
			{
				return;
			}

			AutoRTFM::OnRetry([&] { bFirst = false; });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), CustomName, Delegate));
		});

		FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), CustomName, Delegate));

		REQUIRE(bHit);
	}

	SECTION("First Time Load Package, Second Time Don't (ProgressDelegate)")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		bool bFirst = true;

		FName CustomName("CustomName", 4);

		FProgressRecorder Recorder;
		const TSharedPtr<FLoadPackageAsyncProgressDelegate> ProgressDelegate = Recorder.MakeProgressDelegate();

		AutoRTFM::Testing::Commit([&bFirst, &Name, &CustomName, &ProgressDelegate]
		{
			if (!bFirst)
			{
				return;
			}

			AutoRTFM::OnRetry([&bFirst]
			{
				bFirst = false;
			});

			FLoadPackageAsyncOptionalParams Params;
			Params.CustomPackageName = CustomName;
			Params.ProgressDelegate = ProgressDelegate;
			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), MoveTemp(Params)));
		});

		FLoadPackageAsyncOptionalParams Params;
		Params.CustomPackageName = CustomName;
		Params.ProgressDelegate = ProgressDelegate;
		FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), MoveTemp(Params)));

		// Only the load outside the transaction reports progress, and it reports it in the open.
		const TArray<EAsyncLoadingProgress> Milestones = Recorder.GetMilestones();
		REQUIRE(Milestones == SucceededMilestones);
		REQUIRE(0 == Recorder.NumClosedMilestones);
	}

	SECTION("Object is correct during trashing")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);

		UMyAutoRTFMTestObject* const Object = FindObject<UMyAutoRTFMTestObject>(Package, ObjectName);
		REQUIRE(Object);

		REQUIRE(Object->Value == 42);

		Object->Value = 13;

		AutoRTFM::Testing::Commit([&]
		{
			REQUIRE(Object->Value == 13);
			TrashObject(Package);

			UPackage* const ReloadedPackage = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(ReloadedPackage);

			UMyAutoRTFMTestObject* const ReloadedObject = FindObject<UMyAutoRTFMTestObject>(ReloadedPackage, ObjectName);
			REQUIRE(ReloadedObject);

			REQUIRE(ReloadedObject->Value == 42);
		});
	}

	SECTION("Object has correct name")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);

		FString ObjectPath = Name;
		ObjectPath.Append(TEXT("."));
		ObjectPath.Append(ObjectName);

		UMyAutoRTFMTestObject* const Object = FindObject<UMyAutoRTFMTestObject>(nullptr, ObjectPath);
		REQUIRE(Object);
	}

	SECTION("Object has correct name in transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);

			FString ObjectPath = Name;
			ObjectPath.Append(TEXT("."));
			ObjectPath.Append(ObjectName);

			UMyAutoRTFMTestObject* const Object = FindObject<UMyAutoRTFMTestObject>(nullptr, ObjectPath);
			REQUIRE(Object);
		});
	}

	SECTION("Create unrelated UObject's before package load")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			// A completely unrelated UObject to the package.
			UPackage* const UnrelatedPackage = NewObject<UPackage>();
			REQUIRE(UnrelatedPackage);

			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);
		});
	}

	SECTION("Flush In Child Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		AutoRTFM::Testing::Commit([&]
		{
			FLoadPackageAsyncDelegate Delegate;
			int32 RequestId = LoadPackageAsync(*Name, Delegate);

			AutoRTFM::Testing::Commit([&]
			{
				FlushAsyncLoading(RequestId);
			});
		});
	}

	SECTION("Cached successful async load after GC")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker Scope(Name);
		const FPackagePath Path = FPackagePath::FromPackageNameUnchecked(*Name);

		REQUIRE(LoadPackage(nullptr, *Name, LOAD_None) != nullptr);

		// A full flush can return before deferred loader cleanup; pump until all loader work completes.
		REQUIRE(ProcessAsyncLoadingUntilComplete([] { return false; }, 0.0) == EAsyncPackageState::Complete);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		REQUIRE(FindObject<UPackage>(nullptr, *Name) == nullptr);
		REQUIRE(IPlatformFile::GetPlatformPhysical().DeleteFile(*Scope.PackagePath));

		int32 Attempts = 0;
		AutoRTFM::Testing::Commit([&]
		{
			// Count outside rollback; allow the test harness retry and async flush retry.
			// A stale-success loop aborts here, and Commit asserts on abort.
			if (AutoRTFM::Open([&] { return ++Attempts > 4; }))
			{
				AutoRTFM::AbortTransaction();
				return;
			}

			bool bCompleted = false;
			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
			{
				REQUIRE(Package == nullptr);
				REQUIRE(Result == EAsyncLoadingResult::FailedMissing);
				bCompleted = true;
			});
			FlushAsyncLoading(LoadPackageAsync(Path, NAME_None, CompletionDelegate));
			REQUIRE(bCompleted);
		});
	}

	const auto MakeCompletionDelegate = [](bool& bCompleted)
	{
		FLoadPackageAsyncDelegate Delegate;
		Delegate.BindLambda([&bCompleted] AUTORTFM_ENABLE (const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
		{
			REQUIRE(Package != nullptr);
			REQUIRE(Result == EAsyncLoadingResult::Succeeded);
			bCompleted = true;
		});
		return Delegate;
	};

	SECTION("Flush lower request id in transaction after flushing higher request id")
	{
		FString NameA(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackageA%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FString NameB(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackageB%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker ScopeA(NameA);
		FPackageScopedMaker ScopeB(NameB);
		const FPackagePath PathA = FPackagePath::FromPackageNameUnchecked(*NameA);
		const FPackagePath PathB = FPackagePath::FromPackageNameUnchecked(*NameB);

		bool bCompletedA = false;
		bool bCompletedB = false;

		ON_SCOPE_EXIT
		{
			FlushAsyncLoading();
		};

		const FLoadPackageAsyncDelegate DelegateA = MakeCompletionDelegate(bCompletedA);
		const FLoadPackageAsyncDelegate DelegateB = MakeCompletionDelegate(bCompletedB);

		// Queue both requests before loading resumes so B's higher priority can take effect.
		SuspendAsyncLoading();
		const int32 RequestIdA = LoadPackageAsync(PathA, NAME_None, DelegateA, PKG_None, INDEX_NONE, 0);
		const int32 RequestIdB = LoadPackageAsync(PathB, NAME_None, DelegateB, PKG_None, INDEX_NONE, 1000);
		ResumeAsyncLoading();

		REQUIRE(RequestIdA > 0);
		REQUIRE(RequestIdB > RequestIdA);

		FlushAsyncLoading(RequestIdB);
		REQUIRE(bCompletedB);
		REQUIRE(!bCompletedA);

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading(RequestIdA);
			REQUIRE(bCompletedA);
		});
	}

	SECTION("Full flush in transaction flushes pre-existing and deferred requests")
	{
		FString NameA(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackageA%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FString NameB(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackageB%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker ScopeA(NameA);
		FPackageScopedMaker ScopeB(NameB);
		const FPackagePath PathA = FPackagePath::FromPackageNameUnchecked(*NameA);
		const FPackagePath PathB = FPackagePath::FromPackageNameUnchecked(*NameB);

		bool bCompletedA = false;
		bool bCompletedB = false;

		ON_SCOPE_EXIT
		{
			FlushAsyncLoading();
		};

		const FLoadPackageAsyncDelegate DelegateA = MakeCompletionDelegate(bCompletedA);

		// Queue A outside the transaction so it is pending when the transaction starts.
		LoadPackageAsync(PathA, NAME_None, DelegateA);

		AutoRTFM::Testing::Commit([&]
		{
			FLoadPackageAsyncDelegate DelegateB;
			DelegateB.BindLambda([&](const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
			{
				REQUIRE(Package != nullptr);
				REQUIRE(Result == EAsyncLoadingResult::Succeeded);
				bCompletedB = true;
			});

			LoadPackageAsync(PathB, NAME_None, DelegateB);
			FlushAsyncLoading();
			REQUIRE(bCompletedA);
			REQUIRE(bCompletedB);
		});
	}

	SECTION("Flush request started in previous transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker Scope(Name);
		const FPackagePath Path = FPackagePath::FromPackageNameUnchecked(*Name);

		bool bCompleted = false;

		ON_SCOPE_EXIT
		{
			FlushAsyncLoading();
		};

		const FLoadPackageAsyncDelegate Delegate = MakeCompletionDelegate(bCompleted);

		int32 RequestId = INDEX_NONE;
		SuspendAsyncLoading();
		AutoRTFM::Testing::Commit([&]
		{
			RequestId = LoadPackageAsync(Path, NAME_None, Delegate);
		});
		const bool bCompletedWhileSuspended = bCompleted;
		ResumeAsyncLoading();
		REQUIRE(!bCompletedWhileSuspended);

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading(RequestId);
			REQUIRE(bCompleted);
		});
	}

	SECTION("HasPendingRequests reports pending for PackageCacheMiss after commit")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker Scope(Name);
		const FPackagePath Path = FPackagePath::FromPackageNameUnchecked(*Name);

		bool bCompleted = false;
		const FLoadPackageAsyncDelegate Delegate = MakeCompletionDelegate(bCompleted);

		ON_SCOPE_EXIT
		{
			FlushAsyncLoading();
		};

		int32 RequestId = INDEX_NONE;
		SuspendAsyncLoading();
		AutoRTFM::Testing::Commit([&]
		{
			RequestId = LoadPackageAsync(Path, NAME_None, Delegate);
		});

		const bool bPendingWhileSuspended = GetAsyncPackageLoader().HasPendingRequests(MakeArrayView(&RequestId, 1));
		ResumeAsyncLoading();
		REQUIRE(bPendingWhileSuspended);

		FlushAsyncLoading(RequestId);
		REQUIRE(bCompleted);
		REQUIRE(!GetAsyncPackageLoader().HasPendingRequests(MakeArrayView(&RequestId, 1)));
	}

	SECTION("Full flush in transaction does not cache failed pre-existing load")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker Scope(Name, EShouldDeferPackageCreation::Yes);
		const FPackagePath Path = FPackagePath::FromPackageNameUnchecked(*Name);

		bool bFailedMissing = false;
		FLoadPackageAsyncDelegate MissingDelegate;
		MissingDelegate.BindLambda([&bFailedMissing] AUTORTFM_ENABLE (const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
		{
			REQUIRE(Package == nullptr);
			REQUIRE(Result == EAsyncLoadingResult::FailedMissing);
			bFailedMissing = true;
		});

		ON_SCOPE_EXIT
		{
			FlushAsyncLoading();
		};

		// Queue a failing load outside the transaction while suspended so it is flushed during the retry.
		SuspendAsyncLoading();
		LoadPackageAsync(Path, NAME_None, MissingDelegate);
		ResumeAsyncLoading();

		AutoRTFM::Testing::Commit([&]
		{
			FlushAsyncLoading();
		});
		REQUIRE(bFailedMissing);

		Scope.MakePackage();

		bool bSucceeded = false;

		AutoRTFM::Testing::Commit([&]
		{
			// Bind the delegate in closed code so EpicClang emits a closed clone of the functor.
			FLoadPackageAsyncDelegate SucceededDelegate;
			SucceededDelegate.BindLambda([&](const FName&, UPackage* Package, EAsyncLoadingResult::Type Result)
			{
				REQUIRE(Package != nullptr);
				REQUIRE(Result == EAsyncLoadingResult::Succeeded);
				bSucceeded = true;
			});

			FlushAsyncLoading(LoadPackageAsync(Path, NAME_None, SucceededDelegate));
			REQUIRE(bSucceeded);
		});
	}

	SECTION("Packaged Load Fails First Time")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));

		FPackageScopedMaker Scope(Name, EShouldDeferPackageCreation::Yes);

		{
			bool bHit = false;

			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&] AUTORTFM_ENABLE (const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::FailedMissing); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		}

		Scope.MakePackage();

		{
			bool bHit = false;

			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&] AUTORTFM_ENABLE (const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		}
	}

	SECTION("Packaged Load Fails First Time, Second Try in Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));

		FPackageScopedMaker Scope(Name, EShouldDeferPackageCreation::Yes);

		{
			bool bHit = false;

			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&] AUTORTFM_ENABLE (const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::FailedMissing); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		}

		Scope.MakePackage();

		AutoRTFM::Transact([&]
		{
			bool bHit = false;

			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});
	}

	SECTION("Packaged Load Fails First Time In Transaction, Second Try in Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));

		FPackageScopedMaker Scope(Name, EShouldDeferPackageCreation::Yes);

		AutoRTFM::Transact([&]
		{
			bool bHit = false;

			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::FailedMissing); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});

		Scope.MakePackage();

		AutoRTFM::Transact([&]
		{
			bool bHit = false;

			FLoadPackageAsyncDelegate CompletionDelegate;
			CompletionDelegate.BindLambda([&](const FName&, UPackage*, EAsyncLoadingResult::Type Type) { bHit = true; REQUIRE(Type == EAsyncLoadingResult::Succeeded); });

			FlushAsyncLoading(LoadPackageAsync(FPackagePath::FromPackageNameUnchecked(*Name), NAME_None, CompletionDelegate));

			REQUIRE(bHit);
		});
	}

	SECTION("Redirect: sync-load a package that is itself a redirector")
	{
		FString RealName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Real"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker RealMaker(RealName);

		UPackage* const RealPackage = LoadPackage(nullptr, *RealName, LOAD_None);
		REQUIRE(RealPackage);
		UObject* const RealObject = FindObject<UObject>(RealPackage, ObjectName);
		REQUIRE(RealObject);

		FString RedirName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Redir"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FRedirectorScopedMaker RedirMaker(RedirName, RealObject);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const Loaded = LoadPackage(nullptr, *RedirName, LOAD_None);
			REQUIRE(Loaded);
			REQUIRE(Loaded->GetFName() == FName(*RedirName));
		});
	}

	SECTION("Redirect: load a redirector inside a transaction and reach its destination")
	{
		FString RealName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Real"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker RealMaker(RealName);

		UPackage* const RealPackage = LoadPackage(nullptr, *RealName, LOAD_None);
		REQUIRE(RealPackage);
		UMyAutoRTFMTestObject* const RealObject = FindObject<UMyAutoRTFMTestObject>(RealPackage, ObjectName);
		REQUIRE(RealObject);

		FString RedirName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Redir"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FRedirectorScopedMaker RedirMaker(RedirName, RealObject);

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const LoadedRedir = LoadPackage(nullptr, *RedirName, LOAD_None);
			REQUIRE(LoadedRedir);
			REQUIRE(LoadedRedir->GetFName() == FName(*RedirName));

			UObjectRedirector* const Redirector = FindObject<UObjectRedirector>(LoadedRedir, ObjectName);
			REQUIRE(Redirector);
			REQUIRE(Redirector->DestinationObject);

			UMyAutoRTFMTestObject* const Destination = Cast<UMyAutoRTFMTestObject>(Redirector->DestinationObject);
			REQUIRE(Destination);
			REQUIRE(Destination->GetOutermost()->GetFName() == FName(*RealName));
			REQUIRE(Destination->Value == 42);
		});
	}

	SECTION("Redirect: concurrent load through redirector while sync-loading the target")
	{
		FString TargetName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Target"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker TargetMaker(TargetName);

		UPackage* const TargetPackage = LoadPackage(nullptr, *TargetName, LOAD_None);
		REQUIRE(TargetPackage);
		UObject* const TargetObject = FindObject<UObject>(TargetPackage, ObjectName);
		REQUIRE(TargetObject);

		FString RedirName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Redir"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FRedirectorScopedMaker RedirMaker(RedirName, TargetObject);

		AutoRTFM::Testing::Commit([&]
		{
			FLoadPackageAsyncDelegate Delegate;
			const int32 RedirReq = LoadPackageAsync(RedirName, Delegate);

			UPackage* const Loaded = LoadPackage(nullptr, *TargetName, LOAD_None);
			REQUIRE(Loaded);
			REQUIRE(Loaded->GetFName() == FName(*TargetName));

			FlushAsyncLoading(RedirReq);
		});
	}

	SECTION("Redirect: trash a redirector package then sync-load it again in a transaction")
	{
		FString RealName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Real"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker RealMaker(RealName);

		UPackage* const RealPackage = LoadPackage(nullptr, *RealName, LOAD_None);
		REQUIRE(RealPackage);
		UObject* const RealObject = FindObject<UObject>(RealPackage, ObjectName);
		REQUIRE(RealObject);

		FString RedirName(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d_Redir"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FRedirectorScopedMaker RedirMaker(RedirName, RealObject);

		UPackage* const RedirPackage = LoadPackage(nullptr, *RedirName, LOAD_None);
		REQUIRE(RedirPackage);

		AutoRTFM::Testing::Commit([&]
		{
			TrashObject(RedirPackage);

			UPackage* const Reloaded = LoadPackage(nullptr, *RedirName, LOAD_None);
			REQUIRE(Reloaded);
			REQUIRE(Reloaded->GetFName() == FName(*RedirName));
			REQUIRE(RedirPackage != Reloaded);
		});
	}

	SECTION("PostLoad Constructs Object In Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		TPackageScopedMaker<UMyAutoRTFMTestObjectWithPostLoad> Maker(Name);

		UObject* ConstructedInPostLoad = nullptr;

		AutoRTFM::TScopedGuard<UMyAutoRTFMTestObjectWithPostLoad::FPostLoadCallback*> CallbackScope(UMyAutoRTFMTestObjectWithPostLoad::PostLoadCallback, [](UMyAutoRTFMTestObjectWithPostLoad& Obj)
		{
			AutoRTFM::Testing::Commit([&]
			{
				UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>(Obj.GetPackage(), TEXT("ConstructedInPostLoadTransaction"));
				REQUIRE(Object);
			});
		});

		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);
		REQUIRE(Package->GetFName() == FName(*Name));

		UMyAutoRTFMTestObjectWithPostLoad* const Object = FindObject<UMyAutoRTFMTestObjectWithPostLoad>(Package, ObjectName);
		REQUIRE(Object);

		ConstructedInPostLoad = FindObject<UMyAutoRTFMTestObject>(Package, TEXT("ConstructedInPostLoadTransaction"));
		REQUIRE(ConstructedInPostLoad);
	}

	SECTION("PostLoad Constructs Object In Aborted Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		TPackageScopedMaker<UMyAutoRTFMTestObjectWithPostLoad> Maker(Name);

		AutoRTFM::TScopedGuard<UMyAutoRTFMTestObjectWithPostLoad::FPostLoadCallback*> CallbackScope(UMyAutoRTFMTestObjectWithPostLoad::PostLoadCallback, [](UMyAutoRTFMTestObjectWithPostLoad& Obj)
		{
			AutoRTFM::Testing::Abort([&]
			{
				UMyAutoRTFMTestObject* const Object = NewObject<UMyAutoRTFMTestObject>(Obj.GetPackage(), TEXT("ConstructedInAbortedPostLoadTransaction"));
				REQUIRE(Object);
				AutoRTFM::AbortTransaction();
			});
		});

		UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
		REQUIRE(Package);
		REQUIRE(Package->GetFName() == FName(*Name));

		UMyAutoRTFMTestObjectWithPostLoad* const Object = FindObject<UMyAutoRTFMTestObjectWithPostLoad>(Package, ObjectName);
		REQUIRE(Object);

		// The aborted transaction's object must not exist.
		REQUIRE(FindObject<UMyAutoRTFMTestObject>(Package, TEXT("ConstructedInAbortedPostLoadTransaction")) == nullptr);
	}

#if AUTORTFMTESTS_WITH_ASSETREGISTRY
	// True if the name matches `AutoRTFMUnusedPackage`, ignoring the unique number suffix that
	// `MakeUniqueObjectName` appends when the transactionally-safe async package loader hides a
	// package that was loaded during a transactional retry (see `TransactionallySafeAsyncLoading.cpp`).
	auto IsUnusedPackageName = [](const FName Name)
	{
		return Name.IsEqual(FName(NAME_AutoRTFMUnusedPackage), ENameCase::IgnoreCase, /* bCompareNumber */ false);
	};

	// True if any asset the asset registry can currently see (on-disk or in-memory) is in a
	// package with the AutoRTFM unused-package name.
	auto IsUnusedPackageVisibleToAssetRegistry = [&IsUnusedPackageName](IAssetRegistry& AssetRegistry)
	{
		bool bFound = false;

		AssetRegistry.EnumerateAllAssets([&](const FAssetData& AssetData)
		{
			if (IsUnusedPackageName(AssetData.PackageName))
			{
				bFound = true;
				return false; // Stop iterating.
			}

			return true;
		});

		return bFound;
	};

	// True if a `UPackage` with the AutoRTFM unused-package name is resident in memory.
	auto IsUnusedPackageInMemory = [&IsUnusedPackageName]
	{
		for (TObjectIterator<UPackage> It; It; ++It)
		{
			if (IsUnusedPackageName(It->GetFName()))
			{
				return true;
			}
		}

		return false;
	};

	SECTION("Unused package is not visible in the asset registry during a retry")
	{
		IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();

		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		FPackageScopedMaker _(Name);

		// The maker garbage collected above, so any unused package left behind by another test is
		// gone, and neither memory nor the asset registry may contain one now.
		REQUIRE(!IsUnusedPackageVisibleToAssetRegistry(AssetRegistry));
		REQUIRE(!IsUnusedPackageInMemory());

		int NumAttempts = 0;
		bool bUnusedPackageWasInMemory = false;
		bool bUnusedPackageWasVisibleToAssetRegistry = false;

		AutoRTFM::Testing::Commit([&]
		{
			// This runs in the open because it records what each attempt at executing the
			// transaction observes, and those records must survive the abort caused by the sync
			// load below.
			AutoRTFM::Open([&]
			{
				NumAttempts++;
				bUnusedPackageWasInMemory |= IsUnusedPackageInMemory();
				bUnusedPackageWasVisibleToAssetRegistry |= IsUnusedPackageVisibleToAssetRegistry(AssetRegistry);
			});

			// Sync loading a package that is not resident in memory aborts the transaction, loads
			// the package, hides it under a unique `AutoRTFMUnusedPackage` name, and then retries
			// the transaction. On the retry, the checks above execute again *before* this load
			// renames the hidden package back to its real name, so they must not be able to
			// observe it.
			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);
			REQUIRE(Package->GetFName() == FName(*Name));
		});

		// The sync load must have retried the transaction, and during the retry the hidden
		// package must have been in memory under the unused-package name, but it must never have
		// appeared in the asset registry.
		REQUIRE(NumAttempts >= 2);
		REQUIRE(bUnusedPackageWasInMemory);
		REQUIRE(!bUnusedPackageWasVisibleToAssetRegistry);

		// After the commit the package is under its real name again, so neither the asset
		// registry nor the in-memory package list may contain an unused package.
		REQUIRE(!IsUnusedPackageVisibleToAssetRegistry(AssetRegistry));
		REQUIRE(!IsUnusedPackageInMemory());
	}
#endif // AUTORTFMTESTS_WITH_ASSETREGISTRY

	SECTION("PostLoad Runs Transaction")
	{
		FString Name(FString::Printf(TEXT("/Game/%dAutoRTFMTestPackage%d"), FPlatformProcess::GetCurrentProcessId(), __LINE__));
		TPackageScopedMaker<UMyAutoRTFMTestObjectWithPostLoad> Maker(Name);

		AutoRTFM::TScopedGuard<UMyAutoRTFMTestObjectWithPostLoad::FPostLoadCallback*> CallbackScope(UMyAutoRTFMTestObjectWithPostLoad::PostLoadCallback, [](UMyAutoRTFMTestObjectWithPostLoad& Obj)
		{
			AutoRTFM::Testing::Commit([&]
			{
				Obj.Value = 13;
			});
		});

		AutoRTFM::Testing::Commit([&]
		{
			UPackage* const Package = LoadPackage(nullptr, *Name, LOAD_None);
			REQUIRE(Package);
			REQUIRE(Package->GetFName() == FName(*Name));

			UMyAutoRTFMTestObjectWithPostLoad* const Object = FindObject<UMyAutoRTFMTestObjectWithPostLoad>(Package, ObjectName);
			REQUIRE(Object);

			// The post load should have ran and set this.
			REQUIRE(Object->Value == 13);
		});
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/StrongObjectPtr.h"

#include "FakeSourceControlProvider.h"
#include "SourceControlToolset.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	// Real engine asset used by GetAssetSourceControlState tests. The toolset
	// validates AssetPath against the asset registry and raises on unknown paths,
	// so tests must point at an asset that actually exists. DefaultMaterial is
	// tiny, always loaded at editor startup, and lives in /Engine so it never
	// collides with project content.
	const TCHAR* const TestAssetPath = TEXT("/Engine/EngineMaterials/DefaultMaterial");
}

BEGIN_DEFINE_SPEC(FSourceControlToolsetSpec, "AIAssistant.Toolsets.EditorToolset.SourceControlToolset",
	EAutomationTestFlags::EditorContext
	| EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)

	void ExpectNoException()
	{
		check(ExceptionHandler.IsValid());
		TestEqual(TEXT("Error"), *ExceptionHandler->GetException(), TEXT(""));
		ExceptionHandler.Reset();
	}

	void ExpectExceptionContains(const FString& ErrorMessage)
	{
		check(ExceptionHandler.IsValid());
		TestTrue(*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),
			ExceptionHandler->GetException().Contains(ErrorMessage));
		ExceptionHandler.Reset();
	}

	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;
END_DEFINE_SPEC(FSourceControlToolsetSpec)

void FSourceControlToolsetSpec::Define()
{
	using namespace UE::EditorToolset::Testing;

	// The GetAssetSourceControlState tests below run their toolset calls through
	// FToolCallExceptionHandler::CaptureErrorsIn: the toolset raises script errors
	// on invalid asset paths, and RaiseScriptError silently no-ops without a
	// Blueprint stack frame. Capturing also lets each test assert that the happy
	// path produced no unexpected exception.
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("GetAssetSourceControlState"), [this]()
	{
		It(TEXT("Reports a clean tracked asset as editable and source-controlled"), [this]()
		{
			// The fake reports IsEnabled/IsAvailable=true and the default state is
			// "tracked, not checked out by anyone" so we drive the full FetchAssetState
			// path (Execute + GetState), not the disabled/early-out branch.
			FScopedFakeSourceControl Scoped;
			FAssetSourceControlState State;
			ExceptionHandler->CaptureErrorsIn([this, &State]()
			{
				State = USourceControlToolset::GetAssetSourceControlState(TestAssetPath);
			});
			ExpectNoException();
			TestTrue(TEXT("IsSourceControlled"), State.bIsSourceControlled);
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
			TestEqual(TEXT("CheckedOutBy is empty"), State.CheckedOutBy, FString());
		});

		It(TEXT("Accepts full object path form (/Game/Foo.Foo)"), [this]()
		{
			// The dotted form must work end-to-end. Both DoesAssetExist (asset
			// registry lookup) and USourceControlHelpers::PackageFilename accept
			// it; the latter normalizes to the package path before resolving.
			FScopedFakeSourceControl Scoped;
			const FString FullObjectPath = FString::Printf(
				TEXT("%s.DefaultMaterial"), TestAssetPath);
			FAssetSourceControlState State;
			ExceptionHandler->CaptureErrorsIn([this, &FullObjectPath, &State]()
			{
				State = USourceControlToolset::GetAssetSourceControlState(FullObjectPath);
			});
			ExpectNoException();
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
		});

		It(TEXT("Reports CanEdit=false and CheckedOutBy when locked by another user"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData Seed;
			Seed.Filename = LocalPath;
			Seed.bIsCheckedOutOther = true;
			Seed.CheckedOutOther = TEXT("alice");
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(Seed));
			FAssetSourceControlState State;
			ExceptionHandler->CaptureErrorsIn([this, &State]()
			{
				State = USourceControlToolset::GetAssetSourceControlState(TestAssetPath);
			});
			ExpectNoException();
			TestFalse(TEXT("CanEdit"), State.bCanEdit);
			TestEqual(TEXT("CheckedOutBy"), State.CheckedOutBy, FString(TEXT("alice")));
			TestTrue(TEXT("IsSourceControlled"), State.bIsSourceControlled);
		});

		It(TEXT("Reports IsSourceControlled=false for an untracked local file"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData Seed;
			Seed.Filename = LocalPath;
			Seed.bIsSourceControlled = false;
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(Seed));
			FAssetSourceControlState State;
			ExceptionHandler->CaptureErrorsIn([this, &State]()
			{
				State = USourceControlToolset::GetAssetSourceControlState(TestAssetPath);
			});
			ExpectNoException();
			TestFalse(TEXT("IsSourceControlled"), State.bIsSourceControlled);
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
		});

		It(TEXT("Fails open when the synchronous status refresh fails"), [this]()
		{
			// Seed a "checked out by other" state that would normally block edit,
			// then make the sync refresh fail. The cached state must be ignored —
			// FetchAssetState should return null and GetAssetSourceControlState
			// should fail open (treat as local-only, editable).
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData Seed;
			Seed.Filename = LocalPath;
			Seed.bIsCheckedOutOther = true;
			Seed.CheckedOutOther = TEXT("alice");
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(Seed));
			Scoped.GetFake().bSyncOperationFails = true;
			FAssetSourceControlState State;
			ExceptionHandler->CaptureErrorsIn([this, &State]()
			{
				State = USourceControlToolset::GetAssetSourceControlState(TestAssetPath);
			});
			ExpectNoException();
			TestFalse(TEXT("IsSourceControlled"), State.bIsSourceControlled);
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
			TestEqual(TEXT("CheckedOutBy is empty"), State.CheckedOutBy, FString());
		});

		It(TEXT("Fails open when source control is disabled"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			FAssetSourceControlState State;
			ExceptionHandler->CaptureErrorsIn([this, &State]()
			{
				State = USourceControlToolset::GetAssetSourceControlState(TestAssetPath);
			});
			ExpectNoException();
			TestFalse(TEXT("IsSourceControlled"), State.bIsSourceControlled);
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
		});

		It(TEXT("Raises on empty AssetPath"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				USourceControlToolset::GetAssetSourceControlState(FString());
			});
			ExpectExceptionContains(TEXT("asset does not exist"));
		});

		It(TEXT("Raises on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				USourceControlToolset::GetAssetSourceControlState(
					TEXT("/Game/DoesNotExist/NoSuchAsset"));
			});
			ExpectExceptionContains(TEXT("asset does not exist"));
		});
	});

	// LoadAssetRevision and ListAssetRevisions are async but the fake fires their
	// completion delegate synchronously during Execute(), so each test inspects
	// AsyncResult state immediately after the call. The AsyncResult is held in a
	// TStrongObjectPtr until the assertion completes to prevent GC from collecting
	// the freshly-allocated UObject before we can read its fields.

	Describe(TEXT("LoadAssetRevision"), [this]()
	{
		It(TEXT("Errors on empty AssetPath"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TEXT(""), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"),
				Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(
					TEXT("/Game/DoesNotExist/NoSuchAsset"), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"),
				Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"),
				Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Errors when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the file has no history"), [this]()
		{
			// File is tracked but has never been checked in (empty history array).
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no checked-in version"),
				Result->Error.Contains(TEXT("no checked-in version")));
		});

		It(TEXT("Errors when the requested revision is not in history"), [this]()
		{
			// History contains revisions "1" and "2"; ask for "99".
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData StateData;
			StateData.History.Add({ FString(), TEXT("2") });
			StateData.History.Add({ FString(), TEXT("1") });
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("99")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions revision '99'"),
				Result->Error.Contains(TEXT("revision '99' not found")));
		});

		It(TEXT("Returns the loaded asset's path on success"), [this]()
		{
			// The fake can't materialize revision bytes on its own, but we can point
			// its Get() at an existing engine asset on disk — DiffUtils::LoadPackageForDiff
			// uses the non-temp branch and just LoadPackage's it normally. We point
			// the fake at TestAssetPath itself so it loads cleanly (the asset is
			// tiny and already in memory at editor startup).
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}

			FFakeSourceControlStateData StateData;
			FFakeAssetRevisionData R;
			R.Revision = TEXT("1");
			R.MockGetFilePath = LocalPath;
			StateData.History.Add(MoveTemp(R));
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));

			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Value names the loaded asset"),
				Result->Value.Contains(TestAssetPath));
		});
	});

	Describe(TEXT("ListAssetRevisions"), [this]()
	{
		It(TEXT("Errors on empty AssetPath"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"),
				Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(
					TEXT("/Game/DoesNotExist/NoSuchAsset")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"),
				Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"),
				Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Errors when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the file has no history"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no checked-in version"),
				Result->Error.Contains(TEXT("no checked-in version")));
		});

		It(TEXT("Returns the revision history newest-first"), [this]()
		{
			// Stage two revisions with distinct fields, then check that all per-entry
			// fields flow through to the returned FAssetRevisionInfo and that order
			// is preserved (the fake stores history newest-first, matching how
			// ISourceControlState::GetHistoryItem reports it).
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}

			const FDateTime Newer(2026, 5, 19, 10, 0, 0);
			const FDateTime Older(2026, 5, 18, 9, 0, 0);

			FFakeSourceControlStateData StateData;
			FFakeAssetRevisionData R2;
			R2.Revision = TEXT("2");
			R2.RevisionNumber = 2;
			R2.Changelist = 12346;
			R2.UserName = TEXT("alice");
			R2.Action = TEXT("edit");
			R2.Date = Newer;
			R2.Description = TEXT("Second checkin");
			StateData.History.Add(MoveTemp(R2));

			FFakeAssetRevisionData R1;
			R1.Revision = TEXT("1");
			R1.RevisionNumber = 1;
			R1.Changelist = 12345;
			R1.UserName = TEXT("bob");
			R1.Action = TEXT("add");
			R1.Date = Older;
			R1.Description = TEXT("Initial");
			StateData.History.Add(MoveTemp(R1));

			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));

			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			if (!TestEqual(TEXT("Two entries"), Result->Value.Num(), 2))
			{
				return;
			}

			const FAssetRevisionInfo& First = Result->Value[0];
			TestEqual(TEXT("First.Revision"),    First.Revision,    FString(TEXT("2")));
			TestEqual(TEXT("First.Changelist"),  First.Changelist,  12346);
			TestEqual(TEXT("First.UserName"),    First.UserName,    FString(TEXT("alice")));
			TestEqual(TEXT("First.Action"),      First.Action,      FString(TEXT("edit")));
			TestTrue(TEXT("First.Date"),         First.Date == Newer);
			TestEqual(TEXT("First.Description"), First.Description, FString(TEXT("Second checkin")));

			const FAssetRevisionInfo& Second = Result->Value[1];
			TestEqual(TEXT("Second.Revision"),    Second.Revision,    FString(TEXT("1")));
			TestEqual(TEXT("Second.Changelist"),  Second.Changelist,  12345);
			TestEqual(TEXT("Second.UserName"),    Second.UserName,    FString(TEXT("bob")));
			TestEqual(TEXT("Second.Action"),      Second.Action,      FString(TEXT("add")));
			TestTrue(TEXT("Second.Date"),         Second.Date == Older);
			TestEqual(TEXT("Second.Description"), Second.Description, FString(TEXT("Initial")));
		});
	});

	Describe(TEXT("CreateChangelist"), [this]()
	{
		// Helper: seed the fake with the test asset in a "checked out by me" state
		// so it has something pending to move into a new changelist. Returns the
		// local file path the fake was keyed on (callers can ignore the value).
		auto SeedCheckedOut = [](FScopedFakeSourceControl& Scoped) -> FString
		{
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			FFakeSourceControlStateData Seed;
			Seed.Filename = LocalPath;
			Seed.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(Seed));
			return LocalPath;
		};

		It(TEXT("Errors when description is empty"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"),
				Result->Error.Contains(TEXT("description must not be empty")));
		});

		It(TEXT("Errors when asset list is empty"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({}, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions empty list"),
				Result->Error.Contains(TEXT("at least one asset path required")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the provider does not use changelists"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bUsesChangelists = false;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions changelists"),
				Result->Error.Contains(TEXT("does not use changelists")));
		});

		It(TEXT("Errors when an asset does not exist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist(
					{ TEXT("/Game/DoesNotExist/NoSuchAsset") }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"),
				Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors when an asset has nothing pending"), [this]()
		{
			// Default fake state for the asset is "tracked but not checked out" —
			// nothing for the provider to reopen into a new changelist.
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions nothing pending"),
				Result->Error.Contains(TEXT("nothing pending")));
		});

		It(TEXT("Errors when async dispatch fails"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"),
				Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Errors when the new-changelist op fails"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"),
				Result->Error.Contains(TEXT("failed to create new changelist")));
		});

		It(TEXT("Returns the new changelist identifier on success"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().NextChangelistIdentifier = TEXT("987654");
			TStrongObjectPtr<UToolCallAsyncResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("Group these edits")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Value is the new CL identifier"),
				Result->Value, FString(TEXT("987654")));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS

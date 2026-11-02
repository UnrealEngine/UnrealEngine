// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "ISourceControlWindowsModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/StrongObjectPtr.h"

#include "FakeSourceControlProvider.h"
#include "SourceControlToolset.h"
#include "TestChangelistValidator.h"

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

	// SubmitChangelist tests: the editor's real submit override, saved while a test's is bound,
	// plus what the test's override was called with and what it replies.
	FSubmitOverrideDelegate SavedSubmitOverride;
	TArray<SSubmitOverrideParameters> SubmitOverrideCalls;
	FSubmitOverrideReply SubmitOverrideReply = FSubmitOverrideReply::Handled;

	// Makes changelist validation report Valid for the SubmitChangelist tests, rather than depending on
	// whichever validators the editor has installed.
	TUniquePtr<FScopedTestChangelistValidatorMode> ValidatorModeScope;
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::LoadAssetRevision(TEXT(""), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"),
				Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"),
				Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Errors when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the file has no history"), [this]()
		{
			// File is tracked but has never been checked in (empty history array).
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no checked-in version"),
				Result->Error.Contains(TEXT("no checked-in version")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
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

			TStrongObjectPtr<UAsyncFunctionResultString> Result(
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

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UToolCallAsyncResultAssetRevisions> Result(
				USourceControlToolset::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"),
				Result->Error.Contains(TEXT("description must not be empty")));
		});

		It(TEXT("Creates an empty changelist when no files are given"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().NextChangelistIdentifier = TEXT("987654");
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({}, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Value is the new CL identifier"), Result->Value, FString(TEXT("987654")));
			TestEqual(TEXT("No files moved"), Scoped.GetFake().LastMovedChangelistId, FString());
		});

		It(TEXT("Moves a local file path into the new changelist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalFile = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectSavedDir() / TEXT("FakeChangelistFile.cpp"));
			FFakeSourceControlStateData Seed;
			Seed.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(LocalFile, MoveTemp(Seed));
			Scoped.GetFake().NextChangelistIdentifier = TEXT("987654");
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ LocalFile }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Moved into the new changelist"),
				Scoped.GetFake().LastMovedChangelistId, FString(TEXT("987654")));
			TestEqual(TEXT("Moved the local file"), Scoped.GetFake().LastMovedFiles, TArray<FString>{ LocalFile });
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the provider does not use changelists"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bUsesChangelists = false;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions changelists"),
				Result->Error.Contains(TEXT("does not use changelists")));
		});

		It(TEXT("Errors when an asset that does not exist has nothing pending"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist(
					{ TEXT("/Game/DoesNotExist/NoSuchAsset") }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions nothing pending"),
				Result->Error.Contains(TEXT("nothing pending")));
		});

		It(TEXT("Errors when an asset has nothing pending"), [this]()
		{
			// Default fake state for the asset is "tracked but not checked out" —
			// nothing for the provider to reopen into a new changelist.
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"),
				Result->Error.Contains(TEXT("failed to create new changelist")));
		});

		It(TEXT("Includes the provider's error messages when the new-changelist op fails"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"),
				Result->Error.Contains(TEXT("failed to create new changelist")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Returns the new changelist identifier on success"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().NextChangelistIdentifier = TEXT("987654");
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::CreateChangelist({ TestAssetPath }, TEXT("Group these edits")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Value is the new CL identifier"),
				Result->Value, FString(TEXT("987654")));
		});
	});

	Describe(TEXT("ValidateChangelist"), [this]()
	{
		It(TEXT("Raises when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ValidateChangelist(TEXT("12345"));
			});
			ExpectExceptionContains(TEXT("source control is not enabled or available"));
		});

		It(TEXT("Raises when the provider does not use changelists"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bUsesChangelists = false;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ValidateChangelist(TEXT("12345"));
			});
			ExpectExceptionContains(TEXT("does not use changelists"));
		});

		It(TEXT("Reports Invalid with the validator's error when validation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			FScopedTestChangelistValidatorMode FailMode(ETestChangelistValidatorMode::Fail);
			AddExpectedError(UTestChangelistValidator::FailureText().ToString(), EAutomationExpectedErrorFlags::Contains, 0);
			FChangelistValidationResult Result;
			ExceptionHandler->CaptureErrorsIn([&Result]()
			{
				Result = USourceControlToolset::ValidateChangelist(TEXT("111"));
			});
			ExpectNoException();
			TestTrue(TEXT("Verdict is Invalid"), Result.Verdict == EDataValidationResult::Invalid);
			const FString ExpectedError = UTestChangelistValidator::FailureText().ToString();
			TestTrue(TEXT("Errors include the validator's message"),
				Result.Errors.ContainsByPredicate([&ExpectedError](const FString& Error)
				{
					return Error.Contains(ExpectedError);
				}));
		});

		It(TEXT("Reports Valid with no errors when validation passes"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			FScopedTestChangelistValidatorMode PassMode(ETestChangelistValidatorMode::Pass);
			FChangelistValidationResult Result;
			ExceptionHandler->CaptureErrorsIn([&Result]()
			{
				Result = USourceControlToolset::ValidateChangelist(TEXT("111"));
			});
			ExpectNoException();
			TestTrue(TEXT("Verdict is Valid"), Result.Verdict == EDataValidationResult::Valid);
			TestEqual(TEXT("No errors"), Result.Errors.Num(), 0);
		});

		It(TEXT("Raises when the changelist does not exist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ValidateChangelist(TEXT("12345"));
			});
			ExpectExceptionContains(TEXT("Changelist does not exist"));
		});
	});

	Describe(TEXT("ListChangelists"), [this]()
	{
		It(TEXT("Raises when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ListChangelists();
			});
			ExpectExceptionContains(TEXT("source control is not enabled or available"));
		});

		It(TEXT("Raises when the provider does not use changelists"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bUsesChangelists = false;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ListChangelists();
			});
			ExpectExceptionContains(TEXT("does not use changelists"));
		});

		It(TEXT("Raises when the changelists cannot be refreshed"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bSyncOperationFails = true;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ListChangelists();
			});
			ExpectExceptionContains(TEXT("failed to refresh the pending changelists"));
		});

		It(TEXT("Refreshes the changelists with their files and shelved files"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::ListChangelists();
			});
			ExpectNoException();
			TestTrue(TEXT("Requested files"), Scoped.GetFake().bLastChangelistsUpdateRequestedFiles);
			TestTrue(TEXT("Requested shelved files"), Scoped.GetFake().bLastChangelistsUpdateRequestedShelvedFiles);
		});

		It(TEXT("Lists the pending changelists, including the default one"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			FFakeChangelistData DefaultChangelist{ TEXT("default") };
			DefaultChangelist.bIsDefault = true;
			DefaultChangelist.bSupportsPersistentDescription = false;
			DefaultChangelist.NumFiles = 3;
			Scoped.GetFake().AddChangelist(MoveTemp(DefaultChangelist));
			FFakeChangelistData Numbered{ TEXT("111"), TEXT("Fix the thing") };
			Numbered.NumFiles = 1;
			Scoped.GetFake().AddChangelist(MoveTemp(Numbered));

			TArray<FChangelistInfo> Result;
			ExceptionHandler->CaptureErrorsIn([&Result]()
			{
				Result = USourceControlToolset::ListChangelists();
			});
			ExpectNoException();
			if (!TestEqual(TEXT("Two changelists"), Result.Num(), 2))
			{
				return;
			}
			TestEqual(TEXT("Default identifier"), Result[0].Identifier, FString(TEXT("default")));
			TestTrue(TEXT("Default is flagged"), Result[0].bIsDefault);
			TestEqual(TEXT("Default file count"), Result[0].NumFiles, 3);
			TestEqual(TEXT("Numbered identifier"), Result[1].Identifier, FString(TEXT("111")));
			TestFalse(TEXT("Numbered is not default"), Result[1].bIsDefault);
			TestEqual(TEXT("Numbered description"), Result[1].Description, FString(TEXT("Fix the thing")));
			TestEqual(TEXT("Numbered file count"), Result[1].NumFiles, 1);
		});
	});

	Describe(TEXT("GetChangelistFiles"), [this]()
	{
		It(TEXT("Raises when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::GetChangelistFiles(TEXT("111"));
			});
			ExpectExceptionContains(TEXT("source control is not enabled or available"));
		});

		It(TEXT("Raises when the changelist does not exist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::GetChangelistFiles(TEXT("111"));
			});
			ExpectExceptionContains(TEXT("Changelist does not exist"));
		});

		It(TEXT("Raises when the changelists cannot be refreshed"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bSyncOperationFails = true;
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::GetChangelistFiles(TEXT("111"));
			});
			ExpectExceptionContains(TEXT("failed to refresh the pending changelists"));
		});

		It(TEXT("Lists content and non-content files with their content paths"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString AssetFile = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), AssetFile.IsEmpty()))
			{
				return;
			}
			// Under the project's Source folder rather than Saved, which the engine mounts as a content root.
			const FString SourceFile = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectDir() / TEXT("Source/FakeChangelistFile.cpp"));
			// An absolute path in the form Mac and Linux use, outside every mounted content root.
			const FString RootedFile = TEXT("/NotAContentRoot/FakeChangelistFile.cpp");
			FFakeChangelistData Data{ TEXT("111"), TEXT("desc") };
			Data.Files = { AssetFile, SourceFile, RootedFile };
			Scoped.GetFake().AddChangelist(MoveTemp(Data));

			TArray<FChangelistFileInfo> Result;
			ExceptionHandler->CaptureErrorsIn([&Result]()
			{
				Result = USourceControlToolset::GetChangelistFiles(TEXT("111"));
			});
			ExpectNoException();
			if (!TestEqual(TEXT("Three files"), Result.Num(), 3))
			{
				return;
			}
			TestEqual(TEXT("Asset file path"), Result[0].FilePath, AssetFile);
			TestEqual(TEXT("Asset content path"), Result[0].ContentPath, FString(TestAssetPath));
			TestEqual(TEXT("Asset action"), Result[0].Action, FString(TEXT("edit")));
			TestEqual(TEXT("Source file path"), Result[1].FilePath, SourceFile);
			TestEqual(TEXT("Source file has no content path"), Result[1].ContentPath, FString());
			TestEqual(TEXT("Rooted file path"), Result[2].FilePath, RootedFile);
			TestEqual(TEXT("Rooted file outside content roots has no content path"), Result[2].ContentPath, FString());
		});
	});

	Describe(TEXT("MoveFilesToChangelist"), [this]()
	{
		// Seeds the test asset as checked out by the user, so it has something pending to move.
		auto SeedCheckedOut = [](FScopedFakeSourceControl& Scoped)
		{
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			FFakeSourceControlStateData Seed;
			Seed.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(Seed));
		};

		It(TEXT("Errors when no files are given"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), {}));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions files"), Result->Error.Contains(TEXT("at least one file required")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"), Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the changelist does not exist"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"),
				Result->Error.Contains(TEXT("changelist does not exist")));
		});

		It(TEXT("Errors when a file has nothing pending"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions nothing pending"), Result->Error.Contains(TEXT("nothing pending")));
		});

		It(TEXT("Errors when async dispatch fails"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"), Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions move failure"), Result->Error.Contains(TEXT("failed to move files")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Moves a content path into the changelist"), [this, &SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Moved into the changelist"), Scoped.GetFake().LastMovedChangelistId, FString(TEXT("111")));
			if (TestEqual(TEXT("One file moved"), Scoped.GetFake().LastMovedFiles.Num(), 1))
			{
				TestTrue(TEXT("The asset's file was moved"),
					Scoped.GetFake().LastMovedFiles[0].EndsWith(TEXT("DefaultMaterial.uasset")));
			}
		});

		It(TEXT("Moves a local file path into the changelist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalFile = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectSavedDir() / TEXT("FakeChangelistFile.cpp"));
			FFakeSourceControlStateData Seed;
			Seed.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(LocalFile, MoveTemp(Seed));
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::MoveFilesToChangelist(TEXT("111"), { LocalFile }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Moved the local file"), Scoped.GetFake().LastMovedFiles, TArray<FString>{ LocalFile });
		});
	});

	Describe(TEXT("EditChangelistDescription"), [this]()
	{
		It(TEXT("Errors when description is empty"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"),
				Result->Error.Contains(TEXT("description must not be empty")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the changelist does not exist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"),
				Result->Error.Contains(TEXT("changelist does not exist")));
		});

		It(TEXT("Errors when the changelist cannot hold a description"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			FFakeChangelistData Data{ TEXT("default") };
			Data.bSupportsPersistentDescription = false;
			Scoped.GetFake().AddChangelist(MoveTemp(Data));
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("default"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error points at CreateChangelist"),
				Result->Error.Contains(TEXT("CreateChangelist")));
			TestEqual(TEXT("Nothing was edited"), Scoped.GetFake().LastEditedDescription, FString());
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"),
				Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Errors when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions update failure"),
				Result->Error.Contains(TEXT("failed to update the description")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions update failure"),
				Result->Error.Contains(TEXT("failed to update the description")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Sets the new description on the changelist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlToolset::EditChangelistDescription(TEXT("111"), TEXT("new description")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Edited changelist"), Scoped.GetFake().LastEditedChangelistId, FString(TEXT("111")));
			TestEqual(TEXT("New description"), Scoped.GetFake().LastEditedDescription, FString(TEXT("new description")));
		});
	});

	Describe(TEXT("SubmitChangelist"), [this]()
	{
		// The editor may already have a real Submit Tool bound to the submit override. Swap in
		// the test's delegate (or none) for each test and restore the original afterwards.
		BeforeEach([this]()
		{
			SavedSubmitOverride = ISourceControlWindowsModule::Get().SubmitOverrideDelegate;
			ISourceControlWindowsModule::Get().SubmitOverrideDelegate.Unbind();
			SubmitOverrideCalls.Reset();
			SubmitOverrideReply = FSubmitOverrideReply::Handled;
			ValidatorModeScope = MakeUnique<FScopedTestChangelistValidatorMode>(ETestChangelistValidatorMode::Pass);
		});

		AfterEach([this]()
		{
			ValidatorModeScope.Reset();
			ISourceControlWindowsModule::Get().SubmitOverrideDelegate = SavedSubmitOverride;
		});

		auto BindSubmitOverride = [this]()
		{
			ISourceControlWindowsModule::Get().SubmitOverrideDelegate.BindLambda(
				[this](const SSubmitOverrideParameters& Parameters)
				{
					SubmitOverrideCalls.Add(Parameters);
					return SubmitOverrideReply;
				});
		};

		It(TEXT("Errors when source control is unavailable"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control is not enabled or available")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the changelist does not exist"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"),
				Result->Error.Contains(TEXT("changelist does not exist")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the changelists cannot be refreshed"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bSyncOperationFails = true;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the refresh"),
				Result->Error.Contains(TEXT("failed to refresh the pending changelists")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the changelist has no files"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			FFakeChangelistData Data{ TEXT("111"), TEXT("desc") };
			Data.NumFiles = 0;
			Scoped.GetFake().AddChangelist(MoveTemp(Data));
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no files"), Result->Error.Contains(TEXT("no files to submit")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the submit override reports an error"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			SubmitOverrideReply = FSubmitOverrideReply::Error;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions failure to start"), Result->Error.Contains(TEXT("failed to start")));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Passes the changelist and its description to the submit override"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("Fix the thing") });
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Reports the changelist is not yet submitted"),
				Result->Value.Contains(TEXT("not submitted yet")));
			TestEqual(TEXT("Not submitted directly"), Scoped.GetFake().LastSubmittedChangelistId, FString());
			if (!TestEqual(TEXT("Submit override called once"), SubmitOverrideCalls.Num(), 1))
			{
				return;
			}
			const SSubmitOverrideParameters& Parameters = SubmitOverrideCalls[0];
			TestEqual(TEXT("Description"), Parameters.Description, FString(TEXT("Fix the thing")));
			if (TestTrue(TEXT("Submits by changelist identifier"), Parameters.ToSubmit.HasSubtype<FString>()))
			{
				TestEqual(TEXT("Identifier"), Parameters.ToSubmit.GetSubtype<FString>(), FString(TEXT("111")));
			}
		});

		It(TEXT("Submits directly when no submit override is registered"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("Fix the thing") });
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Reports the changelist as submitted"),
				Result->Value.Contains(TEXT("Submitted changelist 111")));
			TestEqual(TEXT("Submitted changelist"), Scoped.GetFake().LastSubmittedChangelistId, FString(TEXT("111")));
			TestEqual(TEXT("Submitted description"), Scoped.GetFake().LastSubmittedDescription, FString(TEXT("Fix the thing")));
		});

		It(TEXT("Submits directly when the submit override does not support the provider"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("Fix the thing") });
			SubmitOverrideReply = FSubmitOverrideReply::ProviderNotSupported;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Submit override was tried"), SubmitOverrideCalls.Num(), 1);
			TestEqual(TEXT("Submitted changelist"), Scoped.GetFake().LastSubmittedChangelistId, FString(TEXT("111")));
		});

		It(TEXT("Errors on a direct submit when the changelist has no description"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("") });
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"), Result->Error.Contains(TEXT("has no description")));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Errors with the validation errors and does not call the submit override when validation fails"), [this, BindSubmitOverride]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			BindSubmitOverride();
			FScopedTestChangelistValidatorMode FailMode(ETestChangelistValidatorMode::Fail);
			AddExpectedError(UTestChangelistValidator::FailureText().ToString(), EAutomationExpectedErrorFlags::Contains, 0);
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error says validation failed"), Result->Error.Contains(TEXT("did not pass validation")));
			TestTrue(TEXT("Error includes the validator's message"),
				Result->Error.Contains(UTestChangelistValidator::FailureText().ToString()));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Errors with the validation errors and does not submit directly when validation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			FScopedTestChangelistValidatorMode FailMode(ETestChangelistValidatorMode::Fail);
			AddExpectedError(UTestChangelistValidator::FailureText().ToString(), EAutomationExpectedErrorFlags::Contains, 0);
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error says validation failed"), Result->Error.Contains(TEXT("did not pass validation")));
			TestTrue(TEXT("Error includes the validator's message"),
				Result->Error.Contains(UTestChangelistValidator::FailureText().ToString()));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Includes the provider's error messages when a direct submit fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no"), INVTEXT("resolve required") };
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions submit failure"), Result->Error.Contains(TEXT("failed to submit")));
			TestTrue(TEXT("Error includes the first provider message"), Result->Error.Contains(TEXT("p4 says no")));
			TestTrue(TEXT("Error includes the second provider message"), Result->Error.Contains(TEXT("resolve required")));
		});

		It(TEXT("Errors on a direct submit when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions dispatch"), Result->Error.Contains(TEXT("failed to dispatch")));
		});

		It(TEXT("Errors on a direct submit when the check-in fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlToolset::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions submit failure"), Result->Error.Contains(TEXT("failed to submit")));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});
	});
	Describe(TEXT("LoadAssetFromFile"), [this]()
	{
		It(TEXT("Loads a copy of an asset file and returns its temporary content path"), [this]()
		{
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			FString LoadedPath;
			ExceptionHandler->CaptureErrorsIn([this, &LocalPath, &LoadedPath]()
			{
				LoadedPath = USourceControlToolset::LoadAssetFromFile(LocalPath, TestAssetPath);
			});
			ExpectNoException();
			TestTrue(TEXT("Path is a temporary package"), LoadedPath.StartsWith(TEXT("/Temp/")));
			TestTrue(TEXT("Asset is loaded"), FindObject<UObject>(nullptr, *LoadedPath) != nullptr);
		});

		It(TEXT("Raises when the file extension is not a package extension"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::LoadAssetFromFile(TEXT("C:/Temp/NotAnAsset.txt"), FString());
			});
			ExpectExceptionContains(TEXT("is not a .uasset or .umap file"));
		});

		It(TEXT("Raises when the file does not exist"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([]()
			{
				USourceControlToolset::LoadAssetFromFile(TEXT("C:/Temp/DoesNotExist.uasset"), FString());
			});
			ExpectExceptionContains(TEXT("file does not exist"));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.

#include "HAL/Platform.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Features/IModularFeatures.h"
#include "ISourceControlModule.h"
#include "Misc/Paths.h"
#include "Misc/Timespan.h"
#include "SourceControlHelpers.h"
#include "SourceControlModule.h"
#include "SourceControlSubmitOverride.h"
#include "SourceControlTestPermissionProvider.h"
#include "Tests/FakeSourceControlProvider.h"
#include "ToolsetCore/ToolsetPermissionProvider.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetRegistrar.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace
{
	// Real engine asset the fake provider is keyed on. DefaultMaterial is tiny, always loaded at editor
	// startup, and lives in /Engine so it never collides with project content.
	const TCHAR* const TestAssetPath = TEXT("/Engine/EngineMaterials/DefaultMaterial");
#if WITH_EDITOR
	const TCHAR* const ValidatorErrorText = TEXT("fake validator error");
#endif

	// Holds what a latent ValidateChangelist test needs until its result completes.
	struct FPendingValidation
	{
		UE::SourceControl::Testing::FScopedFakeSourceControl SourceControl;
		UE::SourceControl::Testing::FScopedFakeChangelistValidation Validation{ EDataValidationResult::Valid };
		TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result;
	};
}

BEGIN_DEFINE_SPEC(FSourceControlHelpersSpec, "Editor.SourceControl.Helpers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call does not have.
	FString CaptureRaisedErrors(TFunction<void()> Call) const
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void ExpectRaised(const FString& ExpectedMessage, TFunction<void()> Call)
	{
		TestTrue(*FString::Printf(TEXT("Raises '%s'"), *ExpectedMessage),
			CaptureRaisedErrors(MoveTemp(Call)).Contains(ExpectedMessage));
	}

	void ExpectNoneRaised(TFunction<void()> Call)
	{
		TestEqual(TEXT("Raised error"), CaptureRaisedErrors(MoveTemp(Call)), FString());
	}

#if WITH_EDITOR
	// SubmitChangelist tests: the editor's real submit override, saved while a test's is bound,
	// plus what the test's override was called with and what it replies.
	FSubmitOverrideDelegate SavedSubmitOverride;
	TArray<SSubmitOverrideParameters> SubmitOverrideCalls;
	FSubmitOverrideReply SubmitOverrideReply = FSubmitOverrideReply::Handled;

	// Makes changelist validation report Valid for the SubmitChangelist tests, rather than depending on
	// whichever validators the editor has installed.
	TUniquePtr<UE::SourceControl::Testing::FScopedFakeChangelistValidation> ValidationScope;
#endif

	// Validation waits for the asset registry to finish scanning, so these tests expect it to be idle.
	bool IsAssetRegistryIdle()
	{
		const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (AssetRegistry && AssetRegistry->IsLoadingAssets())
		{
			AddWarning(TEXT("Skipped: the asset registry is still scanning, which validation waits for"));
			return false;
		}
		return true;
	}
END_DEFINE_SPEC(FSourceControlHelpersSpec)

void FSourceControlHelpersSpec::Define()
{
	using namespace UE::SourceControl::Testing;

	// The fake provider fires async completion delegates synchronously during Execute(), so each test
	// reads its async result right after the call. A TStrongObjectPtr keeps the result from being
	// collected before the assertions run.

	Describe(TEXT("ListAssetRevisions"), [this]()
	{
		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"), Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors on an empty AssetPath"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the missing asset"), Result->Error.Contains(TEXT("Asset does not exist")));
		});

		It(TEXT("Errors on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TEXT("/Game/DoesNotExist/NoSuchAsset")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the missing asset"), Result->Error.Contains(TEXT("Asset does not exist")));
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the history query failure"), Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the file has no history"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no checked-in version"), Result->Error.Contains(TEXT("no checked-in version")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Fails once when the provider fails the operation and also fails the dispatch"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFailsAndDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Returns the revision history newest-first"), [this]()
		{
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
			R1.Changelist = INDEX_NONE;
			R1.UserName = TEXT("bob");
			R1.Action = TEXT("add");
			R1.Date = Older;
			R1.Description = TEXT("Initial");
			StateData.History.Add(MoveTemp(R1));

			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));

			TStrongObjectPtr<UAsyncFunctionResultSourceControlRevisions> Result(
				USourceControlHelpers::ListAssetRevisions(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			if (!TestEqual(TEXT("Two entries"), Result->Value.Num(), 2))
			{
				return;
			}

			const FSourceControlRevisionInfo& First = Result->Value[0];
			TestEqual(TEXT("First.Revision"), First.Revision, FString(TEXT("2")));
			TestEqual(TEXT("First.Changelist"), First.Changelist, 12346);
			TestEqual(TEXT("First.UserName"), First.UserName, FString(TEXT("alice")));
			TestEqual(TEXT("First.Action"), First.Action, FString(TEXT("edit")));
			TestTrue(TEXT("First.Date"), First.Date == Newer);
			TestEqual(TEXT("First.Description"), First.Description, FString(TEXT("Second checkin")));

			const FSourceControlRevisionInfo& Second = Result->Value[1];
			TestEqual(TEXT("Second.Revision"), Second.Revision, FString(TEXT("1")));
			TestEqual(TEXT("Second.Changelist is -1 when the provider has none"), Second.Changelist, -1);
			TestEqual(TEXT("Second.UserName"), Second.UserName, FString(TEXT("bob")));
			TestEqual(TEXT("Second.Action"), Second.Action, FString(TEXT("add")));
			TestTrue(TEXT("Second.Date"), Second.Date == Older);
			TestEqual(TEXT("Second.Description"), Second.Description, FString(TEXT("Initial")));
		});
	});

	Describe(TEXT("GetCheckedOutAssets"), [this]()
	{
		It(TEXT("Lists the content path of a checked-out asset and omits non-content files"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString AssetFile = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), AssetFile.IsEmpty()))
			{
				return;
			}
			const FString SourceFile = FPaths::ConvertRelativePathToFull(
				FPaths::ProjectDir() / TEXT("Source/FakeChangelistFile.cpp"));
			FFakeSourceControlStateData AssetState;
			AssetState.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(AssetFile, MoveTemp(AssetState));
			FFakeSourceControlStateData SourceState;
			SourceState.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(SourceFile, MoveTemp(SourceState));

			TArray<FString> Result;
			ExpectNoneRaised([&Result]()
			{
				Result = USourceControlHelpers::GetCheckedOutAssets();
			});
			TestEqual(TEXT("Only the asset is listed"), Result, TArray<FString>{ TestAssetPath });
		});

		It(TEXT("Omits an absolute path outside every mounted content root"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			FFakeSourceControlStateData UnmappedState;
			UnmappedState.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(TEXT("/tmp/Foo.uasset"), MoveTemp(UnmappedState));

			TArray<FString> Result;
			ExpectNoneRaised([&Result]()
			{
				Result = USourceControlHelpers::GetCheckedOutAssets();
			});
			TestTrue(TEXT("Nothing is listed"), Result.IsEmpty());
		});
	});

	Describe(TEXT("ListChangelists"), [this]()
	{
		It(TEXT("Raises when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			ExpectRaised(TEXT("source control is not enabled or available"), []()
			{
				USourceControlHelpers::ListChangelists();
			});
		});

		It(TEXT("Raises when the provider does not use changelists"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bUsesChangelists = false;
			ExpectRaised(TEXT("does not use changelists"), []()
			{
				USourceControlHelpers::ListChangelists();
			});
		});

		It(TEXT("Raises when the changelists cannot be refreshed"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bSyncOperationFails = true;
			ExpectRaised(TEXT("failed to refresh the pending changelists"), []()
			{
				USourceControlHelpers::ListChangelists();
			});
		});

		It(TEXT("Refreshes the changelists with their files and shelved files"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			ExpectNoneRaised([]()
			{
				USourceControlHelpers::ListChangelists();
			});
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

			TArray<FSourceControlChangelistInfo> Result;
			ExpectNoneRaised([&Result]()
			{
				Result = USourceControlHelpers::ListChangelists();
			});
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
			ExpectRaised(TEXT("source control is not enabled or available"), []()
			{
				USourceControlHelpers::GetChangelistFiles(TEXT("111"));
			});
		});

		It(TEXT("Raises when the changelist does not exist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExpectRaised(TEXT("changelist does not exist"), []()
			{
				USourceControlHelpers::GetChangelistFiles(TEXT("111"));
			});
		});

		It(TEXT("Raises when the changelists cannot be refreshed"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bSyncOperationFails = true;
			ExpectRaised(TEXT("failed to refresh the pending changelists"), []()
			{
				USourceControlHelpers::GetChangelistFiles(TEXT("111"));
			});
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
			FFakeChangelistData Data{ TEXT("111"), TEXT("desc") };
			Data.Files = { AssetFile, SourceFile };
			Scoped.GetFake().AddChangelist(MoveTemp(Data));

			TArray<FSourceControlChangelistFileInfo> Result;
			ExpectNoneRaised([&Result]()
			{
				Result = USourceControlHelpers::GetChangelistFiles(TEXT("111"));
			});
			if (!TestEqual(TEXT("Two files"), Result.Num(), 2))
			{
				return;
			}
			TestEqual(TEXT("Asset file path"), Result[0].FilePath, AssetFile);
			TestEqual(TEXT("Asset content path"), Result[0].ContentPath, FString(TestAssetPath));
			TestEqual(TEXT("Asset action"), Result[0].Action, FString(TEXT("edit")));
			TestEqual(TEXT("Source file path"), Result[1].FilePath, SourceFile);
			TestEqual(TEXT("Source file has no content path"), Result[1].ContentPath, FString());
		});

		It(TEXT("Gives no content path to an absolute path outside every mounted content root"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			FFakeChangelistData Data{ TEXT("111"), TEXT("desc") };
			Data.Files = { TEXT("/tmp/Foo.uasset") };
			Scoped.GetFake().AddChangelist(MoveTemp(Data));

			TArray<FSourceControlChangelistFileInfo> Result;
			ExpectNoneRaised([&Result]()
			{
				Result = USourceControlHelpers::GetChangelistFiles(TEXT("111"));
			});
			if (!TestEqual(TEXT("One file"), Result.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("File path"), Result[0].FilePath, FString(TEXT("/tmp/Foo.uasset")));
			TestEqual(TEXT("No content path"), Result[0].ContentPath, FString());
		});
	});

	Describe(TEXT("CreateChangelist"), [this]()
	{
		// Seeds the test asset as checked out by the user, so it has something pending to move.
		auto SeedCheckedOut = [](FScopedFakeSourceControl& Scoped)
		{
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			FFakeSourceControlStateData Seed;
			Seed.Filename = LocalPath;
			Seed.bIsCheckedOut = true;
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(Seed));
		};

		It(TEXT("Errors when description is empty"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"), Result->Error.Contains(TEXT("description must not be empty")));
		});

		It(TEXT("Creates an empty changelist when no files are given"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().NextChangelistIdentifier = TEXT("987654");
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({}, TEXT("desc")));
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
				USourceControlHelpers::CreateChangelist({ LocalFile }, TEXT("desc")));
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
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"), Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the provider does not use changelists"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bUsesChangelists = false;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions changelists"), Result->Error.Contains(TEXT("does not use changelists")));
		});

		It(TEXT("Errors when an asset that does not exist has nothing pending"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TEXT("/Game/DoesNotExist/NoSuchAsset") }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions nothing pending"), Result->Error.Contains(TEXT("nothing pending")));
		});

		It(TEXT("Errors when an asset has nothing pending"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions nothing pending"), Result->Error.Contains(TEXT("nothing pending")));
		});

		It(TEXT("Errors when async dispatch fails"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"), Result->Error.Contains(TEXT("failed to create new changelist")));
		});

		It(TEXT("Errors when the new-changelist op fails"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"), Result->Error.Contains(TEXT("failed to create new changelist")));
		});

		It(TEXT("Includes the provider's error messages when the new-changelist op fails"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"), Result->Error.Contains(TEXT("failed to create new changelist")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Fails once when the provider fails the operation and also fails the dispatch"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().bAsyncOperationFailsAndDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("desc")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions create failure"), Result->Error.Contains(TEXT("failed to create new changelist")));
		});

		It(TEXT("Returns the new changelist identifier on success"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().NextChangelistIdentifier = TEXT("987654");
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::CreateChangelist({ TestAssetPath }, TEXT("Group these edits")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Value is the new CL identifier"), Result->Value, FString(TEXT("987654")));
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
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), {}));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions files"), Result->Error.Contains(TEXT("at least one file required")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"), Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the changelist does not exist"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"), Result->Error.Contains(TEXT("changelist does not exist")));
		});

		It(TEXT("Errors when a file has nothing pending"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions nothing pending"), Result->Error.Contains(TEXT("nothing pending")));
		});

		It(TEXT("Errors when async dispatch fails"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions move failure"), Result->Error.Contains(TEXT("failed to move files")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions move failure"), Result->Error.Contains(TEXT("failed to move files")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Fails once when the provider fails the operation and also fails the dispatch"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFailsAndDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions move failure"), Result->Error.Contains(TEXT("failed to move files")));
		});

		It(TEXT("Moves a content path into the changelist"), [this, SeedCheckedOut]()
		{
			FScopedFakeSourceControl Scoped;
			SeedCheckedOut(Scoped);
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { TestAssetPath }));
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
				USourceControlHelpers::MoveFilesToChangelist(TEXT("111"), { LocalFile }));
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
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"), Result->Error.Contains(TEXT("description must not be empty")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"), Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when the changelist does not exist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"), Result->Error.Contains(TEXT("changelist does not exist")));
		});

		It(TEXT("Errors when the changelist cannot hold a description"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			FFakeChangelistData Data{ TEXT("default") };
			Data.bSupportsPersistentDescription = false;
			Scoped.GetFake().AddChangelist(MoveTemp(Data));
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("default"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error points at CreateChangelist"), Result->Error.Contains(TEXT("CreateChangelist")));
			TestEqual(TEXT("Nothing was edited"), Scoped.GetFake().LastEditedDescription, FString());
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions update failure"), Result->Error.Contains(TEXT("failed to update the description")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions update failure"), Result->Error.Contains(TEXT("failed to update the description")));
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Fails once when the provider fails the operation and also fails the dispatch"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			Scoped.GetFake().bAsyncOperationFailsAndDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("new")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions update failure"), Result->Error.Contains(TEXT("failed to update the description")));
		});

		It(TEXT("Sets the new description on the changelist"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("old") });
			TStrongObjectPtr<UAsyncFunctionResultVoid> Result(
				USourceControlHelpers::EditChangelistDescription(TEXT("111"), TEXT("new description")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Edited changelist"), Scoped.GetFake().LastEditedChangelistId, FString(TEXT("111")));
			TestEqual(TEXT("New description"), Scoped.GetFake().LastEditedDescription, FString(TEXT("new description")));
		});
	});

	Describe(TEXT("ValidateChangelist"), [this]()
	{
		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			FScopedFakeChangelistValidation Validation(EDataValidationResult::Valid);
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result(
				USourceControlHelpers::ValidateChangelist(TEXT("12345")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control is not enabled or available")));
		});

		It(TEXT("Errors when the provider does not use changelists"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			FScopedFakeChangelistValidation Validation(EDataValidationResult::Valid);
			Scoped.GetFake().bUsesChangelists = false;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result(
				USourceControlHelpers::ValidateChangelist(TEXT("12345")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions changelists"), Result->Error.Contains(TEXT("does not use changelists")));
		});

		It(TEXT("Errors when the changelist does not exist"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			FScopedFakeChangelistValidation Validation(EDataValidationResult::Valid);
			TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result(
				USourceControlHelpers::ValidateChangelist(TEXT("12345")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"), Result->Error.Contains(TEXT("changelist does not exist")));
		});

		It(TEXT("Errors when no validator is registered"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			FScopedFakeChangelistValidation NoValidation;
			TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result(
				USourceControlHelpers::ValidateChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the missing validator"), Result->Error.Contains(TEXT("no changelist validator is registered")));
		});

		It(TEXT("Reports Invalid with the validator's error when validation fails"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			FScopedFakeChangelistValidation Validation(EDataValidationResult::Invalid, { INVTEXT("bad asset") });
			TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result(
				USourceControlHelpers::ValidateChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Verdict is Invalid"), Result->Value.Verdict == EDataValidationResult::Invalid);
			TestEqual(TEXT("Errors"), Result->Value.Errors, TArray<FString>{ TEXT("bad asset") });
		});

		It(TEXT("Reports Valid with no errors when validation passes, asking for a silent run"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			FScopedFakeChangelistValidation Validation(EDataValidationResult::Valid);
			TStrongObjectPtr<UAsyncFunctionResultSourceControlChangelistValidation> Result(
				USourceControlHelpers::ValidateChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Verdict is Valid"), Result->Value.Verdict == EDataValidationResult::Valid);
			TestEqual(TEXT("No errors"), Result->Value.Errors.Num(), 0);
			TestEqual(TEXT("Validated the changelist"), Validation.ValidatedChangelistIds, TArray<FString>{ TEXT("111") });
			TestTrue(TEXT("Asked for a silent run"), Validation.bLastValidationWasSilent);
		});

		LatentIt(TEXT("Completes once the asset registry has finished scanning"), FTimespan::FromSeconds(120),
			[this](const FDoneDelegate& Done)
		{
			TSharedRef<FPendingValidation> Pending = MakeShared<FPendingValidation>();
			Pending->SourceControl.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Pending->Result.Reset(USourceControlHelpers::ValidateChangelist(TEXT("111")));

			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[this, Pending, Done](float)
				{
					if (!Pending->Result->bIsComplete)
					{
						return true;
					}
					TestEqual(TEXT("No error"), Pending->Result->Error, FString());
					TestTrue(TEXT("Verdict is Valid"), Pending->Result->Value.Verdict == EDataValidationResult::Valid);
					const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
					TestTrue(TEXT("Asset registry finished scanning before validation ran"),
						!AssetRegistry || !AssetRegistry->IsLoadingAssets());
					Done.ExecuteIfBound();
					return false;
				}), 0.1f);
		});
	});

	Describe(TEXT("QueryFileState"), [this]()
	{
		It(TEXT("Reports an invalid state instead of the cached one when the refresh fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData StateData;
			StateData.Filename = LocalPath;
			StateData.bIsCheckedOutOther = true;
			StateData.CheckedOutOther = TEXT("alice");
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));
			Scoped.GetFake().bSyncOperationFails = true;

			const FSourceControlState State = USourceControlHelpers::QueryFileState(LocalPath, /*bSilent=*/true);

			TestFalse(TEXT("bIsValid"), State.bIsValid);
			TestFalse(TEXT("Cached checked-out-by-other is not reported"), State.bIsCheckedOutOther);
			TestFalse(TEXT("Filename is set"), State.Filename.IsEmpty());
		});

		It(TEXT("Reports the provider's message when the refresh fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			Scoped.GetFake().bSyncOperationFails = true;

			const FSourceControlState State = USourceControlHelpers::QueryFileState(LocalPath, /*bSilent=*/true);

			TestFalse(TEXT("bIsValid"), State.bIsValid);
			TestTrue(TEXT("Last error includes the provider's message"),
				USourceControlHelpers::LastErrorMsg().ToString().Contains(TEXT("p4 says no")));
		});
	});

	Describe(TEXT("GetAssetSourceControlState"), [this]()
	{
		It(TEXT("Reports a clean tracked asset as editable and source-controlled"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			FSourceControlAssetState State;
			ExpectNoneRaised([&State]()
			{
				State = USourceControlHelpers::GetAssetSourceControlState(TestAssetPath);
			});
			TestTrue(TEXT("IsSourceControlled"), State.bIsSourceControlled);
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
			TestEqual(TEXT("CheckedOutBy is empty"), State.CheckedOutBy, FString());
		});

		It(TEXT("Accepts the full object path form and queries the package file"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData StateData;
			StateData.Filename = LocalPath;
			StateData.bIsCheckedOutOther = true;
			StateData.CheckedOutOther = TEXT("alice");
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));

			const FString FullObjectPath = FString::Printf(TEXT("%s.DefaultMaterial"), TestAssetPath);
			FSourceControlAssetState State;
			ExpectNoneRaised([&State, &FullObjectPath]()
			{
				State = USourceControlHelpers::GetAssetSourceControlState(FullObjectPath);
			});
			TestFalse(TEXT("CanEdit reflects the package file's state"), State.bCanEdit);
			TestEqual(TEXT("CheckedOutBy"), State.CheckedOutBy, FString(TEXT("alice")));
		});

		It(TEXT("Reports CanEdit false and CheckedOutBy when locked by another user"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData StateData;
			StateData.Filename = LocalPath;
			StateData.bIsCheckedOutOther = true;
			StateData.CheckedOutOther = TEXT("alice");
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));
			FSourceControlAssetState State;
			ExpectNoneRaised([&State]()
			{
				State = USourceControlHelpers::GetAssetSourceControlState(TestAssetPath);
			});
			TestFalse(TEXT("CanEdit"), State.bCanEdit);
			TestEqual(TEXT("CheckedOutBy"), State.CheckedOutBy, FString(TEXT("alice")));
			TestTrue(TEXT("IsSourceControlled"), State.bIsSourceControlled);
		});

		It(TEXT("Reports IsSourceControlled false for an untracked file without raising"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData StateData;
			StateData.Filename = LocalPath;
			StateData.bIsSourceControlled = false;
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));
			FSourceControlAssetState State;
			ExpectNoneRaised([&State]()
			{
				State = USourceControlHelpers::GetAssetSourceControlState(TestAssetPath);
			});
			TestFalse(TEXT("IsSourceControlled"), State.bIsSourceControlled);
			TestTrue(TEXT("CanEdit"), State.bCanEdit);
		});

		It(TEXT("Raises when source control is disabled"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			ExpectRaised(TEXT("cannot read the source-control state"), []()
			{
				USourceControlHelpers::GetAssetSourceControlState(TestAssetPath);
			});
		});

		It(TEXT("Raises and does not report the cached state when the refresh fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}
			FFakeSourceControlStateData StateData;
			StateData.Filename = LocalPath;
			StateData.bIsCheckedOutOther = true;
			StateData.CheckedOutOther = TEXT("alice");
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			Scoped.GetFake().bSyncOperationFails = true;

			FSourceControlAssetState State;
			ExpectRaised(TEXT("cannot read the source-control state"), [&State]()
			{
				State = USourceControlHelpers::GetAssetSourceControlState(TestAssetPath);
			});
			TestEqual(TEXT("CheckedOutBy is not the cached value"), State.CheckedOutBy, FString());
			TestFalse(TEXT("IsSourceControlled"), State.bIsSourceControlled);
		});

		It(TEXT("Raises on an empty AssetPath"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExpectRaised(TEXT("Asset does not exist"), []()
			{
				USourceControlHelpers::GetAssetSourceControlState(TEXT(""));
			});
		});

		It(TEXT("Raises on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			ExpectRaised(TEXT("Asset does not exist"), []()
			{
				USourceControlHelpers::GetAssetSourceControlState(TEXT("/Game/DoesNotExist/NoSuchAsset"));
			});
		});
	});

	Describe(TEXT("Toolset"), [this]()
	{
		It(TEXT("Is hidden when the host restricts tools"), [this]()
		{
			TStrongObjectPtr<USourceControlTestPermissionProvider> Provider(NewObject<USourceControlTestPermissionProvider>());
			Provider->bRestricted = true;
			TestTrue(TEXT("Hidden"), IToolsetProvider::Execute_IsToolsetHidden(
				GetDefault<USourceControlHelpers>(), TScriptInterface<IToolsetPermissionProvider>(Provider.Get())));
		});

		It(TEXT("Is visible when the host does not restrict tools"), [this]()
		{
			TStrongObjectPtr<USourceControlTestPermissionProvider> Provider(NewObject<USourceControlTestPermissionProvider>());
			TestFalse(TEXT("Hidden"), IToolsetProvider::Execute_IsToolsetHidden(
				GetDefault<USourceControlHelpers>(), TScriptInterface<IToolsetPermissionProvider>(Provider.Get())));
		});

		It(TEXT("Is hidden when there is no permission provider"), [this]()
		{
			TestTrue(TEXT("Hidden"), IToolsetProvider::Execute_IsToolsetHidden(
				GetDefault<USourceControlHelpers>(), TScriptInterface<IToolsetPermissionProvider>()));
		});

#if WITH_EDITOR
		It(TEXT("Is registered with the toolset registrar while the module is loaded"), [this]()
		{
			if (!IModularFeatures::Get().IsModularFeatureAvailable(UE::Toolset::IToolsetRegistrar::ModularFeatureName))
			{
				AddWarning(TEXT("Skipped: no toolset registrar is loaded"));
				return;
			}
			TestTrue(TEXT("Registered"), FSourceControlModule::Get().IsHelpersToolsetRegistered());
		});
#endif

#if WITH_EDITOR
		It(TEXT("Exposes exactly the expected AICallable functions"), [this]()
		{
			TSet<FName> Actual;
			for (TFieldIterator<UFunction> FunctionIt(USourceControlHelpers::StaticClass(), EFieldIterationFlags::None); FunctionIt; ++FunctionIt)
			{
				if (FunctionIt->HasMetaData(TEXT("AICallable")))
				{
					Actual.Add(FunctionIt->GetFName());
				}
			}
			const TSet<FName> Expected = {
				TEXT("GetAssetSourceControlState"),
				TEXT("ListAssetRevisions"),
				TEXT("GetCheckedOutAssets"),
				TEXT("ListChangelists"),
				TEXT("GetChangelistFiles"),
				TEXT("CreateChangelist"),
				TEXT("MoveFilesToChangelist"),
				TEXT("EditChangelistDescription"),
				TEXT("ValidateChangelist"),
				TEXT("SubmitChangelist"),
				TEXT("LoadAssetRevision"),
				TEXT("LoadAssetFromFile"),
			};
			TestTrue(TEXT("AICallable functions are the expected set"), Actual.Num() == Expected.Num() && Actual.Includes(Expected));
		});
#endif
	});

#if WITH_EDITOR
	Describe(TEXT("LoadAssetRevision"), [this]()
	{
		It(TEXT("Errors on empty AssetPath"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TEXT(""), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"), Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors on a nonexistent asset path"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(
				USourceControlHelpers::LoadAssetRevision(TEXT("/Game/DoesNotExist/NoSuchAsset"), TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing asset"), Result->Error.Contains(TEXT("asset does not exist")));
		});

		It(TEXT("Errors when source control is unavailable"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"), Result->Error.Contains(TEXT("source control")));
		});

		It(TEXT("Errors when async dispatch fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the history query failure"), Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Fails once when the provider fails the operation and also fails the dispatch"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFailsAndDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions query failure"),
				Result->Error.Contains(TEXT("failed to query source control history")));
		});

		It(TEXT("Errors when the file has no history"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no checked-in version"), Result->Error.Contains(TEXT("no checked-in version")));
		});

		It(TEXT("Includes the provider's error messages when the async operation fails"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no") };
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error includes the provider's message"), Result->Error.Contains(TEXT("p4 says no")));
		});

		It(TEXT("Errors when the requested revision is not in history"), [this]()
		{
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
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("99")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions revision '99'"), Result->Error.Contains(TEXT("revision '99' not found")));
		});

		It(TEXT("Returns the loaded asset's path on success"), [this]()
		{
			// The fake cannot produce revision bytes, so its Get() points at the asset's own file on disk,
			// which USourceControlHelpers::LoadPackageForDiff loads as a normal package.
			FScopedFakeSourceControl Scoped;
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			if (!TestFalse(TEXT("PackageFilename resolves the asset path"), LocalPath.IsEmpty()))
			{
				return;
			}

			FFakeSourceControlStateData StateData;
			FFakeAssetRevisionData Revision;
			Revision.Revision = TEXT("1");
			Revision.MockGetFilePath = LocalPath;
			StateData.History.Add(MoveTemp(Revision));
			Scoped.GetFake().SetStateFor(LocalPath, MoveTemp(StateData));

			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::LoadAssetRevision(TestAssetPath, TEXT("")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Value names the loaded asset"), Result->Value.Contains(TestAssetPath));
		});
	});

	Describe(TEXT("LoadAssetFromFile"), [this]()
	{
		It(TEXT("Loads a copy of an asset file and returns its temporary object path"), [this]()
		{
			const FString LocalPath = USourceControlHelpers::PackageFilename(TestAssetPath);
			FString LoadedPath;
			ExpectNoneRaised([&LocalPath, &LoadedPath, AssetPath = TestAssetPath]()
			{
				LoadedPath = USourceControlHelpers::LoadAssetFromFile(LocalPath, AssetPath);
			});
			TestTrue(TEXT("Path is a temporary package"), LoadedPath.StartsWith(TEXT("/Temp/")));
			TestTrue(TEXT("Asset is loaded"), FindObject<UObject>(nullptr, *LoadedPath) != nullptr);
		});

		It(TEXT("Raises when the file extension is not a package extension"), [this]()
		{
			ExpectRaised(TEXT("is not a .uasset or .umap file"), []()
			{
				USourceControlHelpers::LoadAssetFromFile(TEXT("C:/Temp/NotAnAsset.txt"), FString());
			});
		});

		It(TEXT("Raises when the file does not exist"), [this]()
		{
			ExpectRaised(TEXT("file does not exist"), []()
			{
				USourceControlHelpers::LoadAssetFromFile(TEXT("C:/Temp/DoesNotExist.uasset"), FString());
			});
		});
	});

	Describe(TEXT("SubmitChangelist"), [this]()
	{
		// The editor may already have a real Submit Tool bound to the submit override. Swap in
		// the test's delegate (or none) for each test and restore the original afterwards.
		BeforeEach([this]()
		{
			SavedSubmitOverride = ISourceControlModule::GetSubmitOverrides().SubmitOverrideDelegate;
			ISourceControlModule::GetSubmitOverrides().SubmitOverrideDelegate.Unbind();
			SubmitOverrideCalls.Reset();
			SubmitOverrideReply = FSubmitOverrideReply::Handled;
			ValidationScope = MakeUnique<FScopedFakeChangelistValidation>(EDataValidationResult::Valid);
		});

		AfterEach([this]()
		{
			ValidationScope.Reset();
			ISourceControlModule::GetSubmitOverrides().SubmitOverrideDelegate = SavedSubmitOverride;
		});

		auto BindSubmitOverride = [this]()
		{
			ISourceControlModule::GetSubmitOverrides().SubmitOverrideDelegate.BindLambda(
				[this](const SSubmitOverrideParameters& Parameters)
				{
					SubmitOverrideCalls.Add(Parameters);
					return SubmitOverrideReply;
				});
		};

		It(TEXT("Errors when source control is unavailable"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().bIsEnabled = false;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions source control"),
				Result->Error.Contains(TEXT("source control is not enabled or available")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the changelist does not exist"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions missing changelist"), Result->Error.Contains(TEXT("changelist does not exist")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the changelists cannot be refreshed"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bSyncOperationFails = true;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the refresh"),
				Result->Error.Contains(TEXT("failed to refresh the pending changelists")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the changelist has no files"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			FFakeChangelistData Data{ TEXT("111"), TEXT("desc") };
			Data.NumFiles = 0;
			Scoped.GetFake().AddChangelist(MoveTemp(Data));
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions no files"), Result->Error.Contains(TEXT("no files to submit")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when no validator is registered"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			BindSubmitOverride();
			ValidationScope.Reset();
			FScopedFakeChangelistValidation NoValidation;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions the missing validator"), Result->Error.Contains(TEXT("no changelist validator is registered")));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
		});

		It(TEXT("Errors when the submit override reports an error"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			SubmitOverrideReply = FSubmitOverrideReply::Error;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions failure to start"), Result->Error.Contains(TEXT("failed to start")));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Passes the changelist and its description to the submit override"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("Fix the thing") });
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Reports the changelist is not yet submitted"), Result->Value.Contains(TEXT("not submitted yet")));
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
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("Fix the thing") });
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestTrue(TEXT("Reports the changelist as submitted"), Result->Value.Contains(TEXT("Submitted changelist 111")));
			TestEqual(TEXT("Submitted changelist"), Scoped.GetFake().LastSubmittedChangelistId, FString(TEXT("111")));
			TestTrue(TEXT("Submitted description starts with the changelist description"), Scoped.GetFake().LastSubmittedDescription.StartsWith(TEXT("Fix the thing")));
		});

		It(TEXT("Submits directly when the submit override does not support the provider"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("Fix the thing") });
			SubmitOverrideReply = FSubmitOverrideReply::ProviderNotSupported;
			BindSubmitOverride();
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestEqual(TEXT("No error"), Result->Error, FString());
			TestEqual(TEXT("Submit override was tried"), SubmitOverrideCalls.Num(), 1);
			TestEqual(TEXT("Submitted changelist"), Scoped.GetFake().LastSubmittedChangelistId, FString(TEXT("111")));
		});

		It(TEXT("Errors on a direct submit when the changelist has no description"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("") });
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions description"), Result->Error.Contains(TEXT("has no description")));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Errors with the validation errors and does not call the submit override when validation fails"), [this, BindSubmitOverride]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			BindSubmitOverride();
			ValidationScope.Reset();
			ValidationScope = MakeUnique<FScopedFakeChangelistValidation>(
				EDataValidationResult::Invalid, TArray<FText>{ FText::FromString(ValidatorErrorText) });
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error says validation failed"), Result->Error.Contains(TEXT("did not pass validation")));
			TestTrue(TEXT("Error includes the validator's message"), Result->Error.Contains(ValidatorErrorText));
			TestEqual(TEXT("Submit override not called"), SubmitOverrideCalls.Num(), 0);
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Errors with the validation errors and does not submit directly when validation fails"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			ValidationScope.Reset();
			ValidationScope = MakeUnique<FScopedFakeChangelistValidation>(
				EDataValidationResult::Invalid, TArray<FText>{ FText::FromString(ValidatorErrorText) });
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error says validation failed"), Result->Error.Contains(TEXT("did not pass validation")));
			TestTrue(TEXT("Error includes the validator's message"), Result->Error.Contains(ValidatorErrorText));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});

		It(TEXT("Includes the provider's error messages when a direct submit fails"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFails = true;
			Scoped.GetFake().FailureErrorMessages = { INVTEXT("p4 says no"), INVTEXT("resolve required") };
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions submit failure"), Result->Error.Contains(TEXT("failed to submit")));
			TestTrue(TEXT("Error includes the first provider message"), Result->Error.Contains(TEXT("p4 says no")));
			TestTrue(TEXT("Error includes the second provider message"), Result->Error.Contains(TEXT("resolve required")));
		});

		It(TEXT("Errors on a direct submit when async dispatch fails"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions submit failure"), Result->Error.Contains(TEXT("failed to submit")));
		});

		It(TEXT("Fails once when the provider fails the check-in and also fails the dispatch"), [this]()
		{
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFailsAndDispatchFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions submit failure"), Result->Error.Contains(TEXT("failed to submit")));
		});

		It(TEXT("Errors on a direct submit when the check-in fails"), [this]()
		{
			if (!IsAssetRegistryIdle())
			{
				return;
			}
			FScopedFakeSourceControl Scoped;
			Scoped.GetFake().AddChangelist({ TEXT("111"), TEXT("desc") });
			Scoped.GetFake().bAsyncOperationFails = true;
			TStrongObjectPtr<UAsyncFunctionResultString> Result(USourceControlHelpers::SubmitChangelist(TEXT("111")));
			TestTrue(TEXT("Completed"), Result->bIsComplete);
			TestTrue(TEXT("Error mentions submit failure"), Result->Error.Contains(TEXT("failed to submit")));
			TestEqual(TEXT("Nothing submitted"), Scoped.GetFake().LastSubmittedChangelistId, FString());
		});
	});
#endif
}

#endif  // WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/OnlineTitleFileInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "OnlineSubsystem.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

/** One small file written into the per-case title file folder. */
struct FTitleFileNullTestFile
{
	FString FileName;
	TArray<uint8> Contents;
};

/**
 * Per-case title file data: a fresh, uniquely named folder under the user temp dir holding a few small files
 * with known contents. The folder (and everything in it) is deleted when this object goes out of scope.
 */
class FTitleFileNullTestFolder
{
public:
	FTitleFileNullTestFolder()
	{
		Folder = FPaths::Combine(FPlatformProcess::UserTempDir(), FString::Printf(TEXT("TitleFileNullTests_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		FPaths::NormalizeDirectoryName(Folder);

		Files.Add({ TEXT("TitleFileNullTests_A.ini"), ToBytes("[TitleFileNullTests]\r\nValue=A\r\n") });
		Files.Add({ TEXT("TitleFileNullTests_B.txt"), ToBytes("TitleFileNullTests file B contents") });
		Files.Add({ TEXT("TitleFileNullTests_Empty.ini"), TArray<uint8>() });

		// The folder must be new: this fixture only ever deletes a folder it created itself.
		REQUIRE(!IFileManager::Get().DirectoryExists(*Folder));
		bOwnsFolder = IFileManager::Get().MakeDirectory(*Folder, true);
		bCreated = bOwnsFolder;
		if (bCreated)
		{
			for (const FTitleFileNullTestFile& File : Files)
			{
				const FString FullPath = FPaths::Combine(Folder, File.FileName);
				bCreated &= FFileHelper::SaveArrayToFile(File.Contents, *FullPath);
				bCreated &= IFileManager::Get().FileSize(*FullPath) == File.Contents.Num();
			}
		}
	}

	~FTitleFileNullTestFolder()
	{
		if (!bOwnsFolder || !IsOwnedFolderPath())
		{
			return;
		}
		if (IFileManager::Get().DirectoryExists(*Folder) && !IFileManager::Get().DeleteDirectory(*Folder, /*RequireExists=*/false, /*Tree=*/true))
		{
			UE_LOG(LogTemp, Warning, TEXT("TitleFileNullTests: failed to delete the per-case folder '%s'."), *Folder);
		}
	}

	FTitleFileNullTestFolder(const FTitleFileNullTestFolder&) = delete;
	FTitleFileNullTestFolder& operator=(const FTitleFileNullTestFolder&) = delete;

	/** True if the folder was created fresh and every file was written with its expected size. */
	bool IsValid() const { return bCreated; }

	const FString& GetFolder() const { return Folder; }
	const TArray<FTitleFileNullTestFile>& GetFiles() const { return Files; }

	const FTitleFileNullTestFile& GetFile(const TCHAR* FileName) const
	{
		const FTitleFileNullTestFile* Found = Files.FindByPredicate([FileName](const FTitleFileNullTestFile& File) { return File.FileName == FileName; });
		check(Found);
		return *Found;
	}

private:
	static TArray<uint8> ToBytes(const ANSICHAR* Text)
	{
		return TArray<uint8>(reinterpret_cast<const uint8*>(Text), FCStringAnsi::Strlen(Text));
	}

	/** True if Folder is a direct child of the user temp dir named TitleFileNullTests_<guid>. */
	bool IsOwnedFolderPath() const
	{
		FString TempDir = FPlatformProcess::UserTempDir();
		FPaths::NormalizeDirectoryName(TempDir);
		FGuid Guid;
		return FPaths::GetPath(Folder) == TempDir
			&& FPaths::GetCleanFilename(Folder).StartsWith(TEXT("TitleFileNullTests_"), ESearchCase::CaseSensitive)
			&& FGuid::ParseExact(FPaths::GetCleanFilename(Folder).RightChop(19), EGuidFormats::Digits, Guid);
	}

	FString Folder;
	TArray<FTitleFileNullTestFile> Files;
	bool bOwnsFolder = false;
	bool bCreated = false;
};

/**
 * Creates a uniquely named Null instance whose title file interface reads from the given folder.
 * FOnlineTitleFileNull reads -TitleFileLocalPath= from the command line once, when the instance is created,
 * so the command line carries the folder only while the instance is created and is restored straight after.
 * The instance is destroyed when this object goes out of scope: declare it before the local FTestDriver so the driver goes first.
 */
class FTitleFileNullScopedInstance
{
public:
	explicit FTitleFileNullScopedInstance(const FString& LocalPath)
	{
		InstanceName = FString::Printf(TEXT("TitleFileNullTests_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FullName = FName(*FString::Printf(TEXT("NULL:%s"), *InstanceName));

		// The path is quoted on the command line, so it must not contain a quote itself.
		REQUIRE(!LocalPath.Contains(TEXT("\"")));

		SavedCommandLine = FCommandLine::Get();
		// The switch goes first: FParse::Value returns the first match, so a -TitleFileLocalPath= already on the run's command line is not used.
		bCommandLineSet = FCommandLine::Set(*FString::Printf(TEXT("-TitleFileLocalPath=\"%s\" %s"), *LocalPath, *SavedCommandLine));
		if (bCommandLineSet)
		{
			Subsystem = IOnlineSubsystem::Get(FullName);
		}
		const bool bRestoreSet = FCommandLine::Set(*SavedCommandLine);
		bCommandLineRestored = bRestoreSet && SavedCommandLine == FCommandLine::Get();
	}

	~FTitleFileNullScopedInstance()
	{
		if (Subsystem != nullptr)
		{
			IOnlineSubsystem::Destroy(FullName);
		}
	}

	FTitleFileNullScopedInstance(const FTitleFileNullScopedInstance&) = delete;
	FTitleFileNullScopedInstance& operator=(const FTitleFileNullScopedInstance&) = delete;

	IOnlineSubsystem* Get() const { return Subsystem; }
	const FString& GetInstanceName() const { return InstanceName; }
	/** True if FCommandLine::Set accepted the command line carrying the folder. */
	bool WasCommandLineSet() const { return bCommandLineSet; }
	/** True if FCommandLine::Set accepted the saved command line and it now reads back unchanged. */
	bool WasCommandLineRestored() const { return bCommandLineRestored; }
	const FString& GetSavedCommandLine() const { return SavedCommandLine; }

private:
	FString InstanceName;
	FName FullName;
	FString SavedCommandLine;
	IOnlineSubsystem* Subsystem = nullptr;
	bool bCommandLineSet = false;
	bool bCommandLineRestored = false;
};

/** Returns the DLName of the listed header whose FileName matches, or an empty string if it is not listed. */
inline FString TitleFileNullFindDLName(IOnlineTitleFile& TitleFile, const FString& FileName)
{
	TArray<FCloudFileHeader> Headers;
	TitleFile.GetFileList(Headers);
	for (const FCloudFileHeader& Header : Headers)
	{
		if (Header.FileName == FileName)
		{
			return Header.DLName;
		}
	}
	return FString();
}

/** Delegate results tallied by the steps below; shared with the bound lambdas so they never capture the step. */
struct FTitleFileNullDelegateTally
{
	int32 NumCalls = 0;
	bool bWasSuccessful = false;
	FString Value;
};

/** Seconds a step keeps ticking after its delegate first fired (to catch a second call) or while waiting for no call. */
constexpr double TitleFileNullSettleSeconds = 0.25;

/** Seconds from a step's start until it stops waiting for its delegate and fails. */
constexpr double TitleFileNullStepDeadlineSeconds = 5.0;

/**
 * Calls EnumerateFiles on the pipeline's instance (or on TargetSubsystemName when set), waits until
 * OnEnumerateFilesComplete fires, then checks it fired exactly once with the expected result.
 * Fails at once if EnumerateFiles returns other than expected, and after TitleFileNullStepDeadlineSeconds if the delegate does not fire.
 */
struct FTitleFileNullEnumerateFilesStep : public FTestPipeline::FStep
{
	FTitleFileNullEnumerateFilesStep(bool bInExpectSuccess, FString InExpectedError = FString(), FName InTargetSubsystemName = NAME_None)
		: bExpectSuccess(bInExpectSuccess)
		, ExpectedError(MoveTemp(InExpectedError))
		, TargetSubsystemName(InTargetSubsystemName)
	{
	}

	/** Expects success on the pipeline's instance and checks every listed DLName is in Folder, so a wrong local path shows as that. */
	explicit FTitleFileNullEnumerateFilesStep(const FTitleFileNullTestFolder& Folder)
		: bExpectSuccess(true)
		, ExpectedDLNameFolder(Folder.GetFolder())
	{
	}

	virtual ~FTitleFileNullEnumerateFilesStep()
	{
		ClearDelegate();
	}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		if (!bCalled)
		{
			IOnlineSubsystem* Target = TargetSubsystemName.IsNone() ? OnlineSubsystem : IOnlineSubsystem::Get(TargetSubsystemName);
			REQUIRE(Target != nullptr);
			TitleFile = Target->GetTitleFileInterface();
			REQUIRE(TitleFile.IsValid());

			TSharedRef<FTitleFileNullDelegateTally> LocalTally = Tally;
			Handle = TitleFile->AddOnEnumerateFilesCompleteDelegate_Handle(FOnEnumerateFilesCompleteDelegate::CreateLambda(
				[LocalTally](bool bWasSuccessful, const FString& Error)
				{
					++LocalTally->NumCalls;
					LocalTally->bWasSuccessful = bWasSuccessful;
					LocalTally->Value = Error;
				}));

			bCalled = true;
			StartTime = FPlatformTime::Seconds();
			const bool bResult = TitleFile->EnumerateFiles();
			if (bResult != bExpectSuccess)
			{
				ClearDelegate();
				FAIL_CHECK("EnumerateFiles returned " << (bResult ? "true" : "false") << ", expected " << (bExpectSuccess ? "true" : "false"));
				return EContinuance::Done;
			}
			return EContinuance::ContinueStepping;
		}

		const double Now = FPlatformTime::Seconds();
		if (Tally->NumCalls == 0)
		{
			if (Now - StartTime >= TitleFileNullStepDeadlineSeconds)
			{
				ClearDelegate();
				FAIL_CHECK("OnEnumerateFilesComplete not fired");
				return EContinuance::Done;
			}
			return EContinuance::ContinueStepping;
		}

		if (FirstCallTime == 0.0)
		{
			FirstCallTime = Now;
		}
		if (Now - FirstCallTime < TitleFileNullSettleSeconds)
		{
			return EContinuance::ContinueStepping;
		}

		ClearDelegate();
		CHECK(Tally->NumCalls == 1);
		CHECK(Tally->bWasSuccessful == bExpectSuccess);
		CHECK(Tally->Value == ExpectedError);
		if (!ExpectedDLNameFolder.IsEmpty())
		{
			TArray<FCloudFileHeader> Headers;
			TitleFile->GetFileList(Headers);
			for (const FCloudFileHeader& Header : Headers)
			{
				INFO("DLName: " << TCHAR_TO_UTF8(*Header.DLName));
				CHECK(Header.DLName.StartsWith(ExpectedDLNameFolder + TEXT("/")));
			}
		}
		return EContinuance::Done;
	}

private:
	void ClearDelegate()
	{
		if (TitleFile.IsValid() && Handle.IsValid())
		{
			TitleFile->ClearOnEnumerateFilesCompleteDelegate_Handle(Handle);
			Handle.Reset();
		}
	}

	bool bExpectSuccess;
	FString ExpectedError;
	FName TargetSubsystemName;
	FString ExpectedDLNameFolder;
	IOnlineTitleFilePtr TitleFile;
	FDelegateHandle Handle;
	TSharedRef<FTitleFileNullDelegateTally> Tally = MakeShared<FTitleFileNullDelegateTally>();
	bool bCalled = false;
	double StartTime = 0.0;
	double FirstCallTime = 0.0;
};

/**
 * Calls ReadFile on the pipeline's instance.
 * bUseListedDLName: pass the DLName of the listed header whose FileName is FileName (REQUIREs it is listed); otherwise pass FileName as is.
 * bExpectStarted: ReadFile returns true, OnReadFileComplete fires exactly once with success and the name passed in.
 * Otherwise: ReadFile returns false and OnReadFileComplete does not fire within the settle time.
 * Fails at once if ReadFile returns other than expected, and after TitleFileNullStepDeadlineSeconds if an expected delegate does not fire.
 */
struct FTitleFileNullReadFileStep : public FTestPipeline::FStep
{
	FTitleFileNullReadFileStep(FString InFileName, bool bInUseListedDLName, bool bInExpectStarted)
		: FileName(MoveTemp(InFileName))
		, bUseListedDLName(bInUseListedDLName)
		, bExpectStarted(bInExpectStarted)
	{
	}

	virtual ~FTitleFileNullReadFileStep()
	{
		ClearDelegate();
	}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		if (!bCalled)
		{
			TitleFile = OnlineSubsystem->GetTitleFileInterface();
			REQUIRE(TitleFile.IsValid());

			if (bUseListedDLName)
			{
				ReadName = TitleFileNullFindDLName(*TitleFile, FileName);
				REQUIRE(!ReadName.IsEmpty());
			}
			else
			{
				ReadName = FileName;
			}

			TSharedRef<FTitleFileNullDelegateTally> LocalTally = Tally;
			Handle = TitleFile->AddOnReadFileCompleteDelegate_Handle(FOnReadFileCompleteDelegate::CreateLambda(
				[LocalTally](bool bWasSuccessful, const FString& InFileName)
				{
					++LocalTally->NumCalls;
					LocalTally->bWasSuccessful = bWasSuccessful;
					LocalTally->Value = InFileName;
				}));

			bCalled = true;
			StartTime = FPlatformTime::Seconds();
			const bool bResult = TitleFile->ReadFile(ReadName);
			if (bResult != bExpectStarted)
			{
				ClearDelegate();
				FAIL_CHECK("ReadFile('" << TCHAR_TO_UTF8(*ReadName) << "') returned " << (bResult ? "true" : "false") << ", expected " << (bExpectStarted ? "true" : "false"));
				return EContinuance::Done;
			}
			return EContinuance::ContinueStepping;
		}

		const double Now = FPlatformTime::Seconds();
		if (bExpectStarted)
		{
			if (Tally->NumCalls == 0)
			{
				if (Now - StartTime >= TitleFileNullStepDeadlineSeconds)
				{
					ClearDelegate();
					FAIL_CHECK("OnReadFileComplete not fired for '" << TCHAR_TO_UTF8(*ReadName) << "'");
					return EContinuance::Done;
				}
				return EContinuance::ContinueStepping;
			}
			if (FirstCallTime == 0.0)
			{
				FirstCallTime = Now;
			}
			if (Now - FirstCallTime < TitleFileNullSettleSeconds)
			{
				return EContinuance::ContinueStepping;
			}

			ClearDelegate();
			CHECK(Tally->NumCalls == 1);
			// FOnlineTitleFileNull always reports success; the contents checks carry the proof.
			CHECK(Tally->bWasSuccessful);
			CHECK(Tally->Value == ReadName);
			return EContinuance::Done;
		}

		if (Now - StartTime < TitleFileNullSettleSeconds)
		{
			return EContinuance::ContinueStepping;
		}

		ClearDelegate();
		CHECK(Tally->NumCalls == 0);
		return EContinuance::Done;
	}

private:
	void ClearDelegate()
	{
		if (TitleFile.IsValid() && Handle.IsValid())
		{
			TitleFile->ClearOnReadFileCompleteDelegate_Handle(Handle);
			Handle.Reset();
		}
	}

	FString FileName;
	bool bUseListedDLName;
	bool bExpectStarted;
	FString ReadName;
	IOnlineTitleFilePtr TitleFile;
	FDelegateHandle Handle;
	TSharedRef<FTitleFileNullDelegateTally> Tally = MakeShared<FTitleFileNullDelegateTally>();
	bool bCalled = false;
	double StartTime = 0.0;
	double FirstCallTime = 0.0;
};

#endif // PLATFORM_DESKTOP

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactDownloaderTestFixture.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "UObject/Class.h"

#include "ArtifactDownloaderLog.h"

namespace UE::ArtifactDownloader::Tests
{
namespace FixturePrivate
{
IPlatformFile& Disk()
{
	return FPlatformFileManager::Get().GetPlatformFile();
}

/** One queued step of a run. Skips itself once the run failed. */
class FStepCommand : public IAutomationLatentCommand
{
public:
	FStepCommand(
	    const TSharedRef<FTestRun>& InRun,
	    const FString& InName,
	    TFunction<void()>&& InStart,
	    TFunction<bool()>&& InIsDone,
	    TFunction<void()>&& InOnDone,
	    const double InTimeoutSeconds
	)
	    : Run(InRun)
	    , Name(InName)
	    , Start(MoveTemp(InStart))
	    , IsDone(MoveTemp(InIsDone))
	    , OnDone(MoveTemp(InOnDone))
	    , TimeoutSeconds(InTimeoutSeconds)
	{
	}

	virtual bool Update() override
	{
		if (Run->bAborted)
		{
			return true;
		}
		if (!bStarted)
		{
			bStarted = true;
			Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
			if (Start)
			{
				Start();
			}
			if (Run->bAborted)
			{
				return true;
			}
		}
		if (IsDone && !IsDone())
		{
			if (FPlatformTime::Seconds() < Deadline)
			{
				return false;
			}
			Run->Fail(FString::Printf(TEXT("%s: not done after %.1f s."), *Name, TimeoutSeconds));
			return true;
		}
		if (OnDone)
		{
			OnDone();
		}
		return true;
	}

private:
	TSharedRef<FTestRun> Run;
	FString Name;
	TFunction<void()> Start;
	TFunction<bool()> IsDone;
	TFunction<void()> OnDone;
	double TimeoutSeconds = 0.0;
	bool bStarted = false;
	double Deadline = 0.0;
};
} // namespace FixturePrivate

FString Json(const FString& SingleQuoted)
{
	return SingleQuoted.Replace(TEXT("'"), TEXT("\""));
}

FArtifactTokenGetter FixedToken(const FString& Token)
{
	return [Token]()
	{
		return Token;
	};
}

bool HasSecret(const FString& Text)
{
	return Text.Contains(SecretToken) || Text.Contains(TEXT("Bearer ")) || Text.Contains(TEXT("cf_token"));
}

bool CheckOutcome(FAutomationTestBase& Test, const FString& What, const EArtifactOutcome Actual, const EArtifactOutcome Expected)
{
	if (Actual == Expected)
	{
		return true;
	}
	Test.AddError(FString::Printf(TEXT("%s: outcome is %s, expected %s."), *What, *UEnum::GetValueAsString(Actual), *UEnum::GetValueAsString(Expected)));
	return false;
}

bool CheckError(FAutomationTestBase& Test, const FString& What, const TOptional<FArtifactError>& Error, const EArtifactOutcome Expected, const int32 HttpStatus)
{
	if (!Error.IsSet())
	{
		return CheckOutcome(Test, What, EArtifactOutcome::Ok, Expected);
	}
	const FString Seen = FString::Printf(TEXT("%s (%s)"), *What, *Error->Detail);
	Test.TestFalse(*(What + TEXT(": no secret in Detail or ServiceMessage")), HasSecret(Error->Detail) || HasSecret(Error->ServiceMessage));
	const bool bOutcome = CheckOutcome(Test, Seen, Error->Code, Expected);
	return Test.TestEqual(*(Seen + TEXT(": HttpStatus")), Error->HttpStatus, HttpStatus) && bOutcome;
}

bool CanHoldFilesOpen(FAutomationTestBase& Test)
{
#if PLATFORM_WINDOWS
	const IConsoleVariable* const AllowDelete = IConsoleManager::Get().FindConsoleVariable(TEXT("file.allowdeleteopenfiles"));
	if (AllowDelete == nullptr || !AllowDelete->GetBool())
	{
		return true;
	}
	Test.AddInfo(TEXT("Skipped: file.allowdeleteopenfiles is on, an open file does not block a rename."));
	return false;
#else
	Test.AddInfo(TEXT("Skipped: an open file does not block a rename on this platform."));
	return false;
#endif
}

TUniquePtr<IFileHandle> HoldOpen(const FString& Path)
{
	const bool bAppend = true;
	const bool bAllowRead = true;
	return TUniquePtr<IFileHandle>(FixturePrivate::Disk().OpenWrite(*Path, bAppend, bAllowRead));
}

FLogCapture::FLogCapture()
{
	GLog->AddOutputDevice(this);
}

FLogCapture::~FLogCapture()
{
	GLog->RemoveOutputDevice(this);
}

void FLogCapture::Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category)
{
	FScopeLock Lock(&LinesLock);
	if (Category == LogArtifactDownloader.GetCategoryName())
	{
		ModuleLines.Emplace(Text);
	}
	else
	{
		OtherLines.Emplace(Text);
	}
}

TArray<FString> FLogCapture::GetModuleLines() const
{
	// Lines can still be queued on the log thread.
	GLog->Flush();
	FScopeLock Lock(&LinesLock);
	return ModuleLines;
}

TArray<FString> FLogCapture::GetAllLines() const
{
	GLog->Flush();
	FScopeLock Lock(&LinesLock);
	TArray<FString> All = ModuleLines;
	All.Append(OtherLines);
	return All;
}

FTestFolder::FTestFolder(const TCHAR* TestName)
    : Folder(
          FPaths::ConvertRelativePathToFull(
              FPaths::AutomationTransientDir() / TEXT("ArtifactDownloader") / FString::Printf(TEXT("%s-%s"), TestName, *FGuid::NewGuid().ToString())
          )
      )
    , Target(Folder / TEXT("Model.bin"))
{
	FixturePrivate::Disk().CreateDirectoryTree(*Folder);
}

FTestFolder::~FTestFolder()
{
	FixturePrivate::Disk().DeleteDirectoryRecursively(*Folder);
}

FTestRun::FTestRun(FAutomationTestBase& InTest, const FArtifactLimits& InLimits)
    : Test(InTest)
    , Limits(InLimits)
{
}

FTestRun::~FTestRun()
{
	// The service before the mock.
	Service.Reset();
	Mock.Stop();
}

bool FTestRun::StartMock(const FString& ConfigJson, FArtifactTokenGetter TokenGetter)
{
	if (!Mock.Start())
	{
		Fail(TEXT("The mock server did not start. LogArtifactDownloader says why."));
		return false;
	}
	if (!Mock.SetConfigJson(ConfigJson))
	{
		Fail(TEXT("The mock server refused the config. LogArtifactDownloader says why."));
		return false;
	}
	NewService(MoveTemp(TokenGetter));
	return true;
}

void FTestRun::NewService(FArtifactTokenGetter TokenGetter)
{
	Service = MakeUnique<FArtifactService>(Mock.GetBaseUrl(), MoveTemp(TokenGetter));
}

void FTestRun::Fail(const FString& Message)
{
	Test.AddError(Message);
	bAborted = true;
}

void FTestRun::Step(const FString& Name, TFunction<void()> Start, TFunction<bool()> IsDone, TFunction<void()> OnDone, const double TimeoutSeconds)
{
	ADD_LATENT_AUTOMATION_COMMAND(FixturePrivate::FStepCommand(AsShared(), Name, MoveTemp(Start), MoveTemp(IsDone), MoveTemp(OnDone), TimeoutSeconds));
}

void FTestRun::Then(const FString& Name, TFunction<void()> Start)
{
	Step(Name, MoveTemp(Start), nullptr, nullptr, 0.0);
}

void FTestRun::Pause(const double Seconds, TFunction<void()> OnDone)
{
	const TSharedRef<double> Until = MakeShared<double>(0.0);
	Step(
	    FString::Printf(TEXT("Pause %.1f s"), Seconds),
	    [Until, Seconds]()
	    {
		    *Until = FPlatformTime::Seconds() + Seconds;
	    },
	    [Until]()
	    {
		    return FPlatformTime::Seconds() >= *Until;
	    },
	    MoveTemp(OnDone),
	    Seconds + StepTimeoutSeconds
	);
}

TArray<FArtifactMockRequest> FTestRun::Requests(const TCHAR* Call)
{
	TArray<FArtifactMockRequest> Found;
	const bool bRead = Call != nullptr ? Mock.GetRequests(Call, Found) : Mock.GetRequests(Found);
	if (!bRead)
	{
		Fail(TEXT("Could not read the mock server's request log."));
	}
	return Found;
}

void FTestRun::Finish()
{
	Then(
	    TEXT("No secrets in the log"),
	    [this]()
	    {
		    const TArray<FString> ModuleLines = LogCapture.GetModuleLines();
		    for (int32 Index = 0; Index < ModuleLines.Num(); ++Index)
		    {
			    const FString& Line = ModuleLines[Index];
			    bool bHasLink = false;
			    for (const FString& Url : SeenLinks)
			    {
				    bHasLink = bHasLink || Line.Contains(Url);
			    }
			    if (bHasLink || HasSecret(Line) || Line.Contains(TEXT("/storage/")))
			    {
				    // Not the line itself: it would put the secret in the report.
				    Test.AddError(FString::Printf(TEXT("A secret reached module log line %d of %d."), Index + 1, ModuleLines.Num()));
			    }
		    }

		    const TArray<FString> AllLines = LogCapture.GetAllLines();
		    for (const FString& Line : AllLines)
		    {
			    if (Line.Contains(SecretToken))
			    {
				    Test.AddError(TEXT("The token reached the log."));
			    }
		    }
		    Test.AddInfo(FString::Printf(TEXT("Searched %d module log lines of %d for secrets."), ModuleLines.Num(), AllLines.Num()));
	    }
	);
}
} // namespace UE::ArtifactDownloader::Tests

#endif // WITH_DEV_AUTOMATION_TESTS

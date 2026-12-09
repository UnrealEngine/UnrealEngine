// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GFPTestSuite.h"
#include "Modules/ModuleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GFPTestSuite)

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestGFP)

#if WITH_MODULAR_TEST_RUNNER

#include "ModularTestGFPUtils.h"
#include "ModularTestLog.h"
#include "ModularTest.h"
#include "GameFeaturesSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

struct UGFPTestSuite::FLeakedPackageCapture : public FOutputDevice
{
	TArray<FString> KnownLeakRoots;
	TArray<FString> UnknownLeaks;
	TArray<FString> KnownLeaks;
	FCriticalSection Lock;

	virtual ~FLeakedPackageCapture() override
	{
		GLog->RemoveOutputDevice(this);
	}

	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		FString Line(V);
		if (Category == TEXT("PluginHandlerLog") && Line.Contains(TEXT("leaking package")))
		{
			FScopeLock ScopeLock(&Lock);
			for (const FString& Root : KnownLeakRoots)
			{
				if (Line.Contains(Root))
				{
					KnownLeaks.Add(MoveTemp(Line));
					return;
				}
			}
			UnknownLeaks.Add(MoveTemp(Line));
		}
	}
};

FString UGFPTestSuite::GetRequiredGFPName_Implementation() const
{
	return FString();
}

EGameFeatureTargetState UGFPTestSuite::GetRequiredGFPState_Implementation() const
{
	return EGameFeatureTargetState::Active;
}

void UGFPTestSuite::SetupTestSuite_Implementation()
{
	IgnoredLeakRoots.Empty();
	bSetupDone = false;
	TakeGFPSnapshot();

	FString IgnoreLeaksValue;
	if (FParse::Value(FCommandLine::Get(), TEXT("IgnoreLeaks="), IgnoreLeaksValue, false))
	{
		TArray<FString> Names;
		IgnoreLeaksValue.ParseIntoArray(Names, TEXT(","));
		for (const FString& Name : Names)
		{
			IgnoredLeakRoots.Add(FString::Printf(TEXT("/%ls/"), *Name));
		}
	}

	FString GFPName = GetRequiredGFPName();
	if (GFPName.IsEmpty())
	{
		AddError("GetRequiredGFPName returned empty - subclass must override");
		bSetupDone = true;
		return;
	}

	FString PluginURL;
	EModularTestGFPResolveResult ResolveResult = ResolveGFPURL(GFPName, PluginURL);

	if (ResolveResult == EModularTestGFPResolveResult::NotAllowed)
	{
		SetShouldSkipTests(true, FString::Printf(TEXT("GFP '%ls' not available (filtered by policy/release version)"), *GFPName));
		bSetupDone = true;
		return;
	}

	if (ResolveResult != EModularTestGFPResolveResult::Success)
	{
		AddError(FString::Printf(TEXT("Failed to resolve GFP '%ls' (result: %d)"), *GFPName, static_cast<int32>(ResolveResult)));
		bSetupDone = true;
		return;
	}

	DepURLs = BuildGFPDependencySet(PluginURL);

	LeakCapture = MakeShared<FLeakedPackageCapture>();
	LeakCapture->KnownLeakRoots = IgnoredLeakRoots;
	GLog->AddOutputDevice(&(*LeakCapture));

	EGameFeatureTargetState TargetState = GetRequiredGFPState();
	UE_LOGF(LogModularTest, Display, "[GFPSuite] Activating '%ls' (%d deps) to state %ls",
		*GFPName, DepURLs.Num(), *LexToString(TargetState));

	UGameFeaturesSubsystem::Get().ChangeGameFeatureTargetState(PluginURL, TargetState,
		FGameFeaturePluginChangeStateComplete::CreateWeakLambda(this,
			[this, GFPName](const UE::GameFeatures::FResult& Result)
			{
				if (Result.HasError())
				{
					AddError(FString::Printf(TEXT("GFP '%ls' transition failed: %ls"),
						*GFPName, *Result.GetError()));
				}
				bSetupDone = true;
			}));
}

bool UGFPTestSuite::IsSetupTestSuiteComplete_Implementation()
{
	return bSetupDone;
}

void UGFPTestSuite::TeardownTestSuite_Implementation()
{
	bTeardownDone = false;
	bCleanupDone = false;

	if (DepURLs.IsEmpty())
	{
		bTeardownDone = true;
		return;
	}

	TerminateNext(DepURLs.Num() - 1);
}

void UGFPTestSuite::TerminateNext(int32 Index)
{
	if (Index < 0)
	{
		bTeardownDone = true;
		return;
	}

	const FString& URL = DepURLs[Index];
	UE_LOGF(LogModularTest, Verbose, "[GFPSuite] Terminating dep [%d]: %ls", Index, *URL);

	UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(URL,
		FGameFeaturePluginTerminateComplete::CreateWeakLambda(this,
			[this, Index, URL](const UE::GameFeatures::FResult& Result)
			{
				if (Result.HasError())
				{
					AddError(FString::Printf(TEXT("Terminate '%ls' failed: %ls"),
						*URL, *Result.GetError()));
				}

				TerminateNext(Index - 1);
			}));
}

bool UGFPTestSuite::IsTeardownTestSuiteComplete_Implementation()
{
	if (bTeardownDone && !bCleanupDone)
	{
		// Run cleanup after the async terminate chain completes.
		// Deferred here because TerminateNext callbacks fire asynchronously.
		RunPostTeardownCleanup();
	}
	return bTeardownDone;
}

void UGFPTestSuite::RunPostTeardownCleanup()
{
	bCleanupDone = true;

	if (LeakCapture.IsValid())
	{
		GLog->RemoveOutputDevice(&(*LeakCapture));
		{
			FScopeLock ScopeLock(&LeakCapture->Lock);

			if (LeakCapture->UnknownLeaks.Num() > 0)
			{
				UE_LOGF(LogModularTest, Error, "[GFPSuite] %d package leak(s) detected during suite teardown:", LeakCapture->UnknownLeaks.Num());
				for (const FString& LeakLine : LeakCapture->UnknownLeaks)
				{
					UE_LOGF(LogModularTest, Error, "[GFPSuite]   %ls", *LeakLine);
				}
				AddError(FString::Printf(TEXT("%d package leak(s) detected during suite teardown"), LeakCapture->UnknownLeaks.Num()));
			}

			if (LeakCapture->KnownLeaks.Num() > 0)
			{
				UE_LOGF(LogModularTest, Display, "[GFPSuite] XFAIL: %d known package leak(s):", LeakCapture->KnownLeaks.Num());
				for (const FString& LeakLine : LeakCapture->KnownLeaks)
				{
					UE_LOGF(LogModularTest, Display, "[GFPSuite]   %ls", *LeakLine);
				}
			}
		}
		LeakCapture.Reset();
	}

	RunGFPCleanupChecks();
}

void UGFPTestSuite::OnBeforeTest(UModularTest* Test)
{
	if (LeakCapture.IsValid())
	{
		FScopeLock ScopeLock(&LeakCapture->Lock);
		LeakCapture->UnknownLeaks.Empty();
		LeakCapture->KnownLeaks.Empty();
	}
}

void UGFPTestSuite::OnAfterTest(UModularTest* Test)
{
	if (!LeakCapture.IsValid() || !Test)
	{
		return;
	}

	FScopeLock ScopeLock(&LeakCapture->Lock);
	for (const FString& LeakLine : LeakCapture->UnknownLeaks)
	{
		Test->AddError(FString::Printf(TEXT("GFP package leak: %ls"), *LeakLine));
	}
	for (const FString& LeakLine : LeakCapture->KnownLeaks)
	{
		if (!Test->IsExpectedFailure())
		{
			Test->MarkExpectedFailure(TEXT("Known GFP package leak"));
		}
		Test->AddError(FString::Printf(TEXT("GFP package leak (known): %ls"), *LeakLine));
	}
	LeakCapture->UnknownLeaks.Empty();
	LeakCapture->KnownLeaks.Empty();
}

void UGFPTestSuite::TakeGFPSnapshot()
{
	GFPSnapshot.Empty();
	if (!GEngine || !GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>())
	{
		return;
	}

	UGameFeaturesSubsystem::Get().ForEachGameFeature([this](FGameFeatureInfo&& Info)
	{
		GFPSnapshot.Add(Info.URL);
	});
}

void UGFPTestSuite::RunGFPCleanupChecks()
{
	if (!GEngine || !GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>())
	{
		return;
	}

	TSet<FString> CurrentURLs;
	UGameFeaturesSubsystem::Get().ForEachGameFeature([&CurrentURLs](FGameFeatureInfo&& Info)
	{
		CurrentURLs.Add(Info.URL);
	});

	TSet<FString> LeakedURLs = CurrentURLs.Difference(GFPSnapshot);
	for (const FString& URL : LeakedURLs)
	{
		UE_LOGF(LogModularTest, Error, "[GFPSuite] GFP leak detected: %ls active after suite teardown but not before setup", *URL);
		AddError(FString::Printf(TEXT("GFP leak: %ls still active after teardown"), *URL));
	}
}

#else // !WITH_MODULAR_TEST_RUNNER

#include "GameFeaturesSubsystem.h"

FString UGFPTestSuite::GetRequiredGFPName_Implementation() const
{
	return FString();
}

EGameFeatureTargetState UGFPTestSuite::GetRequiredGFPState_Implementation() const
{
	return EGameFeatureTargetState::Active;
}

void UGFPTestSuite::SetupTestSuite_Implementation()
{
}

bool UGFPTestSuite::IsSetupTestSuiteComplete_Implementation()
{
	return true;
}

void UGFPTestSuite::TeardownTestSuite_Implementation()
{
}

bool UGFPTestSuite::IsTeardownTestSuiteComplete_Implementation()
{
	return true;
}

void UGFPTestSuite::OnBeforeTest(UModularTest* Test)
{
}

void UGFPTestSuite::OnAfterTest(UModularTest* Test)
{
}

#endif // WITH_MODULAR_TEST_RUNNER

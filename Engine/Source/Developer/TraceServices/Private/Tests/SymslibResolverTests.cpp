// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/SymslibResolver.h"

#if UE_SYMSLIB_AVAILABLE && WITH_DEV_AUTOMATION_TESTS

#include "Async/Fundamental/Scheduler.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// TraceServices
#include "AnalysisServicePrivate.h"

namespace UE::Insights::Automation
{
FString GetTraceServicesUnitTestBaseName();
}

namespace TraceServices
{

class FNullSymbolFilter : public IResolvedSymbolFilter
{
public:
	virtual void Update(FResolvedSymbol& InSymbol) const override {}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSymslibParallelLoadTest, UE::Insights::Automation::GetTraceServicesUnitTestBaseName() + TEXT("Symslib.ParallelLoad"), EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::StressFilter)
bool FSymslibParallelLoadTest::RunTest(const FString& Parameters)
{
	// The modules of this process that have debug info next to them, each loaded several times at once, as a session
	// with stack samples loads all its modules at once. -SymslibStressRounds=<n> sets the number of loads per module.
	const FString BinariesDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::GetModulesDirectory());
	TArray<FString> DebugFiles;
	IFileManager::Get().FindFiles(DebugFiles, *(BinariesDir / TEXT("*.pdb")), true, false);
	TArray<FString> Binaries;
	for (const FString& DebugFile : DebugFiles)
	{
		for (const TCHAR* Extension : { TEXT(".dll"), TEXT(".exe") })
		{
			const FString Binary = BinariesDir / FPaths::GetBaseFilename(DebugFile) + Extension;
			if (IFileManager::Get().FileExists(*Binary))
			{
				Binaries.Add(Binary);
			}
		}
	}
	if (Binaries.Num() == 0)
	{
		AddInfo(FString::Printf(TEXT("No binaries with debug info in %s; skipped."), *BinariesDir));
		return true;
	}

	int32 NumRounds = 3;
	FParse::Value(FCommandLine::Get(), TEXT("-SymslibStressRounds="), NumRounds);
	NumRounds = FMath::Max(1, NumRounds);
	AddInfo(FString::Printf(TEXT("%d binaries x %d loads; task workers: %u active, %u with standby workers"), Binaries.Num(), NumRounds,
		LowLevelTasks::FScheduler::Get().GetNumWorkers(), LowLevelTasks::FScheduler::Get().GetMaxNumWorkers()));

	FAnalysisSession Session(0, TEXT("SymslibParallelLoad"), TUniquePtr<UE::Trace::IInDataStream>());
	FNullSymbolFilter SymbolFilter;
	TArray<TUniquePtr<FModule>> Modules;
	{
		FSymslibResolver Resolver(Session, SymbolFilter);
		uint64 Base = 0x10000000000ull;
		for (int32 Round = 0; Round < NumRounds; ++Round)
		{
			for (const FString& Binary : Binaries)
			{
				const TCHAR* FullName = Session.StoreString(Binary);
				Modules.Add(MakeUnique<FModule>(Session.StoreString(FPaths::GetCleanFilename(Binary)), FullName, Base, 0x10000000u, EModuleStatus::Discovered));
				Resolver.QueueModuleLoad(nullptr, 0, Modules.Last().Get());
				Base += 0x10000000ull;
			}
		}

		const double StartTime = FPlatformTime::Seconds();
		const double EndTime = StartTime + 600.0;
		bool bIsPending = true;
		while (bIsPending && FPlatformTime::Seconds() < EndTime)
		{
			FPlatformProcess::Sleep(0.05f);
			bIsPending = Modules.ContainsByPredicate([](const TUniquePtr<FModule>& Module) { return Module->Status.load() == EModuleStatus::Pending; });
		}
		AddInfo(FString::Printf(TEXT("Loaded in %.1f s"), FPlatformTime::Seconds() - StartTime));
		TestFalse(TEXT("all loads finish"), bIsPending);

		Resolver.OnAnalysisComplete();
		while (!Resolver.HasFinishedResolving())
		{
			FPlatformProcess::Sleep(0.01f);
		}
	}

	TMap<FString, uint32> AvailableByName;
	for (const TUniquePtr<FModule>& Module : Modules)
	{
		const bool bIsLoaded = Module->Status.load() == EModuleStatus::Loaded;
		TestTrue(FString::Printf(TEXT("%s loads (%s)"), Module->Name, Module->StatusMessage ? Module->StatusMessage : TEXT("")), bIsLoaded);
		if (!bIsLoaded)
		{
			continue;
		}
		const uint32 Available = Module->Stats.Available.load();
		if (const uint32* First = AvailableByName.Find(Module->Name))
		{
			TestEqual(FString::Printf(TEXT("%s has the same symbols in every load"), Module->Name), Available, *First);
		}
		else
		{
			AvailableByName.Add(Module->Name, Available);
		}
	}
	return true;
}

} // namespace TraceServices

#endif // UE_SYMSLIB_AVAILABLE && WITH_DEV_AUTOMATION_TESTS

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderTraceExportCommand.h"
#include "HAL/PlatformTime.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RenderTraceDatabaseExport.h"
#include "RenderTraceModule.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Modules.h"

namespace UE
{
namespace RenderTraceInsights
{

namespace RenderTraceExportCommandPrivate
{

static constexpr float PollInterval = 0.25f;
static constexpr double ProgressInterval = 5.0;
static constexpr double DefaultTimeout = 1800.0;

static TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSession()
{
	const IUnrealInsightsModule* InsightsModule = FModuleManager::GetModulePtr<IUnrealInsightsModule>(TEXT("TraceInsights"));
	return InsightsModule ? InsightsModule->GetAnalysisSession() : nullptr;
}

} //namespace RenderTraceExportCommandPrivate

FRenderTraceExportCommand::~FRenderTraceExportCommand()
{
	Shutdown();
}

void FRenderTraceExportCommand::Shutdown()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
	PendingExport.Reset();
}

bool FRenderTraceExportCommand::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
	using namespace RenderTraceExportCommandPrivate;

	if (!FParse::Command(&Cmd, TEXT("RenderTrace.ExportMaterialCacheTrace")))
	{
		return false;
	}

	if (PendingExport.IsSet())
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("RenderTrace.ExportMaterialCacheTrace: an export to \"%s\" is already in progress."), *PendingExport->Filename);
		return true;
	}

	// Without escapes, so that the backslashes of a quoted Windows path are kept.
	const bool bUseEscape = false;
	FString Filename = FParse::Token(Cmd, bUseEscape);
	Filename.TrimQuotesInline();
	if (Filename.IsEmpty() || Filename.StartsWith(TEXT("-")))
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("Usage: RenderTrace.ExportMaterialCacheTrace <database file, relative to the working directory> [-Quit] [-Timeout=<seconds to wait for analysis and symbols>]"));
		return true;
	}

	FPendingExport& Export = PendingExport.Emplace();
	// Relative paths are relative to the directory the caller launched the application from. The engine changes the current working
	// directory to the binaries directory during startup, so neither it nor the default base of ConvertRelativePathToFull works.
	Export.Filename = FPaths::ConvertRelativePathToFull(FPaths::LaunchDir(), Filename);
	Export.bQuitWhenDone = FParse::Param(Cmd, TEXT("Quit"));
	Export.Timeout = DefaultTimeout;
	FParse::Value(Cmd, TEXT("Timeout="), Export.Timeout);
	Export.StartTime = FPlatformTime::Seconds();
	Export.NextProgressTime = Export.StartTime + ProgressInterval;

	Ar.Logf(TEXT("RenderTrace.ExportMaterialCacheTrace: exporting to \"%s\" once analysis is complete and symbols are resolved (timeout %.0fs)."), *Export.Filename, Export.Timeout);

	// The export needs the callstack symbols, which are resolved asynchronously after analysis, so it waits for them on the core ticker.
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FRenderTraceExportCommand::Tick), PollInterval);
	return true;
}

bool FRenderTraceExportCommand::Tick(float DeltaTime)
{
	using namespace RenderTraceExportCommandPrivate;

	if (!PendingExport.IsSet())
	{
		TickerHandle.Reset();
		return false;
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = GetAnalysisSession();
	if (!Session.IsValid())
	{
		UE_LOGF(LogRenderTrace, Error, "RenderTrace.ExportMaterialCacheTrace: no analysis session, nothing to export.");
		FinishExport(false);
		return false;
	}

	bool bIsAnalysisComplete = false;
	bool bHasModuleProvider = false;
	bool bHasFinishedResolving = false;
	TraceServices::IModuleProvider::FStats Stats = {};
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		bIsAnalysisComplete = Session->IsAnalysisComplete();
		if (const TraceServices::IModuleProvider* ModuleProvider = TraceServices::ReadModuleProvider(*Session))
		{
			bHasModuleProvider = true;
			bHasFinishedResolving = ModuleProvider->HasFinishedResolving();
			ModuleProvider->GetStats(&Stats);
		}
	}

	// Without a module provider (the Module trace channel was off) symbols can't be resolved, so there is nothing to wait for.
	if (bIsAnalysisComplete && (!bHasModuleProvider || bHasFinishedResolving))
	{
		UE_LOGF(LogRenderTrace, Display, "RenderTrace.ExportMaterialCacheTrace: %ls after %.1fs (%u symbols: %u cached, %u resolved, %u failed).",
			bHasModuleProvider ? TEXT("symbols resolved") : TEXT("no module provider, callstacks won't be resolved"),
			FPlatformTime::Seconds() - PendingExport->StartTime, Stats.SymbolsDiscovered, Stats.SymbolsCached, Stats.SymbolsResolved, Stats.SymbolsFailed);
		FinishExport(bHasModuleProvider);
		return false;
	}

	const double Now = FPlatformTime::Seconds();
	if (Now - PendingExport->StartTime > PendingExport->Timeout)
	{
		UE_LOGF(LogRenderTrace, Warning, "RenderTrace.ExportMaterialCacheTrace: timed out after %.0fs waiting for %ls, exporting anyway.",
			PendingExport->Timeout, bIsAnalysisComplete ? TEXT("symbols") : TEXT("analysis"));
		FinishExport(false);
		return false;
	}

	if (Now >= PendingExport->NextProgressTime)
	{
		PendingExport->NextProgressTime = Now + ProgressInterval;
		const uint32 NumDone = Stats.SymbolsCached + Stats.SymbolsResolved + Stats.SymbolsFailed;
		UE_LOGF(LogRenderTrace, Display, "RenderTrace.ExportMaterialCacheTrace: waiting for %ls (%u / %u symbols done).",
			bIsAnalysisComplete ? TEXT("symbols") : TEXT("analysis"), NumDone, Stats.SymbolsDiscovered);
	}

	return true;
}

void FRenderTraceExportCommand::FinishExport(bool bSymbolsResolved)
{
	TickerHandle.Reset();
	const FPendingExport Export = PendingExport.GetValue();
	PendingExport.Reset();

	bool bExported = false;
	if (const TSharedPtr<const TraceServices::IAnalysisSession> Session = RenderTraceExportCommandPrivate::GetAnalysisSession())
	{
		const double StartTime = FPlatformTime::Seconds();
		FString Error;
		bExported = ExportMaterialCacheTrace(*Session, Export.Filename, bSymbolsResolved, Error);
		if (bExported)
		{
			UE_LOGF(LogRenderTrace, Display, "RenderTrace.ExportMaterialCacheTrace: wrote \"%ls\" in %.1fs.", *Export.Filename, FPlatformTime::Seconds() - StartTime);
		}
		else
		{
			UE_LOGF(LogRenderTrace, Error, "RenderTrace.ExportMaterialCacheTrace: failed to write \"%ls\": %ls", *Export.Filename, *Error);
		}
	}

	if (!Export.bQuitWhenDone)
	{
		return;
	}

	if (bExported)
	{
		RequestEngineExit(TEXT("RenderTrace.ExportMaterialCacheTrace completed with -Quit."));
	}
	else
	{
		// UnrealInsights always returns 0 from a normal exit, so a failure can only be reported to the caller through a forced exit. The
		// database is closed (and deleted) at this point, so skipping the rest of the shutdown loses nothing.
		GLog->Flush();
		FPlatformMisc::RequestExitWithStatus(true, 1, TEXT("RenderTrace.ExportMaterialCacheTrace failed with -Quit."));
	}
}

} //namespace RenderTraceInsights
} //namespace UE

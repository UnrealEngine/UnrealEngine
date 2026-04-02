// Copyright Epic Games, Inc. All Rights Reserved.

#include "TraceQuery.h"
#include "JsonTraceAnalyzer.h"

#include "Misc/CommandLine.h"
#include "RequiredProgramMainCPPInclude.h"

// TraceAnalysis
#include "Trace/Analysis.h"
#include "Trace/DataStream.h"

// TraceServices — factory analyzers for CpuProfiler and Counters
#include "TraceServices/AnalyzerFactories.h"

#include <stdio.h>

DEFINE_LOG_CATEGORY(LogTraceQuery);

IMPLEMENT_APPLICATION(TraceQuery, "TraceQuery");

////////////////////////////////////////////////////////////////////////////////////////////////////

static void PrintUsage()
{
	fprintf(stderr, "Usage:\n");
	fprintf(stderr, "  TraceQuery <file.utrace> [options]\n");
	fprintf(stderr, "\n");
	fprintf(stderr, "Options:\n");
	fprintf(stderr, "  -logger=<name>        Filter by logger (Stats, Counters, CpuProfiler, or *)\n");
	fprintf(stderr, "  -event=<pattern>      Filter by event name (* wildcard)\n");
	fprintf(stderr, "  -counter=<name>       Filter counters by name substring (both Stats and Counters channels)\n");
	fprintf(stderr, "  -timers=<name>        Filter CPU profiler scopes by name substring\n");
	fprintf(stderr, "  -summary              Print event type summary, exit\n");
	fprintf(stderr, "  -startTime=<sec>      Only emit events after this time\n");
	fprintf(stderr, "  -endTime=<sec>        Only emit events before this time\n");
	fprintf(stderr, "\n");
	fprintf(stderr, "Output: JSONL on stdout (one JSON object per line)\n");
}

static bool ParseArgs(int32 ArgC, TCHAR const* const* ArgV, FTraceQueryOptions& OutOptions)
{
	if (ArgC < 2)
	{
		PrintUsage();
		return false;
	}

	OutOptions.InputFile = ArgV[1];

	for (int32 ArgIndex = 2; ArgIndex < ArgC; ++ArgIndex)
	{
		FString Arg = ArgV[ArgIndex];

		if (Arg.StartsWith(TEXT("-logger=")))
		{
			OutOptions.Logger = Arg.Mid(8);
		}
		else if (Arg.StartsWith(TEXT("-event=")))
		{
			OutOptions.EventPattern = Arg.Mid(7);
		}
		else if (Arg.StartsWith(TEXT("-counter=")))
		{
			OutOptions.CounterFilter = Arg.Mid(9);
		}
		else if (Arg.StartsWith(TEXT("-timers=")))
		{
			OutOptions.TimerFilter = Arg.Mid(8);
		}
		else if (Arg == TEXT("-summary"))
		{
			OutOptions.bSummaryOnly = true;
		}
		else if (Arg.StartsWith(TEXT("-startTime=")))
		{
			OutOptions.StartTime = FCString::Atod(*Arg.Mid(11));
		}
		else if (Arg.StartsWith(TEXT("-endTime=")))
		{
			OutOptions.EndTime = FCString::Atod(*Arg.Mid(9));
		}
		else
		{
			fprintf(stderr, "Warning: Unknown argument '%s'\n", TCHAR_TO_ANSI(*Arg));
		}
	}

	OutOptions.ResolveLoggerFlags();
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

static int32 TraceQueryMain(int32 ArgC, TCHAR const* const* ArgV)
{
	FTraceQueryOptions Options;
	if (!ParseArgs(ArgC, ArgV, Options))
	{
		return 1;
	}

	UE::Trace::FFileDataStream DataStream;
	if (!DataStream.Open(*Options.InputFile))
	{
		fprintf(stderr, "Error: Cannot open trace file '%s'\n", TCHAR_TO_ANSI(*Options.InputFile));
		return 2;
	}

	{
		FJsonTraceAnalyzer Analyzer(Options);

		UE::Trace::FAnalysisContext AnalysisContext;
		AnalysisContext.AddAnalyzer(Analyzer);

		// Create an analysis session (needed by TraceServices factory analyzers for string
		// interning, edit scopes, etc.). We drive analysis ourselves via FAnalysisContext::Process,
		// so the session doesn't need a data stream.
		TSharedPtr<TraceServices::IAnalysisSession> Session =
			TraceServices::CreateAnalysisSession(0, nullptr, TUniquePtr<UE::Trace::IInDataStream>(nullptr));

		// CPU profiler via TraceServices factory analyzer
		TSharedPtr<UE::Trace::IAnalyzer> CpuProfilerAnalyzer;
		FTraceQueryCpuProfilerProvider CpuProfilerProvider;
		if (Options.bWantCpuProfiler || Options.bWantAllEvents)
		{
			CpuProfilerProvider.Options = &Options;
			CpuProfilerProvider.ScopeGroups = &Analyzer.ScopeGroups;
			CpuProfilerProvider.NumCpuSpecs = &Analyzer.NumCpuSpecs;
			CpuProfilerProvider.NumCpuEvents = &Analyzer.NumCpuEvents;
			Analyzer.CpuProfilerProvider = &CpuProfilerProvider;
			CpuProfilerAnalyzer = TraceServices::CreateCpuProfilerAnalyzer(
				*Session, CpuProfilerProvider, CpuProfilerProvider);
			AnalysisContext.AddAnalyzer(*CpuProfilerAnalyzer);
		}

		// Counters via TraceServices factory analyzer
		TSharedPtr<UE::Trace::IAnalyzer> CountersAnalyzer;
		FTraceQueryCounterProvider CountersProvider;
		if (Options.bWantCounters || Options.bWantAllEvents)
		{
			CountersProvider.Options = &Options;
			CountersProvider.EmitCallback = [&Analyzer](const char* Line) { Analyzer.EmitJsonLine(Line); };
			CountersProvider.TimeFilterCallback = [&Analyzer](double T) { return Analyzer.PassesTimeFilter(T); };
			CountersProvider.JsonEscapeCallback = [](const FString& S) { return FJsonTraceAnalyzer::JsonEscape(S); };
			CountersProvider.NumCounterSpecs = &Analyzer.NumCounterSpecs;
			CountersProvider.NumCounterValues = &Analyzer.NumCounterValues;
			CountersAnalyzer = TraceServices::CreateCountersAnalyzer(*Session, CountersProvider);
			AnalysisContext.AddAnalyzer(*CountersAnalyzer);
		}

		AnalysisContext.Process(DataStream).Wait();
	}

	RequestEngineExit(TEXT("TraceQuery completed"));
	return 0;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FCommandLine::Set(TEXT(""));
	return TraceQueryMain(ArgC, ArgV);
}

// Copyright Epic Games, Inc. All Rights Reserved.

// UE59 AIX-7: effective configuration and command-line provenance for agent runs.
//  - After engine init, a run with a result (agent mode, -UERunHarness, -ResultFile=) prints one
//    `UE_RUN CONFIG {...}` marker: build configuration, the command line, the frame limiter and vsync cvars, and every
//    console variable whose value differs from its default with the value, the default and who set it (SetBy).
//  - Shipping and Test builds warn loudly about switches they ignore (-ini:, -ExecCmds, -dpcvars, -cvarsini).
//  - The console command `Config.Explain <cvar>` prints a variable's value, default, set-by and flags (any build with
//    console commands).

#include "Misc/ConfigProvenance.h"

#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/RunResult.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogConfigProvenance, Log, All);

namespace UE::ConfigProvenance
{
	namespace Private
	{
		static constexpr int32 MaxCVars = 400;

		static void AppendJsonString(FString& Out, FStringView Text)
		{
			Out.AppendChar(TEXT('"'));
			for (const TCHAR C : Text)
			{
				switch (C)
				{
				case TEXT('"'): Out += TEXT("\\\""); break;
				case TEXT('\\'): Out += TEXT("\\\\"); break;
				case TEXT('\n'): Out += TEXT("\\n"); break;
				case TEXT('\r'): Out += TEXT("\\r"); break;
				case TEXT('\t'): Out += TEXT("\\t"); break;
				default:
					if (C < 0x20)
					{
						Out += FString::Printf(TEXT("\\u%04x"), int32(C));
					}
					else
					{
						Out.AppendChar(C);
					}
				}
			}
			Out.AppendChar(TEXT('"'));
		}

		static FString SetByName(const IConsoleVariable* Var)
		{
			return GetConsoleVariableSetByName(EConsoleVariableFlags(Var->GetFlags() & ECVF_SetByMask));
		}

		static void AppendCVar(FString& Out, const TCHAR* Name, IConsoleVariable* Var)
		{
			Out += TEXT("{\"name\": ");
			AppendJsonString(Out, Name);
			Out += TEXT(", \"value\": ");
			AppendJsonString(Out, Var->GetString());
			Out += TEXT(", \"default\": ");
			AppendJsonString(Out, Var->GetDefaultValue());
			Out += TEXT(", \"set_by\": ");
			AppendJsonString(Out, SetByName(Var));
			Out += TEXT("}");
		}

		static void WarnIgnoredSwitches()
		{
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
			static const TCHAR* const Ignored[] = { TEXT("-ini:"), TEXT("-ExecCmds"), TEXT("-dpcvars"), TEXT("-cvarsini") };
			const TCHAR* CommandLine = FCommandLine::Get();
			for (const TCHAR* Switch : Ignored)
			{
				if (FCString::Stristr(CommandLine, Switch))
				{
					UE_LOGF(LogConfigProvenance, Warning, "%ls is ignored in %ls builds: this run does not use it.", Switch, LexToString(FApp::GetBuildConfiguration()));
					UE::RunResult::Marker(TEXT("ERROR"), FString::Printf(TEXT("{\"kind\": \"ignored_switch\", \"switch\": \"%s\"}"), Switch));
				}
			}
#endif
		}

		static void EmitConfigMarker()
		{
			WarnIgnoredSwitches();
			FString Out = TEXT("{\"build\": ");
			AppendJsonString(Out, LexToString(FApp::GetBuildConfiguration()));
			Out += TEXT(", \"command_line\": ");
			AppendJsonString(Out, FCommandLine::GetForLogging());
			Out += TEXT(", \"frame\": {");
			bool bFirst = true;
			for (const TCHAR* Name : { TEXT("t.MaxFPS"), TEXT("r.VSync"), TEXT("r.ScreenPercentage"), TEXT("sg.ResolutionQuality"), TEXT("r.AntiAliasingMethod") })
			{
				if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name, /*bTrackFrequentCalls*/ false))
				{
					Out += bFirst ? TEXT("") : TEXT(", ");
					bFirst = false;
					AppendJsonString(Out, Name);
					Out += TEXT(": ");
					AppendJsonString(Out, Var->GetString() + TEXT(" (") + SetByName(Var) + TEXT(")"));
				}
			}
			Out += TEXT("}, \"cvars_changed\": [");
			int32 Count = 0;
			int32 Skipped = 0;
			IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda([&Out, &Count, &Skipped](const TCHAR* Name, IConsoleObject* Object)
			{
				IConsoleVariable* Var = Object ? Object->AsVariable() : nullptr;
				if (!Var || (Var->GetFlags() & ECVF_Unregistered) || Var->GetString() == Var->GetDefaultValue())
				{
					return;
				}
				if (Count >= MaxCVars)
				{
					++Skipped;
					return;
				}
				Out += Count ? TEXT(", ") : TEXT("");
				AppendCVar(Out, Name, Var);
				++Count;
			}));
			Out += FString::Printf(TEXT("], \"cvars_changed_count\": %d, \"cvars_not_listed\": %d}"), Count + Skipped, Skipped);
			UE::RunResult::Marker(TEXT("CONFIG"), Out);
		}

		static std::atomic<bool> GInitialized{false};
	}

	void Private::Initialize()
	{
		bool bExpected = false;
		if (!GInitialized.compare_exchange_strong(bExpected, true))
		{
			return;
		}
		FCoreDelegates::GetOnPostEngineInit().AddStatic(&EmitConfigMarker);
	}
}

#if !NO_CVARS
static FAutoConsoleCommand GConfigExplainCommand(
	TEXT("Config.Explain"),
	TEXT("UE59 AIX-7: Config.Explain <cvar> prints a console variable's value, default, who set it (SetBy) and its flags."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() < 1)
		{
			UE_LOGF(LogConfigProvenance, Display, "Usage: Config.Explain <cvar>");
			return;
		}
		IConsoleObject* Object = IConsoleManager::Get().FindConsoleObject(*Args[0], /*bTrackFrequentCalls*/ false);
		IConsoleVariable* Var = Object ? Object->AsVariable() : nullptr;
		if (!Var)
		{
			UE_LOGF(LogConfigProvenance, Display, "Config.Explain: %ls is not a console variable.", *Args[0]);
			return;
		}
		UE_LOGF(LogConfigProvenance, Display, "Config.Explain %ls = %ls (default %ls; set by %ls; flags 0x%08x%ls)", *Args[0], *Var->GetString(),
			*Var->GetDefaultValue(), *UE::ConfigProvenance::Private::SetByName(Var), uint32(Var->GetFlags()),
			(Var->GetFlags() & ECVF_ReadOnly) ? TEXT(", read-only") : TEXT(""));
	}));
#endif

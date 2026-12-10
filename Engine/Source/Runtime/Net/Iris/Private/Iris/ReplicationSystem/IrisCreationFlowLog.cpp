// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/IrisCreationFlowLog.h"

#include "Containers/Map.h"
#include "HAL/IConsoleManager.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/ReplicationSystem/IrisCreationFlowLogConfig.h"
#include "Misc/CString.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectKey.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"

#if UE_NET_ENABLE_IRISCREATIONFLOWLOG

DEFINE_LOG_CATEGORY(LogIrisCreationFlow);

namespace UE::Net::Private::CreationFlowLog
{

struct FCreationFlowLogRule
{
	bool bMatched = false;
	bool bTraceOwningConnectionOnly = false;
};

// Filters added with Net.Iris.CreationFlow.AddClassFilter. Kept apart from the config object so they are never saved to config
// and survive a config reload. A console filter overrides a config filter for the same class.
static TArray<FCreationFlowLogClassConfig> GConsoleClassFilters;

static TConstArrayView<FCreationFlowLogClassConfig> GetConfigClassFilters()
{
	const UIrisCreationFlowLogConfig* ConfigObj = UIrisCreationFlowLogConfig::GetConfig();
	return ConfigObj != nullptr ? ConfigObj->GetClassFilters() : TConstArrayView<FCreationFlowLogClassConfig>();
}

static const FCreationFlowLogClassConfig* FindClassFilter(const FTopLevelAssetPath& ClassPath)
{
	const auto MatchesClassPath = [&ClassPath](const FCreationFlowLogClassConfig& Entry) { return Entry.ClassPath == ClassPath; };
	if (const FCreationFlowLogClassConfig* ConsoleFilter = GConsoleClassFilters.FindByPredicate(MatchesClassPath))
	{
		return ConsoleFilter;
	}
	return GetConfigClassFilters().FindByPredicate(MatchesClassPath);
}

static FCreationFlowLogRule ResolveRule(const UClass* Class)
{
	IRIS_PROFILER_SCOPE(CreationFlowLog_ResolveRule);

	if (Class == nullptr)
	{
		return FCreationFlowLogRule{};
	}

	for (const UClass* CurrentClass = Class; CurrentClass != nullptr; CurrentClass = CurrentClass->GetSuperClass())
	{
		const FCreationFlowLogClassConfig* Entry = FindClassFilter(CurrentClass->GetClassPathName());
		if (Entry != nullptr && (CurrentClass == Class || Entry->bIncludeSubclasses))
		{
			return FCreationFlowLogRule{ .bMatched = true, .bTraceOwningConnectionOnly = Entry->bTraceOwningConnectionOnly };
		}
	}

	return FCreationFlowLogRule{};
}

// TObjectKey survives UClass destruction, so stale entries are unreachable rather than dangling.
// Entries are cleared in PruneStaleEntries on PostGarbageCollect.
static TMap<TObjectKey<UClass>, FCreationFlowLogRule> GCreationFlowLogRuleCache;
static FDelegateHandle GPostGarbageCollectHandle;

static FCreationFlowLogRule FindOrCacheRule(const UClass* Class)
{
	IRIS_PROFILER_SCOPE(CreationFlowLog_FindOrCacheRule);
	check(Class != nullptr);
	const TObjectKey<UClass> Key(Class);
	if (const FCreationFlowLogRule* Cached = GCreationFlowLogRuleCache.Find(Key))
	{
		return *Cached;
	}
	const FCreationFlowLogRule Rule = ResolveRule(Class);
	GCreationFlowLogRuleCache.Add(Key, Rule);
	return Rule;
}

static void PruneStaleEntries()
{
	IRIS_PROFILER_SCOPE(CreationFlowLog_PruneStaleEntries);

	for (auto It = GCreationFlowLogRuleCache.CreateIterator(); It; ++It)
	{
		if (It.Key().ResolveObjectPtr() == nullptr)
		{
			It.RemoveCurrent();
		}
	}
}

static void LogClassFilter(const FCreationFlowLogClassConfig& Filter)
{
	UE_LOGF(LogIrisCreationFlow, Display, "  ClassPath=%ls IncludeSubclasses=%d OwningConnectionOnly=%d", *Filter.ClassPath.ToString(), Filter.bIncludeSubclasses ? 1 : 0, Filter.bTraceOwningConnectionOnly ? 1 : 0);
}

static void LogVerbosityHint()
{
	if (!UE_LOG_ACTIVE(LogIrisCreationFlow, Verbose))
	{
		UE_LOGF(LogIrisCreationFlow, Display, "Creation flow events log at Verbose. Run 'Log LogIrisCreationFlow Verbose' to see them.");
	}
}

static bool TryParseClassPath(const FString& Text, FTopLevelAssetPath& OutClassPath)
{
	// TrySetPath ensures on short names and export text paths, and FName is fatal on names of NAME_SIZE or more.
	if (!Text.StartsWith(TEXT("/")) || Text.Contains(TEXT("'")) || Text.Len() >= NAME_SIZE)
	{
		return false;
	}
	return OutClassPath.TrySetPath(Text) && !OutClassPath.GetAssetName().IsNone();
}

static bool TryParseBoolArg(const FString& Arg, const TCHAR* Key, bool& OutValue)
{
	if (!Arg.StartsWith(Key))
	{
		return false;
	}

	const FString Value = Arg.RightChop(FCString::Strlen(Key));
	if (Value != TEXT("0") && Value != TEXT("1"))
	{
		return false;
	}
	OutValue = Value == TEXT("1");
	return true;
}

static void AddClassFilterCommand(const TArray<FString>& Args)
{
	if (Args.IsEmpty())
	{
		UE_LOGF(LogIrisCreationFlow, Error, "Net.Iris.CreationFlow.AddClassFilter: missing ClassPath. Usage: Net.Iris.CreationFlow.AddClassFilter <ClassPath> [IncludeSubclasses=0|1] [OwningConnectionOnly=0|1]");
		return;
	}

	FCreationFlowLogClassConfig Filter;
	if (!TryParseClassPath(Args[0], Filter.ClassPath))
	{
		UE_LOGF(LogIrisCreationFlow, Error, "Net.Iris.CreationFlow.AddClassFilter: '%ls' is not a class path. Example: /Script/Engine.PlayerState.", *Args[0]);
		return;
	}

	for (int32 ArgIndex = 1; ArgIndex < Args.Num(); ++ArgIndex)
	{
		const FString& Arg = Args[ArgIndex];
		if (!TryParseBoolArg(Arg, TEXT("IncludeSubclasses="), Filter.bIncludeSubclasses) && !TryParseBoolArg(Arg, TEXT("OwningConnectionOnly="), Filter.bTraceOwningConnectionOnly))
		{
			UE_LOGF(LogIrisCreationFlow, Error, "Net.Iris.CreationFlow.AddClassFilter: unknown argument '%ls'. Expected IncludeSubclasses=0|1 or OwningConnectionOnly=0|1.", *Arg);
			return;
		}
	}

	if (FCreationFlowLogClassConfig* Existing = GConsoleClassFilters.FindByPredicate([&Filter](const FCreationFlowLogClassConfig& Entry) { return Entry.ClassPath == Filter.ClassPath; }))
	{
		*Existing = Filter;
	}
	else
	{
		GConsoleClassFilters.Add(Filter);
	}
	UE::Net::CreationFlowLog::ClearCache();

	UE_LOGF(LogIrisCreationFlow, Display, "Added creation flow class filter:");
	LogClassFilter(Filter);
	LogVerbosityHint();
}

static void RemoveClassFilterCommand(const TArray<FString>& Args)
{
	FTopLevelAssetPath ClassPath;
	if (Args.Num() != 1 || !TryParseClassPath(Args[0], ClassPath))
	{
		UE_LOGF(LogIrisCreationFlow, Error, "Usage: Net.Iris.CreationFlow.RemoveClassFilter <ClassPath>");
		return;
	}

	if (GConsoleClassFilters.RemoveAll([&ClassPath](const FCreationFlowLogClassConfig& Entry) { return Entry.ClassPath == ClassPath; }) == 0)
	{
		UE_LOGF(LogIrisCreationFlow, Error, "Net.Iris.CreationFlow.RemoveClassFilter: no filter added with Net.Iris.CreationFlow.AddClassFilter for '%ls'. Config filters are set in [/Script/IrisCore.IrisCreationFlowLogConfig] in Engine.ini.", *ClassPath.ToString());
		return;
	}
	UE::Net::CreationFlowLog::ClearCache();

	UE_LOGF(LogIrisCreationFlow, Display, "Removed creation flow class filter for '%ls'.", *ClassPath.ToString());
}

static void LogClassFilters(const TCHAR* Source, TConstArrayView<FCreationFlowLogClassConfig> Filters)
{
	UE_LOGF(LogIrisCreationFlow, Display, "%d creation flow class filter(s) from %ls:", Filters.Num(), Source);
	for (const FCreationFlowLogClassConfig& Filter : Filters)
	{
		LogClassFilter(Filter);
	}
}

static void PrintClassFiltersCommand()
{
	const TConstArrayView<FCreationFlowLogClassConfig> ConfigFilters = GetConfigClassFilters();
	if (GConsoleClassFilters.IsEmpty() && ConfigFilters.IsEmpty())
	{
		UE_LOGF(LogIrisCreationFlow, Display, "No creation flow class filters. Add one with Net.Iris.CreationFlow.AddClassFilter or [/Script/IrisCore.IrisCreationFlowLogConfig] +ClassFilters in Engine.ini.");
	}
	else
	{
		LogClassFilters(TEXT("Net.Iris.CreationFlow.AddClassFilter"), GConsoleClassFilters);
		LogClassFilters(TEXT("config"), ConfigFilters);
	}
	LogVerbosityHint();
}

static FAutoConsoleCommand NetIrisCreationFlowAddClassFilter(
	TEXT("Net.Iris.CreationFlow.AddClassFilter"),
	TEXT("Adds or updates an Iris creation flow log class filter. Not saved to config, and overrides a config filter for the same class.\n")
	TEXT("Args: <ClassPath> [IncludeSubclasses=0|1] [OwningConnectionOnly=0|1], both default 1.\n")
	TEXT("Matching root objects log their creation steps to LogIrisCreationFlow at Verbose."),
	FConsoleCommandWithArgsDelegate::CreateStatic(&AddClassFilterCommand));

static FAutoConsoleCommand NetIrisCreationFlowRemoveClassFilter(
	TEXT("Net.Iris.CreationFlow.RemoveClassFilter"),
	TEXT("Removes a class filter added with Net.Iris.CreationFlow.AddClassFilter. Args: <ClassPath>"),
	FConsoleCommandWithArgsDelegate::CreateStatic(&RemoveClassFilterCommand));

static FAutoConsoleCommand NetIrisCreationFlowPrintClassFilters(
	TEXT("Net.Iris.CreationFlow.PrintClassFilters"),
	TEXT("Prints the Iris creation flow log class filters, from config and from Net.Iris.CreationFlow.AddClassFilter."),
	FConsoleCommandDelegate::CreateStatic(&PrintClassFiltersCommand));

} // namespace UE::Net::Private::CreationFlowLog

namespace UE::Net::CreationFlowLog
{

bool IsTracedClass(const UClass* Class)
{
	return Private::CreationFlowLog::FindOrCacheRule(Class).bMatched;
}

bool ShouldEmitForConnection(const UObject* Instance, uint32 OwningConnectionId, uint32 TargetConnectionId)
{
	if (Instance == nullptr)
	{
		return false;
	}

	const Private::CreationFlowLog::FCreationFlowLogRule Rule = Private::CreationFlowLog::FindOrCacheRule(Instance->GetClass());
	if (!Rule.bMatched)
	{
		return false;
	}

	if (Rule.bTraceOwningConnectionOnly)
	{
		return OwningConnectionId == TargetConnectionId;
	}

	return true;
}

void ClearCache()
{
	check(IsInGameThread());
	Private::CreationFlowLog::GCreationFlowLogRuleCache.Reset();
}

void Init()
{
	if (!Private::CreationFlowLog::GPostGarbageCollectHandle.IsValid())
	{
		Private::CreationFlowLog::GPostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddStatic(&Private::CreationFlowLog::PruneStaleEntries);
	}
}

void Shutdown()
{
	if (Private::CreationFlowLog::GPostGarbageCollectHandle.IsValid())
	{
		FCoreUObjectDelegates::GetPostGarbageCollect().Remove(Private::CreationFlowLog::GPostGarbageCollectHandle);
		Private::CreationFlowLog::GPostGarbageCollectHandle.Reset();
	}
	Private::CreationFlowLog::GCreationFlowLogRuleCache.Reset();
}

} // namespace UE::Net::CreationFlowLog

#endif // UE_NET_ENABLE_IRISCREATIONFLOWLOG

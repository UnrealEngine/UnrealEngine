// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderTracing.h"
#include "Trace/Trace.inl"
#include "Async/SharedLock.h"
#include "Async/SharedMutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "HAL/PlatformTime.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CString.h"
#include "Misc/Parse.h"
#include "String/ParseTokens.h"
#include "UObject/NameTypes.h"
#include "RHIDefinitions.h"

UE_TRACE_CHANNEL_DEFINE(RenderTraceChannel,
	"RHI command lists, render-graph (RDG) passes, translate jobs, GPU payload submissions and sync points/fences; "
	"consumed by the RenderTraceInsights plugin.");

#if UE_RENDER_TRACING_ENABLED

namespace RenderTracing
{

// Start with everything enabled to make sure we don't lose any events before initialization runs.
ERenderTracingChannels GRenderTracingChannels = ERenderTracingChannels::All;

static void SetChannels(IConsoleVariable* CVar)
{
	FString ChannelString;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-rendertracechannels="), ChannelString, false))
	{
		ChannelString = CVar->GetString();
	}

	GRenderTracingChannels = ERenderTracingChannels::None;

	FStringView Trimmed = FStringView(ChannelString).TrimStartAndEnd();
	if (Trimmed.IsEmpty() || Trimmed.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		UE_LOGF(LogRHI, Log, "Render tracing: all channels disabled.");
		return;
	}

	UE::String::ParseTokens(Trimmed, TEXT(','), [](FStringView Token)
	{
		FStringView Name = Token.TrimStartAndEnd();
		if      (Name.Equals(TEXT("RDGPasses"),			ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::RDGPasses; }
		else if (Name.Equals(TEXT("RHICmdLists"),		ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::RHICmdLists; }
		else if (Name.Equals(TEXT("RHITranslation"),	ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::RHITranslation; }
		else if (Name.Equals(TEXT("RHISubmission"),		ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::RHISubmission; }
		else if (Name.Equals(TEXT("MaterialCache"),		ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::MaterialCache; }
		else if (Name.Equals(TEXT("Submission"),		ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::Submission; }
		else if (Name.Equals(TEXT("All"),				ESearchCase::IgnoreCase)) { GRenderTracingChannels |= ERenderTracingChannels::All; }
		else
		{
			UE_LOGF(LogRHI, Warning, "Unknown render tracing channel '%.*ls', ignoring.", Name.Len(), Name.GetData());
		}
	});

	UE_LOGF(LogRHI, Log, "Render tracing channels set: '%ls' -> 0x%llx", *ChannelString, static_cast<uint64>(GRenderTracingChannels));
}

// Read-only cvar which controls which channels are enabled. We add a change callback because we want to allow the value to be overridden by
// the hotfix system, which runs after the Initialize() call below. The command line flag (-rendertracechannels) always takes precedence,
// regardless of having a hotfix value or not.
static TAutoConsoleVariable<FString> CVarRenderTraceChannels(
	TEXT("r.Trace.Channels"),
	TEXT("Submission"),
	TEXT("Comma-separated list of render tracing channels to enable. Valid values are the members of the ERenderTracingChannels enum.\n")
	TEXT("Use 'none' or an empty string to disable all channels. Override via -rendertracechannels=<channels> on the command line."),
	FConsoleVariableDelegate::CreateStatic(&SetChannels),
	ECVF_ReadOnly
);

void Initialize()
{
	SetChannels(CVarRenderTraceChannels.AsVariable());
}

UE_TRACE_EVENT_BEGIN(RenderTrace, StringSpecMessage, NoSync | Important)
	UE_TRACE_EVENT_FIELD(uint32, StringID)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, String)
UE_TRACE_EVENT_END()

static UE::FSharedMutex GStringLock;
static TMap<uint64, uint32> GStringMap;
static uint32 GNextStringID = 1;

uint32 InternString(uint64 Key, const TCHAR* String, int32 Length)
{
	{
		// We expect most calls to hit the map, so first we do a lookup with a read lock.
		UE::TSharedLock<UE::FSharedMutex> ReadLock(GStringLock);
		if (const uint32* ExistingID = GStringMap.Find(Key))
		{
			return *ExistingID;
		}
	}

	// The string isn't mapped to an ID yet, take the writer lock. Do another lookup in case someone else inserts while
	// we're waiting for the lock. The spec event is logged while still holding the lock, so that the ID can never reach
	// another thread, and from there a trace event, before the contents it refers to.
	UE::TUniqueLock<UE::FSharedMutex> WriteLock(GStringLock);
	if (const uint32* ExistingID = GStringMap.Find(Key))
	{
		return *ExistingID;
	}

	if (Length < 0)
	{
		Length = FCString::Strlen(String);
	}

	const uint32 NewStringID = GNextStringID++;
	GStringMap.Add(Key, NewStringID);

	UE_TRACE_LOG(RenderTrace, StringSpecMessage, RenderTraceChannel, Length * sizeof(TCHAR))
		<< StringSpecMessage.StringID(NewStringID)
		<< StringSpecMessage.String(String, Length);

	return NewStringID;
}

uint32 FindInternedString(uint64 Key)
{
	UE::TSharedLock<UE::FSharedMutex> ReadLock(GStringLock);
	const uint32* ExistingID = GStringMap.Find(Key);
	return ExistingID ? *ExistingID : InvalidStringID;
}

uint32 InternString(uint64 Key, FStringView String)
{
	return InternString(Key, String.GetData(), String.Len());
}

uint32 InternString(FStringView String)
{
	// FNV-1a hash. If two distinct strings happen to produce the same value they will share an ID, because GStringMap
	// maps hash values to strings directly, without comparing contents, for speed reasons. However, the probability of
	// this happening is exceedingly small so we accept the risk in practice.
	uint64 Hash = 0xcbf29ce484222325ull;
	for (TCHAR Char : String)
	{
		Hash ^= static_cast<uint64>(Char);
		Hash *= 0x100000001b3ull;
	}

	// FNV-1a ends on a multiply, which diffuses upwards, so its top bits are its strongest. Fold them into the rest of
	// the hash rather than discarding them when making room for the namespace.
	Hash ^= Hash >> StringKeyBits;

	return InternString(StringKeyContentHash | (Hash & StringKeyPayloadMask), String);
}

uint32 InternStaticString(const TCHAR* String)
{
	// Collisions are not possible when using the address of an immortal string as the key. User mode addresses never
	// reach into the top 8 bits, which the key reserves for the namespace.
	const uint64 Key = StringKeyStaticAddress | (reinterpret_cast<uintptr_t>(String) & StringKeyPayloadMask);
	return InternString(Key, String);
}

uint32 InternName(FName Name)
{
	// Name entries are never freed, so the display index and number identify the string for the lifetime of the process. Numbers
	// rarely reach 2^24, so fold their top bits into the index rather than discarding them when making room for the namespace.
	const uint64 PackedKey = (static_cast<uint64>(static_cast<uint32>(Name.GetNumber())) << 32) | Name.GetDisplayIndex().ToUnstableInt();
	const uint64 Key = StringKeyFName | ((PackedKey ^ (PackedKey >> StringKeyBits)) & StringKeyPayloadMask);

	const uint32 ExistingID = FindInternedString(Key);
	return ExistingID != InvalidStringID ? ExistingID : InternString(Key, Name.ToString());
}

}
#endif

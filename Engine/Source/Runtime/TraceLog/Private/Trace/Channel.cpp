// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Trace/Detail/Channel.h"

#include "Math/UnrealMathUtility.h"
#include "Trace/Detail/Atomic.h"
#include "Trace/Lock.h"
#include "Trace/Platform.h"
#include "Trace/Trace.h"
#include "Trace/Trace.inl"

#include <ctype.h>

#if TRACE_PRIVATE_MINIMAL_ENABLED

namespace UE {
namespace Trace {

////////////////////////////////////////////////////////////////////////////////
struct FTraceChannel : public FChannel
{
	bool IsEnabled() const { return true; }
	explicit operator bool() const { return true; }
};

static FTraceChannel	TraceLogChannelDetail;
FChannel&				TraceLogChannel			= TraceLogChannelDetail;

///////////////////////////////////////////////////////////////////////////////
// The channel announce is a uncached important event, written by the writer for
// the registered channels with the other built-in events (see
// FChannel::AnnounceChannels() and Writer_SendBuiltinEvents()). The toggles are
// normal events, written on the toggling thread, with a serial so that the toggles
// of different threads are analyzed in order.
UE_TRACE_MINIMAL_EVENT_BEGIN(Trace, ChannelAnnounce, Important|Uncached|NoSync)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Id)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, RegisterCycle) // May be before trace init
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle) // Time the enabled state was sampled
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, IsEnabled)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, ReadOnly)
	UE_TRACE_MINIMAL_EVENT_FIELD(AnsiString, Name)
UE_TRACE_MINIMAL_EVENT_END()

UE_TRACE_MINIMAL_EVENT_BEGIN(Trace, ChannelToggle)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint32, Id)
	UE_TRACE_MINIMAL_EVENT_FIELD(bool, IsEnabled)
	UE_TRACE_MINIMAL_EVENT_FIELD(uint64, Cycle)
UE_TRACE_MINIMAL_EVENT_END()

// Static registration so the announce is described on connection, before it is
// first emitted.
static struct FChannelAnnounceEventRegistrator
{
	FChannelAnnounceEventRegistrator()
	{
		FTraceChannelAnnounceFields::GetUid();
	}
} GChannelAnnounceEventRegistrator;

///////////////////////////////////////////////////////////////////////////////
static FChannel* volatile	GHeadChannel;			// = nullptr; the registered channels, the most recent first
static FChannel*			GEnumeratedChannelHead;	// = nullptr; GHeadChannel at the last tracked enumeration, see FChannel::Enumerate()
static bool 				GChannelsInitialized;

////////////////////////////////////////////////////////////////////////////////
static uint32 GetChannelHash(const ANSICHAR* Input, int32 Length)
{
	// Make channel names tolerant to ending 's' (or 'S').
	// Example: "Log", "log", "logs", "LOGS" and "LogsChannel" will all match as being the same channel.
	if (Length > 0 && (Input[Length - 1] | 0x20) == 's')
	{
		--Length;
	}

	uint32 Result = 0x811c9dc5;
	for (; Length; ++Input, --Length)
	{
		Result ^= *Input | 0x20; // a cheap ASCII-only case insensitivity.
		Result *= 0x01000193;
	}
	return Result;
}

///////////////////////////////////////////////////////////////////////////////
static uint32 GetChannelNameLength(const ANSICHAR* ChannelName)
{
	// Strip "Channel" suffix if it exists
	size_t Len = uint32(strlen(ChannelName));
	if (Len > 7)
	{
		if (strcmp(ChannelName + Len - 7, "Channel") == 0)
		{
			Len -= 7;
		}
	}

	return uint32(Len);
}



///////////////////////////////////////////////////////////////////////////////
const FChannel* FChannel::Iter::GetNext()
{
	using namespace Private;

	if (Cursor == End)
	{
		return nullptr;
	}

	FChannel* Ret = Cursor;
	Cursor = AtomicLoadRelaxed(&Ret->Next);
	return Ret;
}



///////////////////////////////////////////////////////////////////////////////
FChannel::Iter FChannel::Enumerate(EChannelEnumeration Enumeration)
{
	using namespace Private;

	// Channels are prepended to the list, so the channels registered since the last
	// tracked enumeration are the ones ahead of the head it saw. A channel registered
	// while enumerating is ahead of the head read here, and enumerated by the next
	// New enumeration.
	FChannel* Head = AtomicLoadAcquire(&GHeadChannel);
	FChannel* End = (Enumeration == EChannelEnumeration::New) ? GEnumeratedChannelHead : nullptr;
	if (Enumeration != EChannelEnumeration::All)
	{
		GEnumeratedChannelHead = Head;
	}
	return { Head, End };
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::AnnounceChannels(EChannelEnumeration Enumeration)
{
	Iter Channels = Enumerate(Enumeration);
	while (const FChannel* Channel = Channels.GetNext())
	{
		Channel->Announce();
	}
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::Setup(const ANSICHAR* InChannelName, const InitArgs& InArgs)
{
	using namespace Private;

	Name.Ptr = InChannelName;
	Name.Len = GetChannelNameLength(Name.Ptr);
	Name.Hash = GetChannelHash(Name.Ptr, Name.Len);
	Args = InArgs;
	RegisterCycle = TimeGetTimestamp();

	// If channel is initialized after all channels are disabled (post static init)
	// this channel needs to be disabled too. The state is set before the channel is
	// in the list, so that it is announced with its actual state.
	if (GChannelsInitialized)
	{
		Enabled = -1;
	}

	// Prepend channel to the linked list of channels.
	for (;; PlatformYield())
	{
		FChannel* HeadChannel = AtomicLoadRelaxed(&GHeadChannel);
		AtomicStoreRelaxed(&Next, HeadChannel);
		if (AtomicCompareExchangeRelease(&GHeadChannel, this, Next))
		{
			break;
		}
	}

	// Initialize() may have disabled the channels in the list before this one was
	// in it.
	if (GChannelsInitialized)
	{
		AtomicCompareExchangeRelease(&Enabled, -1, 0);
	}
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::Announce() const
{
	UE_TRACE_MINIMAL_LOG(Trace, ChannelAnnounce, TraceLogChannel, Name.Len * sizeof(ANSICHAR))
		<< ChannelAnnounce.Id(Name.Hash)
		<< ChannelAnnounce.RegisterCycle(RegisterCycle)
		<< ChannelAnnounce.Cycle(Private::TimeGetTimestamp())
		<< ChannelAnnounce.IsEnabled(IsEnabled())
		<< ChannelAnnounce.ReadOnly(Args.bReadOnly)
		<< ChannelAnnounce.Name(Name.Ptr, Name.Len);
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::Initialize()
{
	// During static initialization, all channels are created as enabled (zero),
	// and act like so from the process start until this method is called (i.e. when Trace is initialized).
	// Now we can disable all channels.
	// Channels specified on the command line (using -trace=<channels> argument)
	// will be further re-enabled after this call.
	ToggleAllInternal(false, false);
	GChannelsInitialized = true;
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::ToggleAll(bool bEnabled)
{
	ToggleAllInternal(bEnabled, true);
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::ToggleAllInternal(bool bEnabled, bool bIssueCallback)
{
	using namespace Private;

	for (FChannel* Channel = AtomicLoadAcquire(&GHeadChannel); Channel != nullptr; Channel = AtomicLoadRelaxed(&Channel->Next))
	{
		Channel->ToggleInternal(bEnabled, bIssueCallback);
	}
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::PanicDisableAll()
{
	using namespace Private;

	for (FChannel* Channel = AtomicLoadAcquire(&GHeadChannel); Channel != nullptr; Channel = AtomicLoadRelaxed(&Channel->Next))
	{
		AtomicStoreRelaxed(&Channel->Enabled, -1);
	}
}

///////////////////////////////////////////////////////////////////////////////
FChannel* FChannel::FindChannel(const ANSICHAR* ChannelName)
{
	const uint32 ChannelNameLen = GetChannelNameLength(ChannelName);
	const uint32 ChannelNameHash = GetChannelHash(ChannelName, ChannelNameLen);
	return FindChannel(ChannelNameHash);
}

///////////////////////////////////////////////////////////////////////////////
FChannel* FChannel::FindChannel(FChannelId ChannelId)
{
	using namespace Private;

	for (FChannel* Channel = AtomicLoadAcquire(&GHeadChannel); Channel != nullptr; Channel = AtomicLoadRelaxed(&Channel->Next))
	{
		if (Channel->Name.Hash == ChannelId)
		{
			return Channel;
		}
	}

	return nullptr;
}

///////////////////////////////////////////////////////////////////////////////
void FChannel::EnumerateChannels(ChannelIterCallback Func, void* User)
{
	using namespace Private;

	FChannelInfo Info;
	for (FChannel* Channel = AtomicLoadAcquire(&GHeadChannel); Channel != nullptr; Channel = AtomicLoadRelaxed(&Channel->Next))
	{
		Info.Name = Channel->Name.Ptr;
		Info.Desc = Channel->Args.Desc;
		Info.bIsEnabled = Channel->IsEnabled();
		Info.bIsReadOnly = Channel->Args.bReadOnly;
		Info.Id = Channel->Name.Hash;
		bool Result = Func(Info, User);
		if (!Result)
		{
			return;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////
bool FChannel::Toggle(bool bEnabled, const TCHAR** OutReason)
{
	return ToggleInternal(bEnabled, true, OutReason);
}

///////////////////////////////////////////////////////////////////////////////
bool FChannel::ToggleInternal(bool bEnabled, bool bIssueCallback, const TCHAR** OutReason)
{
	using namespace Private;

	Private::FLock ScopedLock(&Lock);
	if (ScopedLock.TimedOut())
	{
		static const TCHAR* TimedOutError = TEXT("Timed out waiting for lock");
		if (OutReason)
		{
			*OutReason = TimedOutError;
		}
		return IsEnabled();
	}

	const int32 NewEnabled = bEnabled ? 1 : -1;
	if (AtomicLoadRelaxed(&Enabled) == NewEnabled)
	{
		return IsEnabled();
	}

	bool bCanToggle = bIssueCallback ? OnToggle(bEnabled, OutReason) : true;
	if (bCanToggle)
	{
		AtomicStoreRelaxed(&Enabled, NewEnabled);

		UE_TRACE_MINIMAL_LOG(Trace, ChannelToggle, TraceLogChannel)
			<< ChannelToggle.Id(Name.Hash)
			<< ChannelToggle.IsEnabled(IsEnabled())
			<< ChannelToggle.Cycle(TimeGetTimestamp());

		OnToggled(bEnabled);
	}

	return IsEnabled();
}

///////////////////////////////////////////////////////////////////////////////
bool FChannel::Toggle(const ANSICHAR* ChannelName, bool bEnabled)
{
	if (FChannel* Channel = FChannel::FindChannel(ChannelName))
	{
		return Channel->ToggleInternal(bEnabled, true);
	}
	return false;
}

} // namespace Trace
} // namespace UE

#endif // TRACE_PRIVATE_MINIMAL_ENABLED

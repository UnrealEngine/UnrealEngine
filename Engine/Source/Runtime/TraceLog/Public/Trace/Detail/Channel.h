// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Defines.h"
#include "Trace/Config.h"
#include "Trace/Trace.h"

#if TRACE_PRIVATE_MINIMAL_ENABLED

#include "CoreTypes.h"

namespace UE {
namespace Trace {


typedef bool ChannelIterCallback(const FChannelInfo& OutChannelInfo, void*);

/** Which channels an enumeration of the registered channels visits (see FChannel::AnnounceChannels()). */
enum class EChannelEnumeration : uint8
{
	/** All channels, do not update tracking. */
	All,
	/** All channels and set tracking. */
	AllAndSet,
	/** The channels registered since the previous AllAndSet or New enumeration. */
	New,
};

/*
	A named channel which can be used to filter trace events. Channels can be
	combined using the '|' operator which allows expressions like

	```
	UE_TRACE_LOG(FooWriter, FooEvent, FooChannel|BarChannel);
	```

	Note that this works as an AND operator, similar to how a bitmask is constructed.

	Channels are by default enabled until FChannel::Initialize() is called. This is to allow
	events to be emitted during static initialization. In fact all events during
	this phase are always emitted.
*/
class AUTORTFM_OVERRIDE_MAY_DISABLE FChannel
{
public:
	/** Iterates over a range of the registered channels, from Cursor up to (excluding) End. */
	struct Iter
	{
		const FChannel*	GetNext();
		FChannel*		Cursor;
		FChannel*		End;
	};

	struct InitArgs
	{
		/**
		 * User facing description string.
		 */
		const ANSICHAR* Desc;
		/**
		 * If set, channel cannot be changed during a run, only set through command line.
		 */
		bool bReadOnly;
	};

	/**
	 * Initializes a channel. Used by channel macros, do no use directly.
	 */
	TRACELOG_API void Setup(const ANSICHAR* InChannelName, const InitArgs& Args);

	/**
	 * Allows channels to act pre state change deny the change from happening.
	 *
	 * @param bNewState Desired new state for channel
	 * @param OutReason Deny reason. Set only when returning false.
	 * @return True when new state is acceptable, false otherwise.
	 */
	virtual bool OnToggle(bool bNewState, const TCHAR** OutReason) { return true; }

	/**
	 * Allows channels to act post state change. At this point it is possible to emit
	 * events on this channel.
	 *
	 * @param bNewState New state for the channel
	 */
	virtual void OnToggled(bool bNewState) {}

	/**
	 * Toggles the channel state (on/off). If the channel could not be toggled an optional
	 * deny reason can be accessed.
	 *
	 * @param bEnabled Requested state
	 * @param OutReason Optional string pointer. Will contain deny reason on failure.
	 * @return New channel state
	 */
	TRACELOG_API bool	Toggle(bool bEnabled, const TCHAR** OutReason = nullptr);

	static void Initialize();

	/**
	 * Writes a Trace.ChannelAnnounce event, with the current state, for each of the
	 * enumerated channels. The announce is a uncached important event, only written
	 * by TraceLog's writer. A channel registered during a AllAndSet or New enumeration 
	 * may only be enumerated by the next New enumeration. AllAndSet and New enumerations 
	 * must not run concurrently.
	 *
	 * @param Enumeration Which channels to announce.
	 */
	static void AnnounceChannels(EChannelEnumeration Enumeration);

	static bool Toggle(const ANSICHAR* ChannelName, bool bEnabled);
	static void ToggleAll(bool bEnabled);
	static void PanicDisableAll(); // Disabled channels wont be logged with UE_TRACE_LOG
	static FChannel* FindChannel(const ANSICHAR* ChannelName);
	static FChannel* FindChannel(FChannelId ChannelId);
	static void EnumerateChannels(ChannelIterCallback Func, void* User);
	bool IsEnabled() const;
	bool IsReadOnly() const { return Args.bReadOnly; };
	uint32 GetName(const ANSICHAR** OutName) const;
	explicit operator bool () const;
	bool operator | (const FChannel& Rhs) const;

private:
	static Iter Enumerate(EChannelEnumeration Enumeration);
	bool ToggleInternal(bool bEnabled, bool bIssueCallback, const TCHAR** OutReason = nullptr);
	static void ToggleAllInternal(bool bEnabled, bool bIssueCallback);
	void Announce() const;
	
	FChannel* volatile Next;
	struct
	{
		const ANSICHAR* Ptr;
		uint32 Len;
		uint32 Hash;
	} Name;
	volatile int32 Enabled;
	InitArgs Args;
	uint64 RegisterCycle;
	volatile uint8 Lock;
};

inline uint32 FChannel::GetName(const ANSICHAR** OutName) const
{
	if (OutName != nullptr)
	{
		*OutName = Name.Ptr;
		return Name.Len;
	}
	return 0;
}


} // namespace Trace
} // namespace UE

#else

// Since we use this type in macros we need
// provide an empty definition when trace is
// not enabled.
namespace UE::Trace { class FChannel {}; }

#endif // TRACE_PRIVATE_MINIMAL_ENABLED

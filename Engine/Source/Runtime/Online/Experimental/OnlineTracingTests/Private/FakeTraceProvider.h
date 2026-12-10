// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/Invoke.h" // Algo/Count.h uses Invoke without including it.
#include "Algo/Count.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/TraceIds.h"
#include "Online/Trace/TraceProvider.h"
#include "Misc/AssertionMacros.h"
#include "Online/Trace/SpanName.h"
#include "Online/Trace/TraceScope.h"

#include <atomic>

namespace UE::Online::Trace::Test
{

/** Installs a provider for its lifetime, then restores the previous one, so a failed REQUIRE cannot leave it installed. */
class FScopedProviderInstall
{
public:
	explicit FScopedProviderInstall(ITraceProvider& InProvider)
		: Provider(InProvider)
		, PreviousProvider(SetTraceProvider(&InProvider))
	{
	}

	~FScopedProviderInstall()
	{
		ITraceProvider* const Removed = SetTraceProvider(PreviousProvider);
		checkf(Removed == &Provider, TEXT("A test's provider was replaced before the test restored the previous one."));
	}

	FScopedProviderInstall(const FScopedProviderInstall&) = delete;
	FScopedProviderInstall& operator=(const FScopedProviderInstall&) = delete;

private:
	ITraceProvider& Provider;
	ITraceProvider* PreviousProvider;
};

/**
 * A minimal provider for testing the provider seam: it enables only the scopes passed to EnableScope, logs every
 * span it is asked to start, logs each write a live span accepts and counts the writes that arrive after End(). It
 * installs itself for its lifetime and must still be installed when it goes; by then every span it recorded must
 * have ended, and no call may have named a span it never started (all checked). Its ids carry a per-instance number,
 * so nested fakes never hand out the same span id.
 */
class FFakeTraceProvider final : public ITraceProvider, public ISpanRecorder
{
public:
	struct FStartedSpan
	{
		/** A copy, since the scope itself may be gone by the time the test reads it. */
		FString ScopeName;
		FString Name;
		ESpanKind Kind = ESpanKind::Internal;
		FSpanContext Parent;
		FSpanContext Context;
		bool bEnded = false;
		int32 NumEndCalls = 0;
		/** One line per accepted write, such as "attr test.count=3", "event done" or "status Error code". */
		TArray<FString> Writes;
		/** Writes that reached the provider after the span ended. */
		int32 NumWritesAfterEnd = 0;
	};

	FFakeTraceProvider()
		: Instance(NextInstance.fetch_add(1, std::memory_order_relaxed))
		, PreviousProvider(SetTraceProvider(this))
	{
		checkf(Instance <= MaxInstance, TEXT("More than %u fake trace providers were made in one run, so their span ids could repeat."), MaxInstance);
	}

	virtual ~FFakeTraceProvider() override
	{
		ITraceProvider* const Removed = SetTraceProvider(PreviousProvider);
		checkf(Removed == this, TEXT("A fake trace provider was no longer installed when it went away."));
		const int32 NumLive = Algo::CountIf(Started, [](const FStartedSpan& Span) { return !Span.bEnded; });
		checkf(NumLive == 0, TEXT("A fake trace provider went away with %d spans still live."), NumLive);
		checkf(NumUnknownIdCalls == 0, TEXT("A fake trace provider received %d calls for spans it never started."), NumUnknownIdCalls);
	}

	/**
	 * Enables Scope, and any later scope with its name, ignoring case as the registry does. Keeping the name rather than
	 * the address means a scope made later where a destroyed one lived is not enabled by mistake.
	 */
	void EnableScope(const FTraceScope& Scope)
	{
		{
			UE::TUniqueLock Lock(Mutex);
			EnabledScopeNames.Add(FString(Scope.GetName()));
		}
		RefreshTraceScopes();
	}

	/**
	 * When false, started spans are not recorded: a new span id in the parent's trace, or a new trace for a root, with
	 * no recorder, logged with bEnded already set. A local or trusted parent's sampled flag is kept, as for a span
	 * dropped for capacity; a root or an untrusted parent's child is unsampled, as when the sampler chose not to.
	 */
	void SetRecordNewSpans(const bool bInRecord)
	{
		UE::TUniqueLock Lock(Mutex);
		bRecordNewSpans = bInRecord;
	}

	int32 GetNumStarted() const
	{
		UE::TUniqueLock Lock(Mutex);
		return Started.Num();
	}

	FStartedSpan GetStarted(const int32 Index) const
	{
		UE::TUniqueLock Lock(Mutex);
		return Started[Index];
	}

	ITraceProvider* GetPreviousProvider() const
	{
		return PreviousProvider;
	}

	/** Calls that named a span this provider never started. */
	int32 GetNumUnknownIdCalls() const
	{
		UE::TUniqueLock Lock(Mutex);
		return NumUnknownIdCalls;
	}

	/** A handle whose calls reach this provider for a span it never started, for checking how it counts them. */
	FSpanHandle MakeHandleToUnstartedSpan(const FSpanContext& Context, const FSpanRecordId Id)
	{
		return MakeSpanHandle(Context, *this, Id);
	}

	virtual bool ShouldEnableScope(const FTraceScope& Scope) const override
	{
		UE::TUniqueLock Lock(Mutex);
		return EnabledScopeNames.Contains(FString(Scope.GetName()));
	}

	virtual FSpanHandle StartSpan(const FSpanStartRequest& Request) override
	{
		UE::TUniqueLock Lock(Mutex);
		const int32 Index = Started.Num();
		// Under a 0xF0 marker, two bytes name this instance and the low five bytes hold the serial, so ids stay valid
		// and unique however many spans start, across nested fakes too.
		const uint64 Serial = static_cast<uint64>(Index) + 1;
		uint8 SpanBytes[FSpanId::NumBytes] = { 0xF0, static_cast<uint8>(Instance >> 8), static_cast<uint8>(Instance) };
		for (int32 Byte = 3; Byte < FSpanId::NumBytes; ++Byte)
		{
			SpanBytes[Byte] = static_cast<uint8>(Serial >> (8 * (FSpanId::NumBytes - 1 - Byte)));
		}
		uint8 TraceBytes[FTraceId::NumBytes] = { 0xF0 };
		for (int32 Byte = 1; Byte < FSpanId::NumBytes; ++Byte)
		{
			TraceBytes[FTraceId::NumBytes - FSpanId::NumBytes + Byte] = SpanBytes[Byte];
		}
		const bool bHasParent = Request.Parent.IsValid();
		const FTraceId TraceId = bHasParent ? Request.Parent.GetTraceId() : FTraceId(TraceBytes);
		// A local or trusted parent's sampled flag is kept, recorded or not; a root or an untrusted parent is decided here.
		const bool bSampled = bHasParent && !Request.Parent.IsFromUntrustedPeer() ? Request.Parent.IsSampled() : bRecordNewSpans;
		const FSpanContext Context(TraceId, FSpanId(SpanBytes), bSampled ? ETraceFlags::Sampled : ETraceFlags::None);

		FStartedSpan& Span = Started.AddDefaulted_GetRef();
		Span.ScopeName = FString(Request.Scope.GetName());
		Span.Name = ToName(Request.Name);
		Span.Kind = Request.Kind;
		Span.Parent = Request.Parent;
		Span.Context = Context;
		if (!bRecordNewSpans)
		{
			Span.bEnded = true;
			return MakeSpanHandle(Context);
		}
		return MakeSpanHandle(Context, *this, FSpanRecordId{ static_cast<uint32>(Index), Generation });
	}

	virtual bool IsRecording(const FSpanRecordId Id) const override
	{
		UE::TUniqueLock Lock(Mutex);
		const FStartedSpan* const Span = FindStarted(Id);
		return Span && !Span->bEnded;
	}

	virtual void SetStatus(const FSpanRecordId Id, const ESpanStatus Status, const FAnsiStringView ErrorCode) override
	{
		UE::TUniqueLock Lock(Mutex);
		if (FStartedSpan* const Span = FindLiveSpanOrCountLateWrite(Id))
		{
			const TCHAR* const StatusName = Status == ESpanStatus::Ok ? TEXT("Ok") : Status == ESpanStatus::Error ? TEXT("Error") : TEXT("Unset");
			Span->Writes.Add(ErrorCode.IsEmpty() ? FString::Printf(TEXT("status %s"), StatusName) : FString::Printf(TEXT("status %s %s"), StatusName, *FString(ErrorCode)));
		}
	}

	virtual void End(const FSpanRecordId Id) override
	{
		UE::TUniqueLock Lock(Mutex);
		if (FStartedSpan* const Span = FindStarted(Id))
		{
			++Span->NumEndCalls;
			Span->bEnded = true;
		}
	}

private:
	// Private, as ISpanRecorder requires, so only the write path reaches them.
	virtual void SetAttribute(const FSpanRecordId Id, const FSpanAttribute& Attribute) override
	{
		UE::TUniqueLock Lock(Mutex);
		if (FStartedSpan* const Span = FindLiveSpanOrCountLateWrite(Id))
		{
			Span->Writes.Add(FString::Printf(TEXT("attr %s=%s"), *FString(Attribute.GetKey().GetName()), *DescribeValue(Attribute.GetValue())));
		}
	}

	virtual void AddEvent(const FSpanRecordId Id, const FSpanName Name, const TConstArrayView<FSpanAttribute> Attributes) override
	{
		UE::TUniqueLock Lock(Mutex);
		if (FStartedSpan* const Span = FindLiveSpanOrCountLateWrite(Id))
		{
			FString Line = FString::Printf(TEXT("event %s"), *ToName(Name));
			for (const FSpanAttribute& Attribute : Attributes)
			{
				Line += FString::Printf(TEXT(" %s=%s"), *FString(Attribute.GetKey().GetName()), *DescribeValue(Attribute.GetValue()));
			}
			Span->Writes.Add(MoveTemp(Line));
		}
	}

	/** The span Id names, live or ended; null, counting the call, when this provider never started it. Call under Mutex. */
	FStartedSpan* FindStarted(const FSpanRecordId Id) const
	{
		if (!Started.IsValidIndex(static_cast<int32>(Id.Index)) || Id.Generation != Generation)
		{
			++NumUnknownIdCalls;
			return nullptr;
		}
		return const_cast<FStartedSpan*>(&Started[static_cast<int32>(Id.Index)]);
	}

	/** The live span Id names; null, counting the write against the span, when it has ended. Call under Mutex. */
	FStartedSpan* FindLiveSpanOrCountLateWrite(const FSpanRecordId Id)
	{
		FStartedSpan* const Span = FindStarted(Id);
		if (Span && Span->bEnded)
		{
			++Span->NumWritesAfterEnd;
			return nullptr;
		}
		return Span;
	}

	static FString ToName(const FSpanName Name)
	{
		return FString(Name.GetLiteral());
	}

	static FString DescribeValue(const FAttributeValue& Value)
	{
		struct FDescribe
		{
			FString operator()(const bool bValue) const
			{
				return bValue ? TEXT("true") : TEXT("false");
			}

			FString operator()(const int64 IntValue) const
			{
				return FString::Printf(TEXT("%lld"), IntValue);
			}

			/** Seventeen significant digits tell any two doubles apart. */
			FString operator()(const double DoubleValue) const
			{
				return FString::Printf(TEXT("%.17g"), DoubleValue);
			}

			FString operator()(const FUtf8StringView Text) const
			{
				return FString(Text);
			}

			FString operator()(const FStringView Text) const
			{
				return FString(Text);
			}
		};
		return Value.Visit(FDescribe());
	}

	static constexpr uint64 Generation = 1;
	static constexpr uint32 MaxInstance = 0xFFFF;
	static inline std::atomic<uint32> NextInstance = 1;

	const uint32 Instance;
	mutable UE::FMutex Mutex;
	/** FString keys compare ignoring case. */
	TSet<FString> EnabledScopeNames;
	TArray<FStartedSpan> Started;
	bool bRecordNewSpans = true;
	/** Calls that named a span this provider never started. */
	mutable int32 NumUnknownIdCalls = 0;
	ITraceProvider* PreviousProvider;
};

} // UE::Online::Trace::Test

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Online/Trace/AttributeKey.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/SpanName.h"
#include "Online/Trace/SpanRecorder.h"
#include "Online/Trace/TraceTypes.h"
#include "Templates/UnrealTemplate.h"

#include <initializer_list>

namespace UE::Online::Trace
{

class ITraceProvider;

namespace Private
{
	struct FSpanAccess;
}

/**
 * A copyable reference to a span, safe to use on any thread. It carries the span's context by value, so the
 * context is readable in every state, but attributes cannot be read back. Write through the UE_ONLINE_TRACE_*
 * macros. Any copy may call End(), any number of times, and ends the span for every holder. A handle to a recorded
 * span calls the recorder it was made with, even after End(), so that recorder must outlive every copy: a provider
 * and its recorder are never freed while a handle may still reach them (see ITraceProvider).
 */
class FSpanHandle
{
public:
	/** A Null handle: no context, and every call does nothing. */
	FSpanHandle() = default;

	/** True when the span carries a context, recorded or not. */
	bool IsValid() const
	{
		return Context.IsValid();
	}

	/** True while the span is recorded in this process and not yet ended. */
	bool IsRecording() const
	{
		return Recorder && Recorder->IsRecording(RecordId);
	}

	/** True when the span's trace is exported, as decided when it started. */
	bool IsSampled() const
	{
		return Context.IsSampled();
	}

	const FSpanContext& GetContext() const&
	{
		return Context;
	}

	/** A reference into a temporary handle would dangle once the statement ends, so it is refused. */
	void GetContext() const&& = delete;

	void End() const
	{
		if (Recorder)
		{
			Recorder->End(RecordId);
		}
	}

private:
	friend struct Private::FSpanAccess;
	/** Its protected MakeSpanHandle is the only way to give a handle a recorder. */
	friend class ITraceProvider;

	FSpanContext Context;
	/** Set when the provider recorded the span, and kept after it ends: the recorder ignores calls for an ended span. */
	ISpanRecorder* Recorder = nullptr;
	FSpanRecordId RecordId;
};

/**
 * Owns a span on one thread at a time and ends it when destroyed, so an abandoned span still ends. Move-only. Like a
 * handle it keeps its recorder after End(), and the recorder ignores the later calls.
 */
class FOwnedSpan
{
public:
	/** An empty span: Null, and every call does nothing. */
	FOwnedSpan() = default;

	FOwnedSpan(FOwnedSpan&& Other) noexcept
		: Handle(Other.Handle)
	{
		Other.Handle = FSpanHandle();
	}

	/** Ends the span this one held, then takes Other's. */
	FOwnedSpan& operator=(FOwnedSpan&& Other) noexcept
	{
		if (this != &Other)
		{
			Handle.End();
			Handle = Other.Handle;
			Other.Handle = FSpanHandle();
		}
		return *this;
	}

	FOwnedSpan(const FOwnedSpan&) = delete;
	FOwnedSpan& operator=(const FOwnedSpan&) = delete;

	~FOwnedSpan()
	{
		Handle.End();
	}

	/** A copyable handle to the same span, for continuations. */
	const FSpanHandle& GetHandle() const&
	{
		return Handle;
	}

	/** A temporary span ends with the statement that made it, so its handle is refused. */
	void GetHandle() const&& = delete;

	bool IsValid() const
	{
		return Handle.IsValid();
	}

	bool IsRecording() const
	{
		return Handle.IsRecording();
	}

	bool IsSampled() const
	{
		return Handle.IsSampled();
	}

	const FSpanContext& GetContext() const&
	{
		return Handle.GetContext();
	}

	/** A reference into a temporary span would dangle once the statement ends, so it is refused. */
	void GetContext() const&& = delete;

	/** Ends the span. Safe to call more than once, and from whichever thread owns the span now. */
	void End()
	{
		Handle.End();
	}

private:
	friend struct Private::FSpanAccess;

	explicit FOwnedSpan(const FSpanHandle& InHandle)
		: Handle(InHandle)
	{
	}

	FSpanHandle Handle;
};

namespace Private
{
	/**
	 * With ITraceProvider::MakeSpanHandle, the only way into a span's private parts, for the interface's inline code
	 * and the write macros, and the only caller of a recorder's SetAttribute and AddEvent.
	 */
	struct FSpanAccess
	{
		/** A handle that records nothing and carries Context: no context at all when Context is invalid. */
		static FSpanHandle MakeUnrecordedHandle(const FSpanContext& Context)
		{
			FSpanHandle Handle;
			Handle.Context = Context;
			return Handle;
		}

		static FOwnedSpan MakeOwnedSpan(const FSpanHandle& Handle)
		{
			return FOwnedSpan(Handle);
		}

		/** True when a provider records the span, ended or not. */
		static bool IsRecorded(const FSpanHandle& Span)
		{
			return Span.Recorder != nullptr;
		}

		/** Constrained rather than checked in the body, so a compiled-out write, which instantiates no body, still checks it. */
		template <EAttributeType Type, typename ValueType>
			requires CAttributeValueOf<ValueType, Type>
		static void SetAttribute(const FSpanHandle& Span, const TAttributeKey<Type>& Key, ValueType&& Value)
		{
			if (Span.Recorder)
			{
				Span.Recorder->SetAttribute(Span.RecordId, FSpanAttribute(Key, Forward<ValueType>(Value)));
			}
		}

		static void AddEvent(const FSpanHandle& Span, const FSpanName Name, const std::initializer_list<FSpanAttribute> Attributes)
		{
			if (Span.Recorder)
			{
				Span.Recorder->AddEvent(Span.RecordId, Name, MakeArrayView(Attributes));
			}
		}

		static void SetStatus(const FSpanHandle& Span, const ESpanStatus Status, const FAnsiStringView ErrorCode)
		{
			if (Span.Recorder)
			{
				Span.Recorder->SetStatus(Span.RecordId, Status, ErrorCode);
			}
		}
	};

	/** The handle of whichever span type a macro is given. Temporary owning spans are refused: they end at once. */
	inline const FSpanHandle& GetSpanHandle(const FSpanHandle& Span)
	{
		return Span;
	}

	inline FSpanHandle GetSpanHandle(const FSpanHandle&& Span)
	{
		return Span;
	}

	inline const FSpanHandle& GetSpanHandle(const FOwnedSpan& Span)
	{
		return Span.GetHandle();
	}

	void GetSpanHandle(const FOwnedSpan&& Span) = delete;
}

} // UE::Online::Trace

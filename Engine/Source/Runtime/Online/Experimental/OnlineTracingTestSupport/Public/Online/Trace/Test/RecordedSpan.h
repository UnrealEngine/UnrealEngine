// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/TVariant.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/TraceIds.h"
#include "Online/Trace/TraceTypes.h"

namespace UE::Online::Trace::Test
{

/** A recorded attribute value, of the type its key was declared with. */
using FRecordedValue = TVariant<bool, int64, double, FString>;

/** An attribute as the code wrote it, before any redaction. */
struct FRecordedAttribute
{
	/** The key's declared name. */
	FString Name;
	/** The key's declared privacy class; the recorder keeps the value whatever the class, Unclassified included. */
	EAttributeSensitivity Sensitivity = EAttributeSensitivity::Unclassified;
	FRecordedValue Value;
};

/** An event. Its attributes hold one entry per key name, as a span's do: a key passed twice is recorded once. */
struct FRecordedEvent
{
	FString Name;
	TArray<FRecordedAttribute> Attributes;

	/** The attribute with this exact name, or null. */
	ONLINETRACINGTESTSUPPORT_API const FRecordedAttribute* FindAttribute(FAnsiStringView AttributeName) const;
};

/** A span the recorder captured, with everything written to it until it ended. */
struct FRecordedSpan
{
	/** The name of the span's scope. */
	FString Scope;
	FString Name;
	ESpanKind Kind = ESpanKind::Internal;
	ESpanStatus Status = ESpanStatus::Unset;
	/** Set only while Status is Error. */
	FString ErrorCode;
	/** The span's own context, as its handle carries it. */
	FSpanContext Context;
	/** All zero for a root, a span started with no valid parent. */
	FSpanId ParentSpanId;
	/** True when the parent came from another process, trusted or not. */
	bool bRemoteParent = false;
	bool bEnded = false;
	/**
	 * One entry per key name, as keys are matched by name, in the order they were first written, with the last value.
	 * A write whose key has a stored entry's name but another type or sensitivity fails an ensure.
	 */
	TArray<FRecordedAttribute> Attributes;
	/** In the order they were added. */
	TArray<FRecordedEvent> Events;
	/** Writes refused because they needed a new key while the span's attribute capacity was full; each one counts. */
	int32 NumDroppedAttributes = 0;
	/** Events refused because the span's event capacity was full. */
	int32 NumDroppedEvents = 0;

	/** The attribute with this exact name, or null. */
	ONLINETRACINGTESTSUPPORT_API const FRecordedAttribute* FindAttribute(FAnsiStringView AttributeName) const;

	/** The first event with this exact name, or null: event names are printable ASCII literals, compared exactly. */
	ONLINETRACINGTESTSUPPORT_API const FRecordedEvent* FindEvent(FAnsiStringView EventName) const;
};

} // UE::Online::Trace::Test

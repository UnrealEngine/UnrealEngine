// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/Trace/Traceparent.h"

#include "Algo/AllOf.h"
#include "Misc/AssertionMacros.h"
#include "Misc/StringBuilder.h"
#include "String/BytesToHex.h"
#include "String/HexToBytes.h"

namespace UE::Online::Trace
{

namespace Private
{

constexpr TCHAR TraceparentSeparator = TEXT('-');
constexpr int32 VersionHexLength = 2;
constexpr int32 FlagsHexLength = 2;
constexpr int32 TraceIdHexLength = FTraceId::NumBytes * 2;
constexpr int32 SpanIdHexLength = FSpanId::NumBytes * 2;

constexpr int32 TraceIdOffset = VersionHexLength + 1;
constexpr int32 SpanIdOffset = TraceIdOffset + TraceIdHexLength + 1;
constexpr int32 FlagsOffset = SpanIdOffset + SpanIdHexLength + 1;
constexpr int32 Version00Length = FlagsOffset + FlagsHexLength;
static_assert(Version00Length == 55);

constexpr uint8 Version00 = 0x00;
constexpr uint8 ForbiddenVersion = 0xff;

// W3C writes every field in lowercase hex and tells receivers to ignore uppercase, so it is rejected, not normalized.
bool IsLowercaseHexDigit(const TCHAR Char)
{
	return (Char >= TEXT('0') && Char <= TEXT('9')) || (Char >= TEXT('a') && Char <= TEXT('f'));
}

bool IsLowercaseHex(const FStringView Field)
{
	return Algo::AllOf(Field, &IsLowercaseHexDigit);
}

uint8 HexToByte(const FStringView Field)
{
	uint8 Byte = 0;
	UE::String::HexToBytes(Field, &Byte);
	return Byte;
}

} // Private

void FormatTraceparent(const FSpanContext& Context, FStringBuilderBase& Out)
{
	if (!Context.IsValid())
	{
		return;
	}

	Out << TEXT("00-");
	UE::String::BytesToHexLower(Context.GetTraceId().GetBytes(), Out);
	Out << Private::TraceparentSeparator;
	UE::String::BytesToHexLower(Context.GetSpanId().GetBytes(), Out);
	Out << (Context.IsSampled() ? TEXT("-01") : TEXT("-00"));
}

FSpanContext ParseTraceparent(const FStringView Value, const EPeerTrust PeerTrust)
{
	using namespace Private;

	if (Value.Len() < Version00Length
		|| Value[TraceIdOffset - 1] != TraceparentSeparator
		|| Value[SpanIdOffset - 1] != TraceparentSeparator
		|| Value[FlagsOffset - 1] != TraceparentSeparator)
	{
		return FSpanContext();
	}

	const FStringView VersionField = Value.Left(VersionHexLength);
	const FStringView TraceIdField = Value.Mid(TraceIdOffset, TraceIdHexLength);
	const FStringView SpanIdField = Value.Mid(SpanIdOffset, SpanIdHexLength);
	const FStringView FlagsField = Value.Mid(FlagsOffset, FlagsHexLength);
	if (!IsLowercaseHex(VersionField) || !IsLowercaseHex(TraceIdField) || !IsLowercaseHex(SpanIdField) || !IsLowercaseHex(FlagsField))
	{
		return FSpanContext();
	}

	const uint8 Version = HexToByte(VersionField);
	if (Version == ForbiddenVersion)
	{
		return FSpanContext();
	}

	// Later versions may append fields after a dash; version 00 defines none.
	if (Value.Len() > Version00Length && (Version == Version00 || Value[Version00Length] != TraceparentSeparator))
	{
		return FSpanContext();
	}

	uint8 TraceIdBytes[FTraceId::NumBytes] = {};
	verify(UE::String::HexToBytes(TraceIdField, TraceIdBytes) == FTraceId::NumBytes);
	uint8 SpanIdBytes[FSpanId::NumBytes] = {};
	verify(UE::String::HexToBytes(SpanIdField, SpanIdBytes) == FSpanId::NumBytes);

	// The context drops every flag but the sampled bit, drops that too for an untrusted peer, and is invalid when either
	// id is all zero.
	const ESpanContextOrigin Origin = PeerTrust == EPeerTrust::Trusted ? ESpanContextOrigin::TrustedRemote : ESpanContextOrigin::UntrustedRemote;
	return FSpanContext(FTraceId(TraceIdBytes), FSpanId(SpanIdBytes), static_cast<ETraceFlags>(HexToByte(FlagsField)), Origin);
}

} // UE::Online::Trace

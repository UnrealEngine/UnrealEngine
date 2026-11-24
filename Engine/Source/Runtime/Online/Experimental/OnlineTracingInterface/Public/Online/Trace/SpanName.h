// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Online/Trace/TraceLiteral.h"
#include "UObject/NameTypes.h"

namespace UE::Online::Trace
{

/**
 * The name of a span or of an event: a plain string literal, or an FName from a small fixed set. Never build one
 * from per-player or per-request text.
 */
class FSpanName
{
public:
	template <int32 NameSize>
	UE_CONSTEVAL FSpanName(const ANSICHAR (&InLiteral)[NameSize])
		: Literal(InLiteral, NameSize - 1)
	{
		Private::CheckTraceLiteral(InLiteral, NameSize - 1);
	}

	/**
	 * InName should not be None: a None name fails an ensure, and the span or event is named "unnamed" instead.
	 * FNames compare ignoring case, and outside the editor their text keeps the casing they were first made with.
	 */
	explicit FSpanName(const FName InName)
		: Name(InName)
	{
		if (!ensureMsgf(!InName.IsNone(), TEXT("A span or event name was made from None; it is named \"unnamed\" instead.")))
		{
			Literal = ANSITEXTVIEW("unnamed");
		}
	}

	/** True when the name is a literal, false when it is an FName. */
	constexpr bool IsLiteral() const
	{
		return !Literal.IsEmpty();
	}

	/** The literal, or empty for an FName. */
	constexpr FAnsiStringView GetLiteral() const
	{
		return Literal;
	}

	/** The FName, or None for a literal. */
	FName GetFName() const
	{
		return Name;
	}

private:
	FAnsiStringView Literal;
	FName Name;
};

} // UE::Online::Trace

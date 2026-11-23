// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

namespace UE::LiveDebugView::Private
{

/** Longest name the lexer accepts; names become FNames, which fatally check at NAME_SIZE. Generated stat names must fit too. */
inline constexpr int32 MaxIdentifierLength = 256;

enum class ETokenType : uint8
{
	End,
	/** A bare name: a property, a let, a function to call, or true/false/null. */
	Identifier,
	/** $Name, without the '$'. */
	Variable,
	Number,
	String,
	Symbol
};

struct FToken
{
	ETokenType Type = ETokenType::End;
	FString Text;
	double Number = 0.0;
	int32 Position = 0;
};

/** Splits an expression into tokens, ending with an End token. Numbers may have one decimal point and an exponent (1.5e3). */
bool Tokenize(const FString& Source, TArray<FToken>& OutTokens, FString& OutError);

} // namespace UE::LiveDebugView::Private

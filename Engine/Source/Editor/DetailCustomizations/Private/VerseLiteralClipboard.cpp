// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/VerseLiteralClipboard.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Parse.h"

namespace VerseLiteralClipboard
{
	FString MakeVector3Literal(double Left, double Up, double Forward)
	{
		return FString::Printf(TEXT("vector3{Left:=%s, Up:=%s, Forward:=%s}"),
			*FString::SanitizeFloat(Left), *FString::SanitizeFloat(Up), *FString::SanitizeFloat(Forward));
	}

	FString MakeRotationLiteral(double Left, double Up, double Forward)
	{
		return FString::Printf(TEXT("MakeRotationFromEulerDegrees(%s, %s, %s)"),
			*FString::SanitizeFloat(Left), *FString::SanitizeFloat(Up), *FString::SanitizeFloat(Forward));
	}

	bool TryParseVector3(const FString& Text, double& OutLeft, double& OutUp, double& OutForward)
	{
		const FString Normalized = Text.Replace(TEXT(":="), TEXT("="));

		// FParse::Value's numeric overloads succeed even when the token isn't a number, so extract as
		// text and validate. Parse into locals so a malformed field leaves the caller's values untouched.
		FString LeftText, UpText, ForwardText;
		if (!FParse::Value(*Normalized, TEXT("Left="), LeftText)
			|| !FParse::Value(*Normalized, TEXT("Up="), UpText)
			|| !FParse::Value(*Normalized, TEXT("Forward="), ForwardText))
		{
			return false;
		}

		double ParsedLeft = 0.0, ParsedUp = 0.0, ParsedForward = 0.0;
		if (!LexTryParseString(ParsedLeft, *LeftText)
			|| !LexTryParseString(ParsedUp, *UpText)
			|| !LexTryParseString(ParsedForward, *ForwardText))
		{
			return false;
		}

		OutLeft = ParsedLeft;
		OutUp = ParsedUp;
		OutForward = ParsedForward;
		return true;
	}

	bool TryParseRotationDegrees(const FString& Text, double& OutLeft, double& OutUp, double& OutForward)
	{
		const int32 CallIndex = Text.Find(TEXT("MakeRotationFromEulerDegrees"), ESearchCase::CaseSensitive, ESearchDir::FromStart);
		if (CallIndex == INDEX_NONE)
		{
			return false;
		}

		const int32 OpenParen = Text.Find(TEXT("("), ESearchCase::CaseSensitive, ESearchDir::FromStart, CallIndex);
		const int32 CloseParen = (OpenParen != INDEX_NONE) ? Text.Find(TEXT(")"), ESearchCase::CaseSensitive, ESearchDir::FromStart, OpenParen) : INDEX_NONE;
		if (OpenParen == INDEX_NONE || CloseParen == INDEX_NONE || CloseParen <= OpenParen + 1)
		{
			return false;
		}

		const FString Inner = Text.Mid(OpenParen + 1, CloseParen - OpenParen - 1);
		TArray<FString> Args;
		// Keep empty tokens so a doubled or trailing comma is a wrong arg count rather than being compacted away.
		Inner.ParseIntoArray(Args, TEXT(","), /*InCullEmpty=*/false);
		if (Args.Num() != 3)
		{
			return false;
		}

		// MakeRotationFromEulerDegrees(LeftAxisAngle, UpAxisAngle, ForwardAxisAngle).
		// Parse into locals so a malformed argument leaves the caller's values untouched.
		double ParsedLeft = 0.0, ParsedUp = 0.0, ParsedForward = 0.0;
		if (!LexTryParseString(ParsedLeft, *Args[0].TrimStartAndEnd())
			|| !LexTryParseString(ParsedUp, *Args[1].TrimStartAndEnd())
			|| !LexTryParseString(ParsedForward, *Args[2].TrimStartAndEnd()))
		{
			return false;
		}

		OutLeft = ParsedLeft;
		OutUp = ParsedUp;
		OutForward = ParsedForward;
		return true;
	}

	bool ExtractTransformField(const FString& Text, const TCHAR* Marker, FString& OutInner)
	{
		const int32 MarkerIndex = Text.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromStart);
		if (MarkerIndex == INDEX_NONE)
		{
			return false;
		}

		const int32 OpenBrace = Text.Find(TEXT("{"), ESearchCase::CaseSensitive, ESearchDir::FromStart, MarkerIndex);
		if (OpenBrace == INDEX_NONE)
		{
			return false;
		}

		const int32 CloseBrace = Text.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, OpenBrace);
		if (CloseBrace == INDEX_NONE || CloseBrace <= OpenBrace)
		{
			return false;
		}

		OutInner = Text.Mid(OpenBrace, CloseBrace - OpenBrace + 1);
		return true;
	}

	FString ResolveTransformFieldText(const FString& Text, const TCHAR* Marker)
	{
		FString Block;
		return ExtractTransformField(Text, Marker, Block) ? Block : Text;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Char.h"
#include "Misc/Paths.h"

namespace UE::ModelContextProtocol
{
	/**
	 * Joins BasePath & Filename, ensuring the resulting path is indeed under BasePath.
	 * Useful to ensure models can't create files outside the intended BasePath using relative directory traversal e.g YourBasePath/../SomeOtherBase/MyFile.ext
	 */
	inline bool SafeConvertRelativePathToFull(const FString& BasePath, const FString& FileName, FString& OutFilePath)
	{
		OutFilePath = FPaths::ConvertRelativePathToFull(BasePath, FileName);
		if (!FPaths::IsUnderDirectory(OutFilePath, BasePath))
		{
			OutFilePath.Reset();
			return false;
		}
		return true;
	}

	/** A browser address can include whitespace and trailing slashes that its Origin header omits. */
	inline FString TrimOriginForConfiguration(const FString& InOrigin)
	{
		FString TrimmedOrigin = InOrigin.TrimStartAndEnd();
		while (TrimmedOrigin.EndsWith(TEXT("/")))
		{
			TrimmedOrigin.LeftChopInline(1);
		}
		return TrimmedOrigin;
	}

	/** The shared parser prevents the settings validator and server matcher from accepting different Origin forms. */
	inline bool TryParseBareOrigin(const FString& InOrigin, FString& OutHost, FString& OutNormalizedOrigin)
	{
		OutHost.Reset();
		OutNormalizedOrigin.Reset();

		// An Origin is always printable ASCII, so refusing everything else keeps CR, LF, TAB and NUL out of a string this server echoes back verbatim in a response header.
		for (const TCHAR Character : InOrigin)
		{
			if (Character < TEXT('!') || Character > TEXT('~'))
			{
				return false;
			}
		}

		if (InOrigin.Contains(TEXT("@")))
		{
			return false;
		}

		FString Scheme;
		FString Authority;
		if (!InOrigin.Split(TEXT("://"), &Scheme, &Authority) || Scheme.IsEmpty() || Authority.IsEmpty())
		{
			return false;
		}

		// ALPHA *( ALPHA / DIGIT / "+" / "-" / "." ) per RFC 3986. Splitting on the first "://" otherwise lets anything at all sit in the scheme position and still yield a loopback host.
		if (!FChar::IsAlpha(Scheme[0]))
		{
			return false;
		}

		for (int32 Index = 1; Index < Scheme.Len(); ++Index)
		{
			const TCHAR Character = Scheme[Index];
			if (!FChar::IsAlnum(Character) && Character != TEXT('+') && Character != TEXT('-') && Character != TEXT('.'))
			{
				return false;
			}
		}

		if (Authority.Contains(TEXT("/")) || Authority.Contains(TEXT("\\")) || Authority.Contains(TEXT("?")) || Authority.Contains(TEXT("#")))
		{
			return false;
		}

		FString PortSuffix;
		if (Authority.StartsWith(TEXT("[")))
		{
			int32 CloseBracket;
			if (!Authority.FindChar(TEXT(']'), CloseBracket))
			{
				return false;
			}

			OutHost = Authority.Left(CloseBracket + 1);
			PortSuffix = Authority.RightChop(CloseBracket + 1);
		}
		else
		{
			int32 Colon;
			if (Authority.FindChar(TEXT(':'), Colon))
			{
				OutHost = Authority.Left(Colon);
				PortSuffix = Authority.RightChop(Colon);
			}
			else
			{
				OutHost = Authority;
			}
		}

		if (OutHost.IsEmpty())
		{
			return false;
		}

		uint32 Port = 0;
		const bool bHasPort = !PortSuffix.IsEmpty();
		if (bHasPort)
		{
			if (PortSuffix[0] != TEXT(':') || PortSuffix.Len() == 1)
			{
				return false;
			}

			for (int32 Index = 1; Index < PortSuffix.Len(); ++Index)
			{
				if (!FChar::IsDigit(PortSuffix[Index]))
				{
					return false;
				}

				const uint32 Digit = static_cast<uint32>(PortSuffix[Index] - TEXT('0'));
				if (Port > (65535u - Digit) / 10u)
				{
					return false;
				}
				Port = Port * 10u + Digit;
			}
		}

		const FString NormalizedScheme = Scheme.ToLower();
		OutHost.ToLowerInline();
		OutNormalizedOrigin = FString::Printf(TEXT("%s://%s"), *NormalizedScheme, *OutHost);
		const bool bHasDefaultPort = bHasPort && ((NormalizedScheme == TEXT("http") && Port == 80u) || (NormalizedScheme == TEXT("https") && Port == 443u));
		if (bHasPort && !bHasDefaultPort)
		{
			OutNormalizedOrigin += FString::Printf(TEXT(":%u"), Port);
		}

		return true;
	}
}

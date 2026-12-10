// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "HAL/PlatformProcess.h"
#include "HAL/UnrealMemory.h"
#include "Hash/ShaderHash.h"
#include "Math/RandomStream.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "RHIShaderPlatform.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "TestHarness.h"

namespace UE::ShaderSourceTests
{
	// Character-at-a-time statement of the expected output: comments removed, every CRLF, CR or LF emitted as one LF,
	// including those inside block comments.
	static void ReferenceStrip(const FString& Source, TArray<ANSICHAR>& OutStripped)
	{
		const TCHAR* Current = *Source;
		const TCHAR* const End = Current + Source.Len();

		const auto ConsumeNewline = [&Current, &OutStripped]()
		{
			Current += (Current[0] == TEXT('\r') && Current[1] == TEXT('\n')) ? 2 : 1;
			OutStripped.Add('\n');
		};

		while (Current < End)
		{
			if (Current[0] == TEXT('\r') || Current[0] == TEXT('\n'))
			{
				ConsumeNewline();
			}
			else if (Current[0] == TEXT('/') && Current[1] == TEXT('/'))
			{
				while (Current < End && Current[0] != TEXT('\r') && Current[0] != TEXT('\n'))
				{
					++Current;
				}
			}
			else if (Current[0] == TEXT('/') && Current[1] == TEXT('*'))
			{
				Current += 2;
				while (Current < End)
				{
					if (Current[0] == TEXT('*') && Current[1] == TEXT('/'))
					{
						Current += 2;
						break;
					}
					else if (Current[0] == TEXT('\r') || Current[0] == TEXT('\n'))
					{
						ConsumeNewline();
					}
					else
					{
						++Current;
					}
				}
			}
			else
			{
				OutStripped.Add((ANSICHAR)*Current++);
			}
		}
	}

	static FString ToPrintable(const TArray<ANSICHAR>& Characters, int32 Count)
	{
		return FString::ConstructFromPtrSize(Characters.GetData(), FMath::Min(Count, Characters.Num())).ReplaceCharWithEscapedChar();
	}

	// Rewrites the LF line endings of Source, cycling through LineEndings line by line
	static FString WithLineEndings(const FString& Source, TConstArrayView<const TCHAR*> LineEndings)
	{
		FString Result;
		Result.Reserve(Source.Len() * 2);
		int32 LineIndex = 0;
		for (const TCHAR Char : Source)
		{
			if (Char == TEXT('\n'))
			{
				Result += LineEndings[LineIndex++ % LineEndings.Num()];
			}
			else
			{
				Result += Char;
			}
		}
		return Result;
	}

	// Strips Source with and without SIMD padding and compares against ExplicitExpected, or ReferenceStrip when that is null
	static void CheckSource(const FString& Source, const ANSICHAR* ExplicitExpected, int32& NumFailures)
	{
		TArray<ANSICHAR> Expected;
		if (ExplicitExpected)
		{
			Expected.Append(ExplicitExpected, FCStringAnsi::Strlen(ExplicitExpected));
		}
		else
		{
			ReferenceStrip(Source, Expected);
		}

		TArray<ANSICHAR> Stripped;
		for (const EConvertAndStripFlags Flags : { EConvertAndStripFlags::None, EConvertAndStripFlags::NoSimdPadding })
		{
			const int32 NumTerminators = Flags == EConvertAndStripFlags::NoSimdPadding ? 1 : 16;
			ShaderConvertAndStripComments(Source, Stripped, Flags);

			bool bMatches = Stripped.Num() == Expected.Num() + NumTerminators
				&& FMemory::Memcmp(Stripped.GetData(), Expected.GetData(), Expected.Num()) == 0;
			for (int32 Index = Expected.Num(); bMatches && Index < Stripped.Num(); ++Index)
			{
				bMatches = Stripped[Index] == 0;
			}

			// Random inputs can fail in bulk, so only the first few are reported
			if (!bMatches && ++NumFailures <= 10)
			{
				FAIL_CHECK(FString::Printf(TEXT("Source \"%s\" (%d terminators): expected \"%s\", got \"%s\""),
					*Source.ReplaceCharWithEscapedChar(), NumTerminators,
					*ToPrintable(Expected, Expected.Num()), *ToPrintable(Stripped, Stripped.Num() - NumTerminators)));
			}
		}
	}
}

TEST_CASE("Shaders::RenderCore::ConvertAndStripComments", "[RenderCore]")
{
	using namespace UE::ShaderSourceTests;

	int32 NumFailures = 0;

	SECTION("Line endings and comments at every alignment")
	{
		struct FCase
		{
			const TCHAR* Source;
			const ANSICHAR* Expected;
		};

		// A null Expected is checked against ReferenceStrip only
		const FCase Cases[] =
		{
			{ TEXT("a\r\nb"), "a\nb" },
			{ TEXT("a\rb"), "a\nb" },
			{ TEXT("a\nb"), "a\nb" },
			{ TEXT("a\n\rb"), "a\n\nb" },
			{ TEXT("a\r\r\nb"), "a\n\nb" },
			{ TEXT("a\r\n\r\nb"), "a\n\nb" },
			{ TEXT("a // c\r\nb"), "a \nb" },
			{ TEXT("a // c\rb"), "a \nb" },
			{ TEXT("a // c\nb"), "a \nb" },
			{ TEXT("a /* c\r\nd\re\nf */ b"), "a \n\n\n b" },
			{ TEXT("a /*\r*/ b"), "a \n b" },
			{ TEXT("a /*\r\n*/ b"), "a \n b" },
			{ TEXT("a /**/ b"), "a  b" },
			{ TEXT("a /*/ c */ b"), "a  b" },
			{ TEXT("a / b * c"), "a / b * c" },
			{ TEXT("a // c"), nullptr },
			{ TEXT("a /* c\r\nd"), nullptr },
			{ TEXT("\r"), nullptr },
			{ TEXT("/"), nullptr },
			{ TEXT(""), "" },
		};

		// The vectorized path reads 16 characters and consumes 15 at a time and leaves the last 16 to the scalar path, so
		// each case is shifted through every alignment, with and without enough trailing text to stay vectorized.
		const FString Suffix = TEXT("\r\nfloat4 Value = float4(0, 0, 0, 0);\r\n// trailing comment\r\nreturn Value;\r\n");
		for (const FCase& Case : Cases)
		{
			CheckSource(Case.Source, Case.Expected, NumFailures);
			for (int32 PrefixLen = 0; PrefixLen < 34; ++PrefixLen)
			{
				const FString Prefix = FString::ChrN(PrefixLen, TEXT('x'));
				CheckSource(Prefix + Case.Source, nullptr, NumFailures);
				CheckSource(Prefix + Case.Source + Suffix, nullptr, NumFailures);
			}
		}
	}

	SECTION("Line ending conventions strip to the same text")
	{
		// Authored with LF line endings; each is long enough to reach the vectorized path
		const TCHAR* const Sources[] =
		{
			TEXT("float A;\nfloat B;\n\n\nfloat C = A / B;\nfloat4 LongerLineOfCodeToCrossABlock = float4(A, B, C, 1.0f);\n"),
			TEXT("// leading comment\nfloat A; // trailing comment\n\n/* block\n\ncomment */ float B;\n#define X(a) \\\n\t(a + 1)\n/* unterminated\n\n"),
			TEXT("\n\n#include \"/Engine/Public/Platform.ush\"\n/**/float A;/* a */\n//\n//\n\nfloat B; // no line ending at the end of the file"),
		};

		const TArray<const TCHAR*> Variants[] =
		{
			{ TEXT("\r\n") },
			{ TEXT("\r") },
			{ TEXT("\n"), TEXT("\r\n") },
		};

		TArray<ANSICHAR> StrippedLf;
		for (const TCHAR* Source : Sources)
		{
			for (int32 Padding = 0; Padding <= 16; ++Padding)
			{
				const FString LfSource = FString::ChrN(Padding, TEXT(' ')) + Source;
				CheckSource(LfSource, nullptr, NumFailures);

				ShaderConvertAndStripComments(LfSource, StrippedLf);
				for (const TArray<const TCHAR*>& Variant : Variants)
				{
					CheckSource(WithLineEndings(LfSource, Variant), StrippedLf.GetData(), NumFailures);
				}
			}
		}
	}

	SECTION("Only code and line breaks reach the stripped text")
	{
		const auto Strip = [](const TCHAR* Source)
		{
			TArray<ANSICHAR> Stripped;
			ShaderConvertAndStripComments(Source, Stripped);
			return Stripped;
		};

		CHECK(Strip(TEXT("float A; // one\n/* two\nthree */ float B;\n")) == Strip(TEXT("float A; // 1\n/*\n*/ float B;\n")));
		// Line breaks inside comments are kept so the line numbers of the code that follows do not move
		CHECK(Strip(TEXT("float A; /* one */ float B;\n")) != Strip(TEXT("float A; /* one\n */ float B;\n")));
		CHECK(Strip(TEXT("float A; // one\n")) != Strip(TEXT("float B; // one\n")));
	}

	SECTION("Random sources match the reference")
	{
		FRandomStream Random(0x5eed);
		const FStringView Alphabet = TEXTVIEW("/*\r\nab //**\r\n\r\n      ");
		FString Source;
		for (int32 Iteration = 0; Iteration < 20000; ++Iteration)
		{
			Source.Reset();
			const int32 Length = Random.RandRange(0, 200);
			for (int32 Index = 0; Index < Length; ++Index)
			{
				Source.AppendChar(Alphabet[Random.RandRange(0, Alphabet.Len() - 1)]);
			}
			CheckSource(Source, nullptr, NumFailures);
		}
	}

	CHECK(NumFailures == 0);
}

#if WITH_EDITORONLY_DATA

TEST_CASE("Shaders::RenderCore::FileHashCoversStrippedSource", "[RenderCore]")
{
	// Nothing maps the engine shader directory in a test program unless another test got here first
	if (!AllShaderSourceDirectoryMappings().Contains(TEXT("/Engine")))
	{
		AddShaderSourceDirectoryMapping(TEXT("/Engine"), FPlatformProcess::ShaderDir());
	}

	// A file with no includes, so its hash covers this one file only
	const TCHAR* const VirtualFilePath = TEXT("/Engine/Public/OverloadMacros.ush");

	FShaderSharedAnsiStringPtr StrippedSource;
	const bool bLoaded = LoadShaderSourceFile(VirtualFilePath, EShaderPlatform::SP_InvalidPlatform, nullptr, nullptr, nullptr, &StrippedSource);
	REQUIRE(bLoaded);
	REQUIRE(StrippedSource.IsValid());

	FShaderHashBuilder HashBuilder;
	HashBuilder.Update(StrippedSource->GetData(), StrippedSource->Num() * sizeof(ANSICHAR));
	const FShaderHash StrippedSourceHash = HashBuilder.Finalize();

	CHECK(GetShaderFileHashPlatformInvariant(VirtualFilePath) == StrippedSourceHash);
}

#endif // WITH_EDITORONLY_DATA

#endif // WITH_LOW_LEVEL_TESTS

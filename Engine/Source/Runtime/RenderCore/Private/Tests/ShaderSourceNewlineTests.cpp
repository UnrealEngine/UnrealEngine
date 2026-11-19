// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Hash/ShaderHash.h"
#include "Misc/AutomationTest.h"
#include "RHIShaderPlatform.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"

namespace UE::ShaderSourceTests::Private
{

TArray<ANSICHAR> StripComments(const FString& Source)
{
	TArray<ANSICHAR> Stripped;
	ShaderConvertAndStripComments(Source, Stripped);
	return Stripped;
}

/** Rewrites the LF line endings of Source, cycling through LineEndings line by line. */
FString WithLineEndings(const FString& Source, TConstArrayView<const TCHAR*> LineEndings)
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

} // namespace UE::ShaderSourceTests::Private

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderSourceStripLineEndingsTest, "System.RenderCore.ShaderSource.StripIgnoresLineEndings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter)

bool FShaderSourceStripLineEndingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ShaderSourceTests::Private;

	// Authored with LF line endings; each is long enough to reach the SIMD path of the comment stripper
	const TCHAR* const Sources[] =
	{
		TEXT("float A;\nfloat B;\n\n\nfloat C = A / B;\nfloat4 LongerLineOfCodeToCrossABlock = float4(A, B, C, 1.0f);\n"),
		TEXT("// leading comment\nfloat A; // trailing comment\n\n/* block\n\ncomment */ float B;\n#define X(a) \\\n\t(a + 1)\n/* unterminated\n\n"),
		TEXT("\n\n#include \"/Engine/Public/Platform.ush\"\n/**/float A;/* a */\n//\n//\n\nfloat B; // no line ending at the end of the file"),
	};

	struct FLineEndings
	{
		const TCHAR* Name;
		TArray<const TCHAR*> Cycle;
	};
	const FLineEndings Variants[] =
	{
		{ TEXT("CRLF"), { TEXT("\r\n") } },
		{ TEXT("CR"), { TEXT("\r") } },
		{ TEXT("LFCR"), { TEXT("\n\r") } },
		{ TEXT("mixed LF and CRLF"), { TEXT("\n"), TEXT("\r\n") } },
	};

	// The stripper reads 16 characters at a time, so shift each source through every position within a block
	const int32 MaxPadding = 16;

	int32 NumMismatches = 0;
	for (const TCHAR* Source : Sources)
	{
		for (int32 Padding = 0; Padding <= MaxPadding; ++Padding)
		{
			const FString LfSource = FString::ChrN(Padding, TEXT(' ')) + Source;
			const TArray<ANSICHAR> Expected = StripComments(LfSource);
			if (Expected.Contains('\r'))
			{
				AddError(FString::Printf(TEXT("Stripped source contains a carriage return (padding %d)"), Padding));
				++NumMismatches;
			}

			for (const FLineEndings& Variant : Variants)
			{
				if (StripComments(WithLineEndings(LfSource, Variant.Cycle)) != Expected)
				{
					AddError(FString::Printf(TEXT("Stripped source differs between LF and %s line endings (padding %d): %s"),
						Variant.Name, Padding, *LfSource.ReplaceCharWithEscapedChar()));
					++NumMismatches;
				}
			}
		}
	}
	TestEqual(TEXT("Line ending variants that strip differently from LF"), NumMismatches, 0);

	TestTrue(TEXT("Sources that differ only in comment text strip to the same text"),
		StripComments(TEXT("float A; // one\n/* two\nthree */ float B;\n")) == StripComments(TEXT("float A; // 1\n/*\n*/ float B;\n")));
	// Line breaks inside comments are kept so the line numbers of the code that follows do not move
	TestTrue(TEXT("A line break added inside a comment changes the stripped text"),
		StripComments(TEXT("float A; /* one */ float B;\n")) != StripComments(TEXT("float A; /* one\n */ float B;\n")));
	TestTrue(TEXT("Sources that differ in code strip to different text"),
		StripComments(TEXT("float A; // one\n")) != StripComments(TEXT("float B; // one\n")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShaderFileHashStrippedSourceTest, "System.RenderCore.ShaderSource.FileHashCoversStrippedSource",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter)

bool FShaderFileHashStrippedSourceTest::RunTest(const FString& Parameters)
{
	// A file with no includes, so its hash covers this one file only, and that the editor never rewrites
	const TCHAR* const VirtualFilePath = TEXT("/Engine/Public/OverloadMacros.ush");

	FShaderSharedAnsiStringPtr StrippedSource;
	const bool bLoaded = LoadShaderSourceFile(VirtualFilePath, EShaderPlatform::SP_InvalidPlatform, nullptr, nullptr, nullptr, &StrippedSource);
	if (!TestTrue(TEXT("Shader source file loads"), bLoaded && StrippedSource.IsValid()))
	{
		return true;
	}

	FShaderHashBuilder HashBuilder;
	HashBuilder.Update(StrippedSource->GetData(), StrippedSource->Num() * sizeof(ANSICHAR));
	const FShaderHash StrippedSourceHash = HashBuilder.Finalize();

	TestTrue(TEXT("Shader file hash is the hash of the comment-stripped source"),
		GetShaderFileHashPlatformInvariant(VirtualFilePath) == StrippedSourceHash);
	return true;
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

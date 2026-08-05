// Copyright Epic Games, Inc. All Rights Reserved.

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include "CoreMinimal.h"
#include "CompilerTestsCommon.h"
#include "TestHarness.h"
#include "Misc/FileHelper.h"
#include "Runtime/Solaris/uLangUE/Public/ULangUEUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Text/StringUtils.h"
#include "uLang/Semantics/AstMatcher.h"

#include "Misc/CoreMiscDefines.h"
// UE_DISABLE_OPTIMIZATION

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

const char* const SimpleFileContentCrlf = "# C\r\n# A\r\n\r\nBase\r\n";
const char* const SimpleFileContentlf = "# C\n# A\n\nBase\n";

TEST_CASE_METHOD(CMatcherBaseTest, "BaseIndexRangeToTextRange", "")
{
	using namespace uLang;
	SECTION("Simple just one pos CRLF")
	{
		CHECK(IndexRangeToTextRange(SIdxRange{3,3}, SimpleFileContentCrlf) == STextRange{0,3,0,3});
		CHECK(IndexRangeToTextRange(SIdxRange{4,4}, SimpleFileContentCrlf) == STextRange{0,4,0,4});
		CHECK(IndexRangeToTextRange(SIdxRange{5,5}, SimpleFileContentCrlf) == STextRange{1,0,1,0});
		CHECK(IndexRangeToTextRange(SIdxRange{6,6}, SimpleFileContentCrlf) == STextRange{1,1,1,1});
		CHECK(IndexRangeToTextRange(SIdxRange{7,7}, SimpleFileContentCrlf) == STextRange{1,2,1,2});
	
		CHECK(IndexRangeToTextRange(SIdxRange{10,10}, SimpleFileContentCrlf) == STextRange{2,0,2,0});
		CHECK(IndexRangeToTextRange(SIdxRange{12,12}, SimpleFileContentCrlf) == STextRange{3,0,3,0});
	}
	SECTION("Simple just one pos LF")
	{
		CHECK(IndexRangeToTextRange(SIdxRange{2,2}, SimpleFileContentlf) == STextRange{0,2,0,2});
		CHECK(IndexRangeToTextRange(SIdxRange{3,3}, SimpleFileContentlf) == STextRange{0,3,0,3});
		CHECK(IndexRangeToTextRange(SIdxRange{4,4}, SimpleFileContentlf) == STextRange{1,0,1,0});
		CHECK(IndexRangeToTextRange(SIdxRange{5,5}, SimpleFileContentlf) == STextRange{1,1,1,1});
		CHECK(IndexRangeToTextRange(SIdxRange{6,6}, SimpleFileContentlf) == STextRange{1,2,1,2});

		CHECK(IndexRangeToTextRange(SIdxRange{8,8}, SimpleFileContentlf) == STextRange{2,0,2,0});
		CHECK(IndexRangeToTextRange(SIdxRange{9,9}, SimpleFileContentlf) == STextRange{3,0,3,0});
	}
}

TEST_CASE_METHOD(CMatcherBaseTest, "BaseTextRangeToIndexRangeTest", "")
{
	using namespace uLang;
	SECTION("Simple just one pos CRLF")
	{
		CHECK(TextRangeToIndexRange({0,3,0,3}, SimpleFileContentCrlf) == SIdxRange{3,3});
		CHECK(TextRangeToIndexRange({0,4,0,4}, SimpleFileContentCrlf) == SIdxRange{4,4});
		CHECK(TextRangeToIndexRange({1,0,1,0}, SimpleFileContentCrlf) == SIdxRange{5,5});
		CHECK(TextRangeToIndexRange({1,1,1,1}, SimpleFileContentCrlf) == SIdxRange{6,6});
		CHECK(TextRangeToIndexRange({1,2,1,2}, SimpleFileContentCrlf) == SIdxRange{7,7});

		CHECK(TextRangeToIndexRange({2,0,2,0}, SimpleFileContentCrlf) == SIdxRange{10,10});
		CHECK(TextRangeToIndexRange({3,0,3,0}, SimpleFileContentCrlf) == SIdxRange{12,12});
	}
	SECTION("Simple just one pos LF")
	{
		CHECK(TextRangeToIndexRange({0,2,0,2}, SimpleFileContentlf) == SIdxRange{2,2});
		CHECK(TextRangeToIndexRange({0,3,0,3}, SimpleFileContentlf) == SIdxRange{3,3});
		CHECK(TextRangeToIndexRange({1,0,1,0}, SimpleFileContentlf) == SIdxRange{4,4});
		CHECK(TextRangeToIndexRange({1,1,1,1}, SimpleFileContentlf) == SIdxRange{5,5});
		CHECK(TextRangeToIndexRange({1,2,1,2}, SimpleFileContentlf) == SIdxRange{6,6});

		CHECK(TextRangeToIndexRange({2,0,2,0}, SimpleFileContentlf) == SIdxRange{8,8});
		CHECK(TextRangeToIndexRange({3,0,3,0}, SimpleFileContentlf) == SIdxRange{9,9});
	}
}


TEST_CASE_METHOD(CMatcherBaseTest, "TextRangeToIndexRangeTwoWayTest", "")
{
	using namespace uLang;
	const uLang::CUTF8String LocusTestsVerseScript = GetResourcePath("testVerseFiles", "rangeConversion.verse");


	FString FileContent;
	FFileHelper::LoadFileToString(FileContent, *FULangConversionUtils::ULangStrToFString(LocusTestsVerseScript));
	auto FullFileContent = FULangConversionUtils::FStringToULangStr(FileContent);
	
	auto Test2Conversion = [&FullFileContent] (const Verse::SLocus& Locus)
		{
			SIdxRange OneWay = TextRangeToIndexRange(Locus, FullFileContent);
			
			STextRange BackWay = IndexRangeToTextRange(OneWay, FullFileContent); 
			CHECK(Locus ==  BackWay);
		};
	
	const uLang::STextPosition Start{0, 0};
	const uLang::STextPosition End{7, 0};
	
	// Test2Conversion({{20, 0}, {20, 0}});
	// Test2Conversion({{21, 0}, {21, 0}});
	Test2Conversion({End, End});
	Test2Conversion({Start, Start});
	Test2Conversion({Start, End});
	//
	// Verse::SLocus CurLocus1{ {0, 1}, End};
	// Test2Conversion(CurLocus1);


	SECTION("Go through pos.")
	{
		const uLang::TArray<int> RowSizes({49, 0, 0, 30, 0, 25, 41, 0});
	
		auto row = GENERATE_COPY (range<uint32>(0, RowSizes.Num()));
	
		DYNAMIC_SECTION("Testing for row " << row)
		{
			auto CurRowSize = RowSizes[row] + 1;
			auto col = GENERATE_COPY (range<uint32>(0, CurRowSize));
		
			DYNAMIC_SECTION(" ... with col " << col)
			{
				uint32_t IndexPos = TextPositionToIndexPosition({row, col}, FullFileContent);
				STextRange ReconvTextPosition = IndexRangeToTextRange({IndexPos, IndexPos}, FullFileContent);
				CHECK(ReconvTextPosition == STextRange{{row, col}, {row, col}});
				SECTION("With Start")
				{
					Verse::SLocus CurLocus{Start, {row, col}};
					Test2Conversion(CurLocus);
				}
				SECTION("With End")
				{
					Verse::SLocus CurLocus{{row, col}, End};
					Test2Conversion(CurLocus);
				}
			}
		
		}
	}
	
}
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Elements/Framework/TypedElementColumnUtils.h"

#include "Elements/Framework/TypedElementColumnUtilsTestColumns.h"
#include "Tests/TestHarnessAdapter.h"

TEST_CASE_NAMED(FColumnUtilsGetColumnDescriptionTests,
	"Editor::DataStorage::Column description (ColumnUtils::GetColumnDescription)", "[ApplicationContextMask][EngineFilter]")
{
	using namespace UE::Editor::DataStorage::ColumnUtils;

	SECTION("A null column has no description")
	{
		CHECK_MESSAGE(TEXT("A null column produced a description."),
			GetColumnDescription(nullptr, EDescriptionLineBreaks::Collapse).IsEmpty());
		CHECK_MESSAGE(TEXT("A null column produced a description."),
			GetColumnDescription(nullptr, EDescriptionLineBreaks::Preserve).IsEmpty());
	}

	SECTION("A column without a comment has no description")
	{
		const UScriptStruct* Column = FTestColumnUtilsUndocumented::StaticStruct();
		CHECK_MESSAGE(TEXT("An undocumented column produced a description."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Collapse).IsEmpty());
		CHECK_MESSAGE(TEXT("An undocumented column produced a description."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Preserve).IsEmpty());
	}

#if WITH_METADATA
	SECTION("A single line description is returned unchanged")
	{
		const UScriptStruct* Column = FTestColumnUtilsSingleLine::StaticStruct();
		CHECK_MESSAGE(TEXT("Collapsing altered a description that was already one line."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Collapse).ToString() == TEXT("Fits on a single line."));
		CHECK_MESSAGE(TEXT("Preserving altered a description that was already one line."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Preserve).ToString() == TEXT("Fits on a single line."));
	}

	SECTION("Collapsing joins wrapped lines with a space")
	{
		const UScriptStruct* Column = FTestColumnUtilsWrapped::StaticStruct();
		CHECK_MESSAGE(TEXT("Wrapped lines were not joined into a single line."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Collapse).ToString() ==
				TEXT("Wrapped to the column limit of the file it was written in."));
	}

	SECTION("Preserving keeps the line breaks the comment was written with")
	{
		const UScriptStruct* Column = FTestColumnUtilsWrapped::StaticStruct();
		CHECK_MESSAGE(TEXT("The line break the comment was written with was not kept."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Preserve).ToString() ==
				TEXT("Wrapped to the column limit of\nthe file it was written in."));
	}

	SECTION("A blank line separates paragraphs either way")
	{
		const UScriptStruct* Column = FTestColumnUtilsParagraphs::StaticStruct();
		CHECK_MESSAGE(TEXT("Collapsing dropped the paragraph break."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Collapse).ToString() ==
				TEXT("The first paragraph.\n\nThe second paragraph."));
		CHECK_MESSAGE(TEXT("Preserving dropped the paragraph break."),
			GetColumnDescription(Column, EDescriptionLineBreaks::Preserve).ToString() ==
				TEXT("The first paragraph.\n\nThe second paragraph."));
	}
#endif // #if WITH_METADATA
}

#endif // #if WITH_TESTS

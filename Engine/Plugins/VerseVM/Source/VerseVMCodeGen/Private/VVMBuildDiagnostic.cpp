// Copyright Epic Games, Inc. All Rights Reserved.
// #if WITH_VERSE_COMPILER

#include "VVMBuildDiagnostic.h"
#include "ULangUEUtils.h"
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/Semantics/Expression.h"

namespace Verse
{
FString FDiagnosticInfo::ToString() const
{
	const TCHAR* SeverityTxt;
	PRAGMA_DISABLE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS;
	switch (Severity)
	{
		case ELogVerbosity::Warning:
			SeverityTxt = TEXT("warning");
			break;
		case ELogVerbosity::Error:
			SeverityTxt = TEXT("error");
			break;
		case ELogVerbosity::Display:
			SeverityTxt = TEXT("info");
			break;

		default:
			SeverityTxt = TEXT("unknown");
			ULANG_UNREACHABLE();
	};
	PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS;

	return FString::Printf(TEXT("Script %s %d: %s"),
		SeverityTxt,
		ReferenceCode,
		*Message);
}

FDiagnosticLocus FDiagnosticLocus::Make(const uLang::CAstNode* AstNode)
{
	uLang::SGlitchLocus Locus(AstNode);

	// SGlitchLocus._Range is 0-based with an exclusive end. FDiagnosticLocus is 1-based for human display,
	// so we add 1 to all four components.
	return FDiagnosticLocus{
		.FilePath = FULangConversionUtils::ULangStrToFString(Locus._SnippetPath),
		.RowSpan = FIntPoint(Locus._Range.BeginRow() + 1, Locus._Range.EndRow() + 1),
		.ColSpan = FIntPoint(Locus._Range.BeginColumn() + 1, Locus._Range.EndColumn() + 1)};
}

FString FDiagnosticLocus::ToString() const
{
	if (FilePath.IsEmpty())
	{
		return "Unknown source location.";
	}
	return FString::Printf(TEXT("%s(%d,%d, %d,%d)"),
		*FilePath,
		RowSpan.X,
		ColSpan.X,
		RowSpan.Y,
		ColSpan.Y);
}

FString FDiagnostic::ToString() const
{
	return FString::Printf(TEXT("%s: %s"), *Location.ToString(), *Info.ToString());
}
} // namespace Verse
// #endif // WITH_VERSE_COMPILER

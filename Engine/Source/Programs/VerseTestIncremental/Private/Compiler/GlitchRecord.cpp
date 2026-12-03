// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/GlitchRecord.h"

#include "uLang/Common/Text/TextRange.h"
#include "Compiler/Legacy/Diagnostics/Glitch.h"

FGlitchRecord MakeGlitchRecord(const VerseInc::SGlitch& Glitch)
{
	FGlitchRecord Record;
	Record.Id = static_cast<uint16>(Glitch._Result._Id);
	Record.Message = Glitch._Result._Message;
	Record.SnippetPath = Glitch._Locus._SnippetPath;
	Record.BeginRow = Glitch._Locus._Range.BeginRow();
	Record.BeginColumn = Glitch._Locus._Range.BeginColumn();
	Record.EndRow = Glitch._Locus._Range.EndRow();
	Record.EndColumn = Glitch._Locus._Range.EndColumn();
	return Record;
}

FGlitchRecord MakeGlitchRecord(const VerseLegacy::SGlitch& Glitch)
{
	FGlitchRecord Record;
	Record.Id = static_cast<uint16>(Glitch._Result._Id);
	Record.Message = Glitch._Result._Message;
	Record.SnippetPath = Glitch._Locus._SnippetPath;
	Record.BeginRow = Glitch._Locus._Range.BeginRow();
	Record.BeginColumn = Glitch._Locus._Range.BeginColumn();
	Record.EndRow = Glitch._Locus._Range.EndRow();
	Record.EndColumn = Glitch._Locus._Range.EndColumn();

	return Record;
}

uLang::TSRef<VerseInc::SGlitch> MakeGlitch(const FGlitchRecord& Record)
{
	return uLang::TSRef<VerseInc::SGlitch>::New(
		VerseInc::SGlitchResult(static_cast<VerseInc::EDiagnostic>(Record.Id), uLang::CUTF8String(Record.Message)),
		VerseInc::SGlitchLocus(Record.SnippetPath, uLang::STextRange(Record.BeginRow, Record.BeginColumn, Record.EndRow, Record.EndColumn)));
}

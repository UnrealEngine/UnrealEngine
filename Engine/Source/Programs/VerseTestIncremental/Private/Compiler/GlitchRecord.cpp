// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/GlitchRecord.h"

#include "uLang/Common/Text/TextRange.h"

FGlitchRecord MakeGlitchRecord(const uLang::SGlitch& Glitch)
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

uLang::TSRef<uLang::SGlitch> MakeGlitch(const FGlitchRecord& Record)
{
	return uLang::TSRef<uLang::SGlitch>::New(
		uLang::SGlitchResult(static_cast<uLang::EDiagnostic>(Record.Id), uLang::CUTF8String(Record.Message)),
		uLang::SGlitchLocus(Record.SnippetPath, uLang::STextRange(Record.BeginRow, Record.BeginColumn, Record.EndRow, Record.EndColumn)));
}

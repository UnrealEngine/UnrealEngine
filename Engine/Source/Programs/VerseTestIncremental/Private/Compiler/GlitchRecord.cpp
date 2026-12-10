// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/GlitchRecord.h"

#include "uLang/Common/Text/TextRange.h"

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

uLang::TSRef<VerseLegacy::SGlitch> MakeGlitch(const FGlitchRecord& Record)
{
	const VerseLegacy::EDiagnostic Id = static_cast<VerseLegacy::EDiagnostic>(Record.Id);
	return uLang::TSRef<VerseLegacy::SGlitch>::New(
		Record.Message.IsEmpty() ? VerseLegacy::SGlitchResult(Id) : VerseLegacy::SGlitchResult(Id, uLang::CUTF8String(Record.Message)),
		VerseLegacy::SGlitchLocus(Record.SnippetPath, uLang::STextRange(Record.BeginRow, Record.BeginColumn, Record.EndRow, Record.EndColumn)));
}

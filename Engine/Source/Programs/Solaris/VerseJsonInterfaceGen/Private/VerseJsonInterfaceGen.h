// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

namespace uLang {
class CDiagnostics;
class CSemanticProgram;
}

struct FVerseJsonInterfaceGen
{
	void operator()(const uLang::CSemanticProgram&, uLang::CDiagnostics&) const;
};

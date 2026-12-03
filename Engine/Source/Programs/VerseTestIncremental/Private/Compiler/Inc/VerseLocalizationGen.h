// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Compiler/Inc/VerseIncPrelude.h"

#include "Compiler/Inc/Diagnostics/Diagnostics.h"
#include "Compiler/Inc/Semantics/SemanticProgram.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"

namespace VerseInc
{
struct FSolLocalizationInfo 
{
    FSolLocalizationInfo(const CUTF8String& Path,
        const CUTF8String& Default,
        const CUTF8String& Where)
        : Path(Path)
        , Default(Default)
        , Where(Where)
    {}
    FSolLocalizationInfo(const CUTF8String& Default,
        const CUTF8String& Where)
        : Path("")
        , Default(Default)
        , Where(Where)
    {}
    CUTF8String Path;
    CUTF8String Default;
    CUTF8String Where;
    CUTF8String PackageName;
};

struct FVerseLocalizationGen
{
    void operator()(const VerseInc::CSemanticProgram& Program, 
        VerseInc::CDiagnostics& Diagnostics,
        TArray<FSolLocalizationInfo>& LocalizationInfo, 
        TArray<FSolLocalizationInfo>& StringInfo) const;
};
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "uLang/Common/Text/UTF8StringBuilder.h"

namespace VerseLegacy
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
    void operator()(const VerseLegacy::CSemanticProgram& Program, 
        VerseLegacy::CDiagnostics& Diagnostics,
        TArray<FSolLocalizationInfo>& LocalizationInfo, 
        TArray<FSolLocalizationInfo>& StringInfo) const;
};
}

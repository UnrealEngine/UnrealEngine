// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8StringView.h"

namespace VerseLegacy
{

// The dialect of Verse a package is compiled with. A dialect affects language semantics and code generation, but not
// parsing. A package's dialect follows from its dependencies (CSourceProject::ComputePackageDialects): BPVerse if it, or
// a package it depends on, is BPVerse. A build may mix dialects; a Standard package may not depend on a BPVerse one,
// the other direction is fine.
enum class EVerseDialect : uint8_t
{
    Standard,
    BPVerse
};

static inline const char* ToString(EVerseDialect Dialect)
{
    switch (Dialect)
    {
    case EVerseDialect::Standard: return "Standard";
    case EVerseDialect::BPVerse: return "BPVerse";
    default: ULANG_UNREACHABLE();
    }
}

static inline TOptional<EVerseDialect> ToVerseDialect(const CUTF8StringView& String)
{
    if (String == "Standard")
    {
        return {EVerseDialect::Standard};
    }
    else if (String == "BPVerse")
    {
        return {EVerseDialect::BPVerse};
    }
    else
    {
        return {};
    }
}

}

// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8StringView.h"

namespace uLang
{

// The dialect of Verse a compiler invocation targets. A dialect affects language semantics and code generation, but
// not parsing. Dialects do not interoperate: every package in a build is compiled with the same dialect.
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

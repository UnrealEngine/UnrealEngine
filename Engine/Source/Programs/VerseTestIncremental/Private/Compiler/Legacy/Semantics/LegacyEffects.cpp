// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#include "Compiler/Legacy/Semantics/Effects.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

namespace
{
    VerseLegacy::SEffectInfo EffectInfos[] =
    {
#define VISIT_EFFECT(Name) { #Name, VerseLegacy::EEffect::Name },
VERSE_ENUM_EFFECTS(VISIT_EFFECT)
#undef VISIT_EFFECT
    };
}

namespace VerseLegacy
{
TRangeView<SEffectInfo*, SEffectInfo*> AllEffectInfos()
{
    return TRangeView<SEffectInfo*, SEffectInfo*>(EffectInfos, EffectInfos + ULANG_COUNTOF(EffectInfos));
}
}
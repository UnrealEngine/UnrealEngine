// Copyright Epic Games, Inc. All Rights Reserved.
// uLang Compiler Public API

#include "Compiler/Inc/Semantics/Effects.h"
#include "Compiler/Inc/VerseIncPrelude.h"

namespace VerseInc::Private_EffectsImpl
{
    VerseInc::SEffectInfo EffectInfos[] =
    {
#define VISIT_EFFECT(Name) { #Name, VerseInc::EEffect::Name },
VERSE_ENUM_EFFECTS(VISIT_EFFECT)
#undef VISIT_EFFECT
    };
}

namespace VerseInc
{
TRangeView<SEffectInfo*, SEffectInfo*> AllEffectInfos()
{
    return TRangeView<SEffectInfo*, SEffectInfo*>(Private_EffectsImpl::EffectInfos, Private_EffectsImpl::EffectInfos + ULANG_COUNTOF(Private_EffectsImpl::EffectInfos));
}
}
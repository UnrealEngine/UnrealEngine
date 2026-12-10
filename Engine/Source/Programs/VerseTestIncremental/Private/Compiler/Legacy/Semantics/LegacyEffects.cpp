// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
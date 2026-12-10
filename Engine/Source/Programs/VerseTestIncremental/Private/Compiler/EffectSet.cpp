// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/EffectSet.h"

#include "Compiler/Legacy/Semantics/Effects.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"

const char* ToString(EVerseEffect Effect)
{
	switch (Effect)
	{
	case EVerseEffect::Suspends: return "suspends";
	case EVerseEffect::Decides: return "decides";
	case EVerseEffect::Diverges: return "diverges";
	case EVerseEffect::Reads: return "reads";
	case EVerseEffect::Writes: return "writes";
	case EVerseEffect::Allocates: return "allocates";
	case EVerseEffect::Dictates: return "dictates";
	case EVerseEffect::NoRollback: return "no_rollback";
	}
	return "";
}

static FEffectSet FromLegacy(const VerseLegacy::SEffectSet& Legacy)
{
	FEffectSet Effects;
	Effects.bSuspends = Legacy[VerseLegacy::EEffect::suspends];
	Effects.bDecides = Legacy[VerseLegacy::EEffect::decides];
	Effects.bDiverges = Legacy[VerseLegacy::EEffect::diverges];
	Effects.bReads = Legacy[VerseLegacy::EEffect::reads];
	Effects.bWrites = Legacy[VerseLegacy::EEffect::writes];
	Effects.bAllocates = Legacy[VerseLegacy::EEffect::allocates];
	Effects.bDictates = Legacy[VerseLegacy::EEffect::dictates];
	Effects.bNoRollback = Legacy[VerseLegacy::EEffect::no_rollback];
	return Effects;
}

FEffectSets MakeEffectSets()
{
	static_assert(VerseLegacy::EEffectNum == EVerseEffectNum, "EVerseEffect is not the legacy compiler's");

	FEffectSets Sets;
	Sets.Bot = FromLegacy(VerseLegacy::EffectSets::Bot);
	Sets.Top = FromLegacy(VerseLegacy::EffectSets::Top);
	Sets.Converges = FromLegacy(VerseLegacy::EffectSets::Converges);
	Sets.Suspends = FromLegacy(VerseLegacy::EffectSets::Suspends);
	Sets.Computes = FromLegacy(VerseLegacy::EffectSets::Computes);
	Sets.NoRollback = FromLegacy(VerseLegacy::EffectSets::NoRollback);
	Sets.Decides = FromLegacy(VerseLegacy::EffectSets::Decides);
	Sets.Dictates = FromLegacy(VerseLegacy::EffectSets::Dictates);
	Sets.Reads = FromLegacy(VerseLegacy::EffectSets::Reads);
	Sets.Writes = FromLegacy(VerseLegacy::EffectSets::Writes);
	Sets.Allocates = FromLegacy(VerseLegacy::EffectSets::Allocates);
	Sets.Transacts = FromLegacy(VerseLegacy::EffectSets::Transacts);
	Sets.VariesDeprecated = FromLegacy(VerseLegacy::EffectSets::VariesDeprecated);
	Sets.ClassAndInterfaceDefault = FromLegacy(VerseLegacy::EffectSets::ClassAndInterfaceDefault);
	Sets.FunctionDefault = FromLegacy(VerseLegacy::EffectSets::FunctionDefault);
	Sets.ParametricTypeDefault = FromLegacy(VerseLegacy::EffectSets::ParametricTypeDefault);
	Sets.ModuleDefault = FromLegacy(VerseLegacy::EffectSets::ModuleDefault);
	return Sets;
}

uLang::CUTF8String DumpEffectSet(const FEffectSet& Effects)
{
	uLang::CUTF8StringBuilder Text;
	Text.Append("{");
	bool bFirst = true;
	for (int32 Index = 0; Index < EVerseEffectNum; ++Index)
	{
		const EVerseEffect Effect = static_cast<EVerseEffect>(Index);
		if (Effects[Effect])
		{
			Text.Append(bFirst ? "" : "|");
			Text.Append(ToString(Effect));
			bFirst = false;
		}
	}
	Text.Append("}");
	return Text.MoveToString();
}

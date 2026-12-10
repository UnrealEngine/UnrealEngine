// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagKey.h"

#include "Cooker/CookRand.h"
#include "Simulation.Tags.has_tags.gen.h"

#include "Simulation.Tags.has_tags.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TagKey)

FVerseTagKey::FVerseTagKey()
{
#if WITH_EDITOR
	// During cook, keys constructed for class defaults are saved into cooked packages; use the CookRand in scope, if
	// any, so they are the same in every cook.
	TRefCountPtr<UE::Cook::FCookRand> CookRand = UE::Cook::FCookRand::GetThreadScope();
	const FGuid G = CookRand ? CookRand->RandomGuid() : FGuid::NewGuid();
#else
	const FGuid G = FGuid::NewGuid();
#endif
	InternalKey = CityHash64((char*)&G, sizeof(FGuid));
}

FVerseTagKey::FVerseTagKey(int64 InternalKeyIn)
: InternalKey(InternalKeyIn)
{
}


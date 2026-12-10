// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ExternalSubsystemTraits.h"
#include "Mesh/MassRenderStateHelper.h"

#include "MassSpriteRenderStateFragment.generated.h"

/**
 * Derived render state of one entity's editor sprite: holds an FMassSpriteRenderStateHelper.
 *
 * Private on purpose: the sprite kind's setup (see MassSpriteRenderStateBinding.cpp)
 * builds it from FMassEditorSpriteFragment and nothing else may author it.
 * Its own fragment type, rather than FMassPrimitiveRenderStateFragment,
 * so the icon coexists with a mesh and with a light on one entity,
 * the way a placed light actor shows its sprite beside its mesh components.
 * Unconditional like FMassEditorSpriteFragment,
 * so the type exists in every configuration even though only editor builds add it.
 */
USTRUCT()
struct FMassEditorSpriteRenderStateFragment : public FMassRenderStateFragmentBase
{
	GENERATED_BODY()
};

template<>
struct TMassFragmentTraits<FMassEditorSpriteRenderStateFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/** The generic passes view every kind's fragment through the base type, so a derived fragment must add no members. */
static_assert(sizeof(FMassEditorSpriteRenderStateFragment) == sizeof(FMassRenderStateFragmentBase)
	, "FMassEditorSpriteRenderStateFragment must not add members to FMassRenderStateFragmentBase");

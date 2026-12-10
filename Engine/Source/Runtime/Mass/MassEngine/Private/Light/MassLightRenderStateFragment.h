// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/ExternalSubsystemTraits.h"
#include "Mesh/MassRenderStateHelper.h"

#include "MassLightRenderStateFragment.generated.h"

/**
 * Derived render state of one light entity: holds an FMassLightRenderStateHelper.
 *
 * Private on purpose: UMassSetupRenderStateProcessor builds it from the authored fragments and nothing else may author it.
 */
USTRUCT()
struct FMassLightRenderStateFragment : public FMassRenderStateFragmentBase
{
	GENERATED_BODY()
};

template<>
struct TMassFragmentTraits<FMassLightRenderStateFragment> final
{
	enum
	{
		AuthorAcceptsItsNotTriviallyCopyable = true
	};
};

/** The generic passes view every kind's fragment through the base type, so a derived fragment must add no members. */
static_assert(sizeof(FMassLightRenderStateFragment) == sizeof(FMassRenderStateFragmentBase)
	, "FMassLightRenderStateFragment must not add members to FMassRenderStateFragmentBase");

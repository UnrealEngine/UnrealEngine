// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

namespace verse
{
	class component;
	class entity;
}

#if WITH_EDITOR
namespace UE::EntityReInstancingHelpers
{

/** Tears down the components and entities a reinstancing replaced: every component first, then the entities deepest
  * first, so each one leaves Iris and the entity registry while its owner is still valid. The callbacks call the private
  * TearDownForReInstantiation, which only the level and simulation entities can reach.
  */
ENTITY_API void TearDownReplaced(const TConstArrayView<verse::component*> Components, const TConstArrayView<verse::entity*> Entities,
	const TFunctionRef<void(verse::component*)> TearDownComponent, const TFunctionRef<void(verse::entity*)> TearDownEntity);

}
#endif // WITH_EDITOR

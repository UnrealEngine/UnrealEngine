// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityReInstancingHelpers.h"

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Entity.h"
#include "Templates/Tuple.h"

namespace UE::EntityReInstancingHelpers
{

void TearDownReplaced(const TConstArrayView<verse::component*> Components, const TConstArrayView<verse::entity*> Entities,
	const TFunctionRef<void(verse::component*)> TearDownComponent, const TFunctionRef<void(verse::entity*)> TearDownEntity)
{
	for (verse::component* Component : Components)
	{
		TearDownComponent(Component);
	}

	// Outer depth, entity
	TArray<TPair<int32, verse::entity*>> EntitiesByDepth;
	EntitiesByDepth.Reserve(Entities.Num());
	for (verse::entity* Entity : Entities)
	{
		int32 Depth = 0;
		for (const UObject* Outer = Entity->GetOuter(); Outer != nullptr; Outer = Outer->GetOuter())
		{
			++Depth;
		}
		EntitiesByDepth.Emplace(Depth, Entity);
	}
	EntitiesByDepth.Sort([](const TPair<int32, verse::entity*>& A, const TPair<int32, verse::entity*>& B) { return A.Key > B.Key; });

	for (const TPair<int32, verse::entity*>& EntityByDepth : EntitiesByDepth)
	{
		TearDownEntity(EntityByDepth.Value);
	}
}

}

#endif // WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/PointerConvertibleTo.h"
#include "CoreMinimal.h"
#include "Component.h"
#include "Entity.h"
#include "IComponentVisualizerProvider.h"
#include "SceneGraphUtil.h"
#include "Misc/NotNull.h"

namespace UE::InteractiveVisualizers::Entity
{
	/**
	 * Base for a provider targeting a single verse component type. Implements the shared gather step - a
	 * ComponentType passed directly contributes itself; an entity contributes every
	 * ComponentType in its subtree - leaving subclasses to implement only MakeVisualizer. ComponentType must
	 * be complete where the subclass is defined (include its header in that translation unit).
	 */
	template <typename ComponentType>
	class TVerseComponentVisualizerProvider : public IComponentVisualizerProvider
	{
		static_assert(UE::CPointerConvertibleTo<ComponentType, verse::component>, "ComponentType must derive from verse::component.");

	public:
		virtual void GatherImpliedComponents(UObject* ContextObject, TArray<verse::component*>& OutComponents) const override final
		{
			if (ContextObject == nullptr)
			{
				return;
			}

			if (ComponentType* Component = Cast<ComponentType>(ContextObject))
			{
				OutComponents.Add(Component);
				return;
			}

			if (verse::entity* Entity = Cast<verse::entity>(ContextObject))
			{
				UE::SceneGraphUtil::ForEachComponentInSubtreeOfType<ComponentType>(Entity,
					[&OutComponents](TNotNull<ComponentType*> Component)
					{
						OutComponents.Add(Component);
						return true;
					});
			}
		}
	};
} // namespace UE::InteractiveVisualizers::Entity

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Templates/PointerIsConvertibleFromTo_DeprecatedIncludeOrder.h"
#endif

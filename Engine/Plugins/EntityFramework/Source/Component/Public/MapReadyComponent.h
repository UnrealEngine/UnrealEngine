// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"

#include "SceneGraph.map_ready_component.gen.h"

struct FActorsInitializedParams;

namespace verse
{
	class map_ready_component : public component
	{
		MAP_READY_COMPONENT_DEF();

	protected:
		COMPONENT_API virtual void OnAddedToScene() override;
		COMPONENT_API virtual void OnRemovingFromScene() override;

	private:
		void FinishedLoadingActors(const FActorsInitializedParams& InParams);

		TVal<TNonNullPtr<verse::sticky_event>> ActorsReady{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

		// Handle for when actors finish loading
		FDelegateHandle LoadingHandle;
	};
} // verse

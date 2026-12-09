// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "GameFramework/OnlineReplStructs.h"
#include "Iris/ReplicationSystem/NetObjectGroupHandle.h"
#include "Logging/LogMacros.h"
#include "SceneGraph.presentation_component.gen.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPresentationComponent, Log, All);

namespace verse
{
	class player;

	class presentation_component : public component
	{
		PRESENTATION_COMPONENT_DEF();

	public:
		// component interface
		virtual void OnBeginSimulation() override;
		virtual void OnEndSimulation() override;

		COMPONENT_API bool LocalIsPresentableTo(verse::player* Player) const;

		COMPONENT_API void SetPresentableTo(const TArray<TNonNullPtr<verse::player>>& NewPresentableTo);
		
		TArray<TNonNullPtr<verse::player>> GetPresentableTo() const
		{
			return PresentableTo.Get();
		}

	private:
		void PresentableToAdded(const TNonNullPtr<player> Player);
		void PresentableToRemoved(const TNonNullPtr<player> Player);

		UE::Net::FNetObjectGroupHandle ExclusionGroupHandle;

		TPtr<TArray<TNonNullPtr<player>>> PresentableTo;

		bool bDisabled = false;
	};
}
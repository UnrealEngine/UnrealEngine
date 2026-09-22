// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"

#include "SceneGraph.icon_component.gen.h"

#define UE_API ENTITY_API

namespace verse
{
	class texture;

	class icon_component : public component
	{
		ICON_COMPONENT_DEF();

	public:
		UE_API texture* GetIconNative() const;
		UE_API void SetIconNative(texture* NewIcon);

		bool GetHasChangedFields() const { return HasChangedFields.Get(); }

		bool GetIsUsingCustomIcon() const { return bIsUsingCustomIcon; }
		UE_API void SetIsUsingCustomIcon(bool bInIsUsingCustomIcon);

		// Callbacks to allow native code to react to changes.
		UE_API static TDelegate<void(icon_component*)> OnFieldsChangedCallback;
		UE_API static TDelegate<void(icon_component*,const bool)> OnInitializationChangedCallback;

	protected:
		// component methods
		UE_API virtual void OnInitializedInternal() override;
		UE_API virtual void OnUninitializingInternal() override;

	private:
		UE_API void SetIcon(Eaccessor, TNonNullPtr<texture> InIcon);
		UE_API void OnRep_IconPrivate();

		bool ShouldReplicateIconData(texture* IconTexture) const;
		// Returns the texture pointer to store (may differ from passed-in texture).
		texture* ReplicateIconData(texture* IconTexture);

		verse::TPtr<TNonNullPtr<verse::texture>> IconPrivate{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		verse::TPtr<bool> HasChangedFields;
		bool bIsUsingCustomIcon = false;
	};
}

#undef UE_API

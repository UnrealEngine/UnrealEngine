// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Rarity.h"

#include "SceneGraph.rarity_component.gen.h"

#define UE_API ENTITY_API

namespace verse
{
	class rarity_component : public component
	{
		RARITY_COMPONENT_DEF();

	public:
		// Wrapper method to get the Rarity without specify the Eaccessor
		UE_API TNonNullPtr<rarity> GetRarity() const;

		// Wrapper to set the Rarity without specify the Eaccessor
		UE_API void SetRarity(TNonNullPtr<rarity> InRarity);

		bool GetHasChangedFields() const { return HasChangedFields.Get(); }
		
		// Callbacks to allow native code to react to changes.
		UE_API static TDelegate<void(rarity_component*)> OnFieldsChangedCallback;
		UE_API static TDelegate<void(rarity_component*, const bool)> OnInitializationChangedCallback;

		// Internal public functions
		UE_API int64 GetRarityValue() const;
		UE_API FVColor GetRarityColor() const;
		UE_API bool GetIsCustomRarity() const;
		UE_API void SetRarityValue(const int64 Value);
		UE_API void SetRarityColor(const FVColor& Value);
		UE_API void SetIsCustomRarity(const bool& Value);

	protected:
		// component methods
		UE_API virtual void OnInitializedInternal() override;
		UE_API virtual void OnUninitializingInternal () override;

	private:
		// rarity_component verse methods
		UE_API TNonNullPtr<rarity> GetRarity(Eaccessor) const;
		UE_API void SetRarity(Eaccessor, TNonNullPtr<rarity> InRarity);
		UE_API void OnRep_RarityValue();
		UE_API void OnRep_RarityColor();
		UE_API void OnRep_IsCustomRarity();
		
		TPtr<TNonNullPtr<rarity>> RarityPrivate;

		// Mapping to a simplified rarity tier system (legacy).
		TPtr<int64> RarityValue;

		// Color (may be customised).
		TPtr<FVColor> RarityColor;

		// Is this considered a custom rarity in the current simulation?
		TPtr<bool> IsCustomRarity;

		// Set if any of the other fields are changed directly by Verse.
		TPtr<bool> HasChangedFields;
	};
}

#undef UE_API

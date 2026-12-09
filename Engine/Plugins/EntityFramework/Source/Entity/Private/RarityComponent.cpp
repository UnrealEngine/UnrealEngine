// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RarityComponent.h"

#include "Entity.h"
#include "Rarity.h"

#include "SceneGraph.rarity_component.gen.ipp"

using namespace verse;

RARITY_COMPONENT_IMPL();

TDelegate<void(rarity_component*)> rarity_component::OnFieldsChangedCallback;
TDelegate<void(rarity_component*, const bool)> rarity_component::OnInitializationChangedCallback;

void rarity_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();

	OnInitializationChangedCallback.ExecuteIfBound(this, true /* bIsInitializing */);
}

void rarity_component::OnUninitializingInternal()
{
	Super::OnUninitializingInternal();

	OnInitializationChangedCallback.ExecuteIfBound(this, false /* bIsInitializing */);
}

TNonNullPtr<rarity> rarity_component::GetRarity() const
{
	return GetRarity(Eaccessor{});
}

TNonNullPtr<rarity> rarity_component::GetRarity(Eaccessor) const
{
	return RarityPrivate.Get();
}

void rarity_component::SetRarity(TNonNullPtr<rarity> InRarity)
{
	SetRarity(Eaccessor{}, InRarity);
}

void rarity_component::SetRarity(Eaccessor, TNonNullPtr<rarity> InRarity)
{
	RarityPrivate.Set(InRarity, this);
	HasChangedFields.Set(true, this);

	OnFieldsChangedCallback.ExecuteIfBound(this);
}

void rarity_component::OnRep_RarityValue()
{
	HasChangedFields.Set(true, this);
	OnFieldsChangedCallback.ExecuteIfBound(this);
}

void rarity_component::OnRep_RarityColor()
{
	HasChangedFields.Set(true, this);
	OnFieldsChangedCallback.ExecuteIfBound(this);
}

void rarity_component::OnRep_IsCustomRarity()
{
	HasChangedFields.Set(true, this);
	OnFieldsChangedCallback.ExecuteIfBound(this);
}

int64 rarity_component::GetRarityValue() const
{
	return RarityValue.Get();
}

FVColor rarity_component::GetRarityColor() const
{
	return RarityColor.Get();
}

bool rarity_component::GetIsCustomRarity() const
{
	return IsCustomRarity.Get();
}

void rarity_component::SetRarityValue(const int64 Value)
{
	RarityValue.Set(Value, this);
}

void rarity_component::SetRarityColor(const FVColor& Value)
{
	RarityColor.Set(Value, this);
}

void rarity_component::SetIsCustomRarity(const bool& Value)
{
	IsCustomRarity.Set(Value, this);
}

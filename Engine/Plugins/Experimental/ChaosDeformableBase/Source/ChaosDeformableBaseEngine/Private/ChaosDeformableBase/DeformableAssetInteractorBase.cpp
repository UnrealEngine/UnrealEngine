// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableAssetInteractorBase.h"
#include "Chaos/CollectionPropertyFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableAssetInteractorBase)

void UChaosDeformableAssetInteractorBase::SetProperties(const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& InCollectionPropertyFacades, const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& InAssetCollectionPropertyFacades)
{
	CollectionPropertyFacades = TArray<TWeakPtr<::Chaos::Softs::FCollectionPropertyFacade>>(InCollectionPropertyFacades);
	AssetCollectionPropertyFacades = TArray<TWeakPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>(InAssetCollectionPropertyFacades);
}

void UChaosDeformableAssetInteractorBase::ResetProperties()
{
	for (const TObjectPtr<UChaosDeformableAssetInteractorBase>& ChildModelInteractor : ChildModelInteractors)
	{
		if (ChildModelInteractor)
		{
			ChildModelInteractor->ResetProperties();
		}
	}
	CollectionPropertyFacades.Reset();
	AssetCollectionPropertyFacades.Reset();
}

const TMap<FName, TArray<FName>>& UChaosDeformableAssetInteractorBase::GetPropertyAliases() const
{
	static const TMap<FName, TArray<FName>> NoAliases;
	return NoAliases;
}

const UChaosDeformableAssetInteractorBase& UChaosDeformableAssetInteractorBase::GetPrimaryModelInteractor() const
{
	// Unassigned models have no properties, and a parent without any valid child has no properties of its own either
	const TObjectPtr<UChaosDeformableAssetInteractorBase>* const PrimaryModelInteractor = ChildModelInteractors.FindByPredicate(
		[](const TObjectPtr<UChaosDeformableAssetInteractorBase>& ChildModelInteractor)
		{
			return ChildModelInteractor && !ChildModelInteractor->CollectionPropertyFacades.IsEmpty();
		});
	return PrimaryModelInteractor ? **PrimaryModelInteractor : *this;
}

TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> UChaosDeformableAssetInteractorBase::GetPropertyFacade(int32 LODIndex) const
{
	const TArray<TWeakPtr<::Chaos::Softs::FCollectionPropertyFacade>>& PrimaryPropertyFacades = GetPrimaryModelInteractor().CollectionPropertyFacades;
	return PrimaryPropertyFacades.IsValidIndex(LODIndex) ? PrimaryPropertyFacades[LODIndex].Pin() : nullptr;
}

TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade> UChaosDeformableAssetInteractorBase::GetAssetPropertyFacade(int32 LODIndex) const
{
	const TArray<TWeakPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& PrimaryAssetPropertyFacades = GetPrimaryModelInteractor().AssetCollectionPropertyFacades;
	return PrimaryAssetPropertyFacades.IsValidIndex(LODIndex) ? PrimaryAssetPropertyFacades[LODIndex].Pin() : nullptr;
}

int32 UChaosDeformableAssetInteractorBase::ResolvePropertyKeyIndex(const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, const FName PropertyName) const
{
	const int32 KeyIndex = PropertyFacade.GetKeyNameIndex(PropertyName);
	if (KeyIndex != INDEX_NONE)
	{
		return KeyIndex;
	}
	if (const TArray<FName>* const FoundAliases = GetPropertyAliases().Find(PropertyName))
	{
		for (const FName& FoundAlias : *FoundAliases)
		{
			const int32 AliasKeyIndex = PropertyFacade.GetKeyNameIndex(FoundAlias);
			if (AliasKeyIndex != INDEX_NONE)
			{
				return AliasKeyIndex;
			}
		}
	}
	return INDEX_NONE;
}

void UChaosDeformableAssetInteractorBase::SetValueWithAliases(const FName PropertyName, const TFunctionRef<void(const FName&)>& SetValue) const
{
	if (const TArray<FName>* const FoundAliases = GetPropertyAliases().Find(PropertyName))
	{
		for (const FName& FoundAlias : *FoundAliases)
		{
			SetValue(FoundAlias);
		}
	}
	else
	{
		SetValue(PropertyName);
	}
}

void UChaosDeformableAssetInteractorBase::ForEachPropertyFacade(int32 LODIndex, const TFunctionRef<void(const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>&)>& Visit)
{
	if (!ChildModelInteractors.IsEmpty())
	{
		for (const TObjectPtr<UChaosDeformableAssetInteractorBase>& ChildModelInteractor : ChildModelInteractors)
		{
			if (ChildModelInteractor)
			{
				ChildModelInteractor->ForEachPropertyFacade(LODIndex, Visit);
			}
		}
	}
	else if (LODIndex == INDEX_NONE)
	{
		for (const TWeakPtr<::Chaos::Softs::FCollectionPropertyFacade>& WeakFacade : CollectionPropertyFacades)
		{
			if (const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> PropertyFacade = WeakFacade.Pin())
			{
				Visit(PropertyFacade);
			}
		}
	}
	else if (const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> PropertyFacade = GetPropertyFacade(LODIndex))
	{
		Visit(PropertyFacade);
	}
}

template<typename ValueType, typename GetterType>
ValueType UChaosDeformableAssetInteractorBase::GetPropertyValue(const TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>& PropertyFacade, const FName PropertyName, const ValueType& DefaultValue, GetterType&& Getter) const
{
	if (PropertyFacade)
	{
		const int32 KeyIndex = ResolvePropertyKeyIndex(*PropertyFacade, PropertyName);
		if (KeyIndex != INDEX_NONE)
		{
			return Getter(*PropertyFacade, KeyIndex);
		}
	}
	return DefaultValue;
}

template<typename SetterType>
void UChaosDeformableAssetInteractorBase::SetPropertyValue(const FName PropertyName, int32 LODIndex, SetterType&& Setter)
{
	ForEachPropertyFacade(LODIndex,
		[this, &PropertyName, &Setter](const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>& PropertyFacade)
		{
			SetValueWithAliases(PropertyName,
				[&PropertyFacade, &Setter](const FName& Name)
				{
					Setter(*PropertyFacade, Name);
				});
		});
}

TArray<FName> UChaosDeformableAssetInteractorBase::GetAllPropertyNames(int32 LODIndex) const
{
	const TMap<FName, TArray<FName>>& Aliases = GetPropertyAliases();

	// Enumerate the primary (first assigned) model only, keeping discovery consistent with the getters
	TSet<FName> Keys;
	if (LODIndex == INDEX_NONE)
	{
		for (const TWeakPtr<::Chaos::Softs::FCollectionPropertyFacade>& WeakFacade : GetPrimaryModelInteractor().CollectionPropertyFacades)
		{
			if (TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> PropertyFacade = WeakFacade.Pin())
			{
				Keys.Reserve(Keys.Num() + PropertyFacade->Num() + Aliases.Num());
				for (int32 KeyIndex = 0; KeyIndex < PropertyFacade->Num(); ++KeyIndex)
				{
					Keys.Add(PropertyFacade->GetKeyName(KeyIndex));
				}
			}
		}
	}
	else if (TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> PropertyFacade = GetPropertyFacade(LODIndex))
	{
		Keys.Reserve(PropertyFacade->Num());  // Keys is empty in this single-LOD branch
		for (int32 KeyIndex = 0; KeyIndex < PropertyFacade->Num(); ++KeyIndex)
		{
			Keys.Add(PropertyFacade->GetKeyName(KeyIndex));
		}
	}

	for (TMap<FName, TArray<FName>>::TConstIterator AliasIter = Aliases.CreateConstIterator(); AliasIter; ++AliasIter)
	{
		for (const FName& OtherName : AliasIter.Value())
		{
			if (Keys.Contains(OtherName))
			{
				Keys.Add(AliasIter.Key());
			}
		}
	}
	return Keys.Array();
}

float UChaosDeformableAssetInteractorBase::GetFloatPropertyValue(const FName PropertyName, int32 LODIndex, float DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetValue<float>(KeyIndex); });
}

float UChaosDeformableAssetInteractorBase::GetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex, float DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetLowValue<float>(KeyIndex); });
}

float UChaosDeformableAssetInteractorBase::GetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex, float DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetHighValue<float>(KeyIndex); });
}

FVector2D UChaosDeformableAssetInteractorBase::GetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex, FVector2D DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return FVector2D(PropertyFacade.GetWeightedFloatValue(KeyIndex)); });
}

int32 UChaosDeformableAssetInteractorBase::GetIntPropertyValue(const FName PropertyName, int32 LODIndex, int32 DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetValue<int32>(KeyIndex); });
}

FVector UChaosDeformableAssetInteractorBase::GetVectorPropertyValue(const FName PropertyName, int32 LODIndex, FVector DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return FVector(PropertyFacade.GetValue<FVector3f>(KeyIndex)); });
}

FString UChaosDeformableAssetInteractorBase::GetStringPropertyValue(const FName PropertyName, int32 LODIndex, const FString& DefaultValue) const
{
	return GetPropertyValue(GetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetStringValue(KeyIndex); });
}

float UChaosDeformableAssetInteractorBase::GetAssetFloatPropertyValue(const FName PropertyName, int32 LODIndex, float DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetValue<float>(KeyIndex); });
}

float UChaosDeformableAssetInteractorBase::GetAssetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex, float DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetLowValue<float>(KeyIndex); });
}

float UChaosDeformableAssetInteractorBase::GetAssetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex, float DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetHighValue<float>(KeyIndex); });
}

FVector2D UChaosDeformableAssetInteractorBase::GetAssetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex, FVector2D DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return FVector2D(PropertyFacade.GetWeightedFloatValue(KeyIndex)); });
}

int32 UChaosDeformableAssetInteractorBase::GetAssetIntPropertyValue(const FName PropertyName, int32 LODIndex, int32 DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetValue<int32>(KeyIndex); });
}

FVector UChaosDeformableAssetInteractorBase::GetAssetVectorPropertyValue(const FName PropertyName, int32 LODIndex, FVector DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return FVector(PropertyFacade.GetValue<FVector3f>(KeyIndex)); });
}

FString UChaosDeformableAssetInteractorBase::GetAssetStringPropertyValue(const FName PropertyName, int32 LODIndex, const FString& DefaultValue) const
{
	return GetPropertyValue(GetAssetPropertyFacade(LODIndex), PropertyName, DefaultValue,
		[](const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, int32 KeyIndex) { return PropertyFacade.GetStringValue(KeyIndex); });
}

void UChaosDeformableAssetInteractorBase::SetFloatPropertyValue(const FName PropertyName, int32 LODIndex, float Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetValue(Name, Value); });
}

void UChaosDeformableAssetInteractorBase::SetLowFloatPropertyValue(const FName PropertyName, int32 LODIndex, float Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetLowValue(Name, Value); });
}

void UChaosDeformableAssetInteractorBase::SetHighFloatPropertyValue(const FName PropertyName, int32 LODIndex, float Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetHighValue(Name, Value); });
}

void UChaosDeformableAssetInteractorBase::SetWeightedFloatPropertyValue(const FName PropertyName, int32 LODIndex, FVector2D Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[&Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetWeightedFloatValue(Name, FVector2f(Value)); });
}

void UChaosDeformableAssetInteractorBase::SetIntPropertyValue(const FName PropertyName, int32 LODIndex, int32 Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetValue(Name, Value); });
}

void UChaosDeformableAssetInteractorBase::SetVectorPropertyValue(const FName PropertyName, int32 LODIndex, FVector Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[&Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetValue(Name, FVector3f(Value)); });
}

void UChaosDeformableAssetInteractorBase::SetStringPropertyValue(const FName PropertyName, int32 LODIndex, const FString& Value)
{
	SetPropertyValue(PropertyName, LODIndex,
		[&Value](::Chaos::Softs::FCollectionPropertyFacade& PropertyFacade, const FName& Name) { PropertyFacade.SetStringValue(Name, Value); });
}

void UChaosDeformableAssetInteractorBase::ResetPropertyValue(const FName PropertyName, int32 LODIndex)
{
	for (const TObjectPtr<UChaosDeformableAssetInteractorBase>& ChildModelInteractor : ChildModelInteractors)
	{
		if (ChildModelInteractor)
		{
			ChildModelInteractor->ResetPropertyValue(PropertyName, LODIndex);
		}
	}
	for (int32 PropertyLODIndex = 0; PropertyLODIndex < CollectionPropertyFacades.Num(); ++PropertyLODIndex)
	{
		if (LODIndex == INDEX_NONE || LODIndex == PropertyLODIndex)
		{
			const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade> PropertyFacade = CollectionPropertyFacades[PropertyLODIndex].Pin();
			const TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade> AssetPropertyFacade =
				AssetCollectionPropertyFacades.IsValidIndex(PropertyLODIndex) ? AssetCollectionPropertyFacades[PropertyLODIndex].Pin() : nullptr;
			if (PropertyFacade && AssetPropertyFacade)
			{
				// Copy the stored values so the dirty flags are set
				SetValueWithAliases(PropertyName,
					[&PropertyFacade, &AssetPropertyFacade](const FName& Name)
					{
						const int32 AssetKeyIndex = AssetPropertyFacade->GetKeyNameIndex(Name);
						if (AssetKeyIndex != INDEX_NONE)
						{
							PropertyFacade->SetWeightedValue(Name,
								AssetPropertyFacade->GetLowValue<FVector3f>(AssetKeyIndex), AssetPropertyFacade->GetHighValue<FVector3f>(AssetKeyIndex));
							PropertyFacade->SetStringValue(Name, AssetPropertyFacade->GetStringValue(AssetKeyIndex));
						}
					});
			}
		}
	}
}

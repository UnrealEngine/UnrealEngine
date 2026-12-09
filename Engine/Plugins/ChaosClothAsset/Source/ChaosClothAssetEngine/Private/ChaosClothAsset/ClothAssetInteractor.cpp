// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ClothAssetInteractor.h"
#include "ChaosClothAsset/ClothAssetInteractorDataAsset.h"
#include "Chaos/CollectionPropertyFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetInteractor)

namespace UE::Chaos::ClothAsset::Private
{
	// Put aliases in the same order as how the if/else works in FClothConstraints::Create[Type]Constraints to ensure
	// the property that is actually used by the solver is used here.

	// SimulationBendingConfigNode
	static const TArray<FName> BendingStiffnessWarpAliases =
	{
		TEXT("XPBDAnisoBendingStiffnessWarp"),
	};
	static const TArray<FName> BendingStiffnessWeftAliases =
	{
		TEXT("XPBDAnisoBendingStiffnessWeft"),
	};
	static const TArray<FName> BendingStiffnessBiasAliases =
	{
		TEXT("XPBDAnisoBendingStiffnessBias"),
	};
	static const TArray<FName> BendingDampingAliases =
	{
		TEXT("XPBDAnisoBendingDamping"),
		TEXT("XPBDBendingElementDamping"),
		TEXT("XPBDBendingSpringDamping"),
	};
	static const TArray<FName> BucklingRatioAliases =
	{
		TEXT("XPBDAnisoBucklingRatio"),
		TEXT("XPBDBucklingRatio"),
		TEXT("BucklingRatio"),
	};
	static const TArray<FName> BucklingStiffnessWarpAliases =
	{
		TEXT("XPBDAnisoBucklingStiffnessWarp"),
	};
	static const TArray<FName> BucklingStiffnessWeftAliases =
	{
		TEXT("XPBDAnisoBucklingStiffnessWeft"),
	};
	static const TArray<FName> BucklingStiffnessBiasAliases =
	{
		TEXT("XPBDAnisoBucklingStiffnessBias"),
	};
	static const TArray<FName> BendingStiffnessAliases =
	{
		TEXT("XPBDBendingElementStiffness"),
		TEXT("BendingElementStiffness"),
		TEXT("XPBDBendingSpringStiffness"),
		TEXT("BendingSpringStiffness"),
	};
	static const TArray<FName> BucklingStiffnessAliases =
	{
		TEXT("XPBDBucklingStiffness"),
		TEXT("BucklingStiffness"),
	};

	// SimulationStretchConfigNode
	static const TArray<FName> StretchStiffnessWarpAliases =
	{
		TEXT("XPBDAnisoStretchStiffnessWarp"),
		TEXT("XPBDAnisoSpringStiffnessWarp"),
	};
	static const TArray<FName> StretchStiffnessWeftAliases =
	{
		TEXT("XPBDAnisoStretchStiffnessWeft"),
		TEXT("XPBDAnisoSpringStiffnessWeft"),
	};
	static const TArray<FName> StretchStiffnessBiasAliases =
	{
		TEXT("XPBDAnisoStretchStiffnessBias"),
		TEXT("XPBDAnisoSpringStiffnessBias"),
	};
	static const TArray<FName> StretchDampingAliases =
	{
		TEXT("XPBDAnisoStretchDamping"),
		TEXT("XPBDEdgeSpringDamping"),
		TEXT("XPBDAnisoSpringDamping"),
	};
	static const TArray<FName> StretchStiffnessAliases =
	{
		TEXT("XPBDEdgeSpringStiffness"),
		TEXT("EdgeSpringStiffness"),
	};
	static const TArray<FName> StretchWarpScaleAliases =
	{
		TEXT("XPBDAnisoStretchWarpScale"),
		TEXT("XPBDAnisoSpringWarpScale"),
		TEXT("EdgeSpringWarpScale"),
		TEXT("AreaSpringWarpScale"),
	};
	static const TArray<FName> StretchWeftScaleAliases =
	{
		TEXT("XPBDAnisoStretchWeftScale"),
		TEXT("XPBDAnisoSpringWeftScale"),
		TEXT("EdgeSpringWeftScale"),
		TEXT("AreaSpringWeftScale"),
	};
	static const TArray<FName> AreaStiffnessAliases =
	{
		TEXT("XPBDAreaSpringStiffness"),
		TEXT("AreaSpringStiffness"),
	};

	// SimulationDampingConfigNode
	static const TArray<FName> LocalDampingCoefficientAliases = // For backwards compatibility--single LocalDampingCoefficient has been split into linear and angular parts.
	{
		TEXT("LocalDampingCoefficient"),
		TEXT("LocalDampingLinearCoefficient"),
		TEXT("LocalDampingAngularCoefficient"),
	};
	

	static const TMap<FName, TArray<FName>> Aliases =
	{
		{TEXT("BendingStiffnessWarp"), BendingStiffnessWarpAliases},
		{TEXT("BendingStiffnessWeft"), BendingStiffnessWeftAliases},
		{TEXT("BendingStiffnessBias"), BendingStiffnessBiasAliases},
		{TEXT("BendingDamping"), BendingDampingAliases},
		{TEXT("BucklingRatio"), BucklingRatioAliases},
		{TEXT("BucklingStiffnessWarp"), BucklingStiffnessWarpAliases},
		{TEXT("BucklingStiffnessWeft"), BucklingStiffnessWeftAliases},
		{TEXT("BucklingStiffnessBias"), BucklingStiffnessBiasAliases},
		{TEXT("BendingStiffness"), BendingStiffnessAliases},
		{TEXT("BucklingStiffness"), BucklingStiffnessAliases},
		{TEXT("StretchStiffnessWarp"), StretchStiffnessWarpAliases},
		{TEXT("StretchStiffnessWeft"), StretchStiffnessWeftAliases},
		{TEXT("StretchStiffnessBias"), StretchStiffnessBiasAliases},
		{TEXT("StretchDamping"), StretchDampingAliases},
		{TEXT("StretchStiffness"), StretchStiffnessAliases},
		{TEXT("StretchWarpScale"), StretchWarpScaleAliases},
		{TEXT("StretchWeftScale"), StretchWeftScaleAliases},
		{TEXT("AreaStiffness"), AreaStiffnessAliases},
		{TEXT("LocalDampingCoefficient"), LocalDampingCoefficientAliases},
	};
}

const TMap<FName, TArray<FName>>& UChaosClothAssetInteractor::GetPropertyAliases() const
{
	return UE::Chaos::ClothAsset::Private::Aliases;
}

TArray<FString> UChaosClothAssetInteractor::GetAllProperties(int32 LODIndex) const
{
	const TArray<FName> PropertyNames = GetAllPropertyNames(LODIndex);
	TArray<FString> Result;
	Result.Reserve(PropertyNames.Num());
	for (const FName& Name : PropertyNames)
	{
		Result.Emplace(Name.ToString());
	}
	return Result;
}

void UChaosClothAssetInteractor::SetPropertySet(const FClothAssetInteractorPropertyBag& PropertySet, int32 LODIndex)
{
	if (const UPropertyBag* const CurrentBagStruct = PropertySet.GetPropertyBagStruct())
	{
		for (const FPropertyBagPropertyDesc& Desc : CurrentBagStruct->GetPropertyDescs())
		{
			if (Desc.IsNumericFloatType())
			{
				if (TValueOrError<float, EPropertyBagResult> Value = PropertySet.GetValueFloat(Desc); Value.IsValid())
				{
					SetFloatPropertyValue(Desc.Name, LODIndex, Value.GetValue());
				}
			}
			else if (Desc.IsNumericType())
			{
				if (TValueOrError<int32, EPropertyBagResult> Value = PropertySet.GetValueInt32(Desc); Value.IsValid())
				{
					SetIntPropertyValue(Desc.Name, LODIndex, Value.GetValue());
				}
			}
			else if (Desc.ValueType == EPropertyBagPropertyType::String)
			{
				if (TValueOrError<FString, EPropertyBagResult> Value = PropertySet.GetValueString(Desc); Value.IsValid())
				{
					SetStringPropertyValue(Desc.Name, LODIndex, Value.GetValue());
				}
			}
			else if (Desc.ValueType == EPropertyBagPropertyType::Struct)
			{
				if (TValueOrError<FStructView, EPropertyBagResult> VectorValue = PropertySet.GetValueStruct(Desc, TBaseStructure<FVector>::Get()); VectorValue.IsValid())
				{
					// FVector
					const FVector& Vector = VectorValue.GetValue().Get<FVector>();
					SetVectorPropertyValue(Desc.Name, LODIndex, Vector);
				}
				else if (TValueOrError<FStructView, EPropertyBagResult> Vector2DValue = PropertySet.GetValueStruct(Desc, TBaseStructure<FVector2D>::Get()); Vector2DValue.IsValid())
				{
					// FVector2D (WeightedFloat)
					const FVector2D& Vector = Vector2DValue.GetValue().Get<FVector2D>();
					SetWeightedFloatPropertyValue(Desc.Name, LODIndex, Vector);
				}
			}
		}
	}
}

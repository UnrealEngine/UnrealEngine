// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosOutfitAsset/OutfitCrossClothSprings.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDUnilateralTetConstraints.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace UE::Chaos::OutfitAsset
{
	namespace Private
	{
		// No vertices group dependency, the spring indices point into the source and target pieces' own collections
		static ::Chaos::Softs::FEmbeddedSpringCrossCollectionFacade MakeSpringFacade(FManagedArrayCollection& CrossClothCollection)
		{
			return ::Chaos::Softs::FEmbeddedSpringCrossCollectionFacade(CrossClothCollection, NAME_None);
		}

		static ::Chaos::Softs::FEmbeddedSpringCrossCollectionFacade MakeSpringFacade(const FManagedArrayCollection& CrossClothCollection)
		{
			return ::Chaos::Softs::FEmbeddedSpringCrossCollectionFacade(CrossClothCollection, NAME_None);
		}

		// Cloth constraint class a spring type maps to, the weighted property names are null for repulsion
		struct FSpringTypeNames
		{
			const FString* ConstraintNameBase;
			const FString* ExtensionStiffness;
			const FString* CompressionStiffness;
			const FString* Damping;
		};

		static FSpringTypeNames GetSpringTypeNames(FOutfitCrossClothSprings::ESpringType Type)
		{
			using namespace ::Chaos::Softs;
			switch (Type)
			{
			case FOutfitCrossClothSprings::ESpringType::VertexSpring:
				return { &FXPBDVertexConstraints::ConstraintNameBase, &FXPBDVertexConstraints::ExtensionStiffnessPropertyName, &FXPBDVertexConstraints::CompressionStiffnessPropertyName, &FXPBDVertexConstraints::DampingPropertyName };
			case FOutfitCrossClothSprings::ESpringType::VertexFaceSpring:
				return { &FXPBDVertexFaceConstraints::ConstraintNameBase, &FXPBDVertexFaceConstraints::ExtensionStiffnessPropertyName, &FXPBDVertexFaceConstraints::CompressionStiffnessPropertyName, &FXPBDVertexFaceConstraints::DampingPropertyName };
			case FOutfitCrossClothSprings::ESpringType::VertexFaceRepulsion:
				return { &FPBDVertexFaceRepulsionConstraints::ConstraintNameBase, nullptr, nullptr, nullptr };
			default:
				checkNoEntry();
				return { &FXPBDVertexConstraints::ConstraintNameBase, nullptr, nullptr, nullptr };
			}
		}

		static bool GetSpringType(const FString& ConstraintSetName, FOutfitCrossClothSprings::ESpringType& OutType)
		{
			using ESpringType = FOutfitCrossClothSprings::ESpringType;
			for (const ESpringType Type : { ESpringType::VertexSpring, ESpringType::VertexFaceSpring, ESpringType::VertexFaceRepulsion })
			{
				if (::Chaos::Softs::FEmbeddedSpringBaseFacade::IsConstraintSetOfType(ConstraintSetName, *GetSpringTypeNames(Type).ConstraintNameBase))
				{
					OutType = Type;
					return true;
				}
			}
			return false;
		}

		static FName MakePropertyKey(const FString& BaseKey, const FString& ConstraintSetName, const FString& ConstraintNameBase)
		{
			return FName(BaseKey + ::Chaos::Softs::FEmbeddedSpringBaseFacade::GetConstraintSetNameSuffix(ConstraintSetName, ConstraintNameBase));
		}

		// Sets sharing a name share their properties, like cloth spring sets do
		static void SetOrAddWeightedProperty(::Chaos::Softs::FCollectionPropertyMutableFacade& Properties, FName Key, const FVector2f& Value)
		{
			const int32 KeyIndex = Properties.GetKeyNameIndex(Key);
			if (KeyIndex == INDEX_NONE)
			{
				Properties.AddWeightedFloatValue(Key, Value);
			}
			else
			{
				Properties.SetWeightedFloatValue(KeyIndex, Value);
			}
		}

		template<typename T>
		static void SetOrAddValue(::Chaos::Softs::FCollectionPropertyMutableFacade& Properties, FName Key, const T& Value)
		{
			const int32 KeyIndex = Properties.GetKeyNameIndex(Key);
			if (KeyIndex == INDEX_NONE)
			{
				Properties.AddValue<T>(Key, Value);
			}
			else
			{
				Properties.SetValue<T>(KeyIndex, Value);
			}
		}

		static void WriteProperties(::Chaos::Softs::FCollectionPropertyMutableFacade& PropertyFacade, FOutfitCrossClothSprings::ESpringType Type, const FString& ConstraintSetName, const FOutfitCrossClothSprings::FSpringSetProperties& Properties)
		{
			using namespace ::Chaos::Softs;
			const FSpringTypeNames Names = GetSpringTypeNames(Type);
			if (Type == FOutfitCrossClothSprings::ESpringType::VertexFaceRepulsion)
			{
				SetOrAddValue(PropertyFacade, FPBDVertexFaceRepulsionConstraints::GetStiffnessPropertyKey(ConstraintSetName), Properties.RepulsionStiffness);
				SetOrAddValue(PropertyFacade, FPBDVertexFaceRepulsionConstraints::GetMaxRepulsionItersPropertyKey(ConstraintSetName), Properties.MaxRepulsionIters);
			}
			else
			{
				SetOrAddWeightedProperty(PropertyFacade, MakePropertyKey(*Names.ExtensionStiffness, ConstraintSetName, *Names.ConstraintNameBase), Properties.ExtensionStiffness);
				SetOrAddWeightedProperty(PropertyFacade, MakePropertyKey(*Names.CompressionStiffness, ConstraintSetName, *Names.ConstraintNameBase), Properties.CompressionStiffness);
				SetOrAddWeightedProperty(PropertyFacade, MakePropertyKey(*Names.Damping, ConstraintSetName, *Names.ConstraintNameBase), Properties.DampingRatio);
			}
		}

		// Same last writer wins rule as WriteProperties, so merging behaves like authoring the sets in merge order
		static void CopyWeightedProperty(const ::Chaos::Softs::FCollectionPropertyConstFacade& InProperties, ::Chaos::Softs::FCollectionPropertyMutableFacade& OutProperties, FName Key)
		{
			int32 InKeyIndex = INDEX_NONE;
			const FVector2f Value = InProperties.GetWeightedFloatValue(Key, 0.f, &InKeyIndex);
			if (InKeyIndex != INDEX_NONE)
			{
				SetOrAddWeightedProperty(OutProperties, Key, Value);
			}
		}

		template<typename T>
		static void CopyValue(const ::Chaos::Softs::FCollectionPropertyConstFacade& InProperties, ::Chaos::Softs::FCollectionPropertyMutableFacade& OutProperties, FName Key)
		{
			int32 InKeyIndex = INDEX_NONE;
			const T Value = InProperties.GetValue<T>(Key, T(0), &InKeyIndex);
			if (InKeyIndex != INDEX_NONE)
			{
				SetOrAddValue(OutProperties, Key, Value);
			}
		}

		static void CopyProperties(const ::Chaos::Softs::FCollectionPropertyConstFacade& InProperties, ::Chaos::Softs::FCollectionPropertyMutableFacade& OutProperties, FOutfitCrossClothSprings::ESpringType Type, const FString& ConstraintSetName)
		{
			using namespace ::Chaos::Softs;
			const FSpringTypeNames Names = GetSpringTypeNames(Type);
			if (Type == FOutfitCrossClothSprings::ESpringType::VertexFaceRepulsion)
			{
				CopyValue<float>(InProperties, OutProperties, FPBDVertexFaceRepulsionConstraints::GetStiffnessPropertyKey(ConstraintSetName));
				CopyValue<int32>(InProperties, OutProperties, FPBDVertexFaceRepulsionConstraints::GetMaxRepulsionItersPropertyKey(ConstraintSetName));
			}
			else
			{
				CopyWeightedProperty(InProperties, OutProperties, MakePropertyKey(*Names.ExtensionStiffness, ConstraintSetName, *Names.ConstraintNameBase));
				CopyWeightedProperty(InProperties, OutProperties, MakePropertyKey(*Names.CompressionStiffness, ConstraintSetName, *Names.ConstraintNameBase));
				CopyWeightedProperty(InProperties, OutProperties, MakePropertyKey(*Names.Damping, ConstraintSetName, *Names.ConstraintNameBase));
			}
		}

		static void WriteScales(const TArrayView<float>& Scales, TConstArrayView<float> InScales)
		{
			for (int32 Index = 0; Index < Scales.Num(); ++Index)
			{
				Scales[Index] = InScales[Index];
			}
		}
	}

	FString FOutfitCrossClothSprings::MakeConstraintSetName(ESpringType Type, const FString& SetName)
	{
		return ::Chaos::Softs::FEmbeddedSpringBaseFacade::MakeConstraintSetName(*Private::GetSpringTypeNames(Type).ConstraintNameBase, SetName.TrimStartAndEnd());
	}

	FName FOutfitCrossClothSprings::MakeEnableKey(ESpringType Type, const FString& ConstraintSetName)
	{
		if (Type == ESpringType::VertexFaceRepulsion)
		{
			return ::Chaos::Softs::FPBDVertexFaceRepulsionConstraints::GetStiffnessPropertyKey(ConstraintSetName);
		}
		const Private::FSpringTypeNames Names = Private::GetSpringTypeNames(Type);
		return Private::MakePropertyKey(*Names.ExtensionStiffness, ConstraintSetName, *Names.ConstraintNameBase);
	}

	int32 FOutfitCrossClothSprings::AddSpringSet(
		const TSharedRef<FManagedArrayCollection>& CrossClothCollection,
		ESpringType Type,
		const FString& SetName,
		const FSpringEndPoints& Source,
		const FSpringEndPoints& Target,
		TConstArrayView<float> RestLengths,
		const FSpringSetProperties& Properties)
	{
		using namespace ::Chaos::Softs;
		const bool bHasScales = Type != ESpringType::VertexFaceRepulsion;
		const FUintVector2 EndPointNumIndices = Type == ESpringType::VertexSpring ? FUintVector2(1, 1) : FUintVector2(1, 3);  // Vertex-face springs and repulsion target a face
		const int32 NumSprings = Source.Indices.Num();
		if (Source.Weights.Num() != NumSprings ||
			Target.Indices.Num() != NumSprings ||
			Target.Weights.Num() != NumSprings ||
			RestLengths.Num() != NumSprings ||
			(bHasScales && (Properties.ExtensionStiffnessScales.Num() != NumSprings || Properties.CompressionStiffnessScales.Num() != NumSprings || Properties.DampingRatioScales.Num() != NumSprings)))
		{
			return INDEX_NONE;
		}

		FEmbeddedSpringCrossCollectionFacade SpringFacade = Private::MakeSpringFacade(*CrossClothCollection);
		SpringFacade.DefineSchema();

		const FString ConstraintSetName = MakeConstraintSetName(Type, SetName);
		FEmbeddedSpringCrossCollectionConstraintFacade ConstraintFacade = SpringFacade.AddGetSpringConstraint();
		ConstraintFacade.Initialize(EndPointNumIndices, Source.Indices, Source.Weights, Target.Indices, Target.Weights, RestLengths, ConstraintSetName);
		ConstraintFacade.SetCollectionGuids(Source.PieceGuid, Target.PieceGuid);
		if (bHasScales)
		{
			Private::WriteScales(ConstraintFacade.GetExtensionStiffnessScale(), Properties.ExtensionStiffnessScales);
			Private::WriteScales(ConstraintFacade.GetCompressionStiffnessScale(), Properties.CompressionStiffnessScales);
			Private::WriteScales(ConstraintFacade.GetDampingRatioScale(), Properties.DampingRatioScales);
		}

		FCollectionPropertyMutableFacade PropertyFacade(CrossClothCollection);
		PropertyFacade.DefineSchema();
		Private::WriteProperties(PropertyFacade, Type, ConstraintSetName, Properties);

		return ConstraintFacade.GetConstraintIndex();
	}

	void FOutfitCrossClothSprings::AppendSpringSets(
		const TSharedRef<const FManagedArrayCollection>& InCrossClothCollection,
		const TArray<FGuid>* PieceGuidsFilter,
		const TSharedRef<FManagedArrayCollection>& OutCrossClothCollection)
	{
		using namespace ::Chaos::Softs;
		const FEmbeddedSpringCrossCollectionFacade InSpringFacade = Private::MakeSpringFacade(*InCrossClothCollection);
		if (!InSpringFacade.IsValid())
		{
			return;
		}

		FEmbeddedSpringCrossCollectionFacade OutSpringFacade = Private::MakeSpringFacade(*OutCrossClothCollection);
		OutSpringFacade.DefineSchema();
		const FCollectionPropertyConstFacade InProperties(InCrossClothCollection);
		FCollectionPropertyMutableFacade OutProperties(OutCrossClothCollection);
		OutProperties.DefineSchema();

		for (int32 InSetIndex = 0; InSetIndex < InSpringFacade.GetNumSpringConstraints(); ++InSetIndex)
		{
			const FEmbeddedSpringCrossCollectionConstraintFacade InConstraintFacade = InSpringFacade.GetSpringConstraintConst(InSetIndex);
			if (PieceGuidsFilter && !(PieceGuidsFilter->Contains(InConstraintFacade.GetSourceCollectionGuid()) && PieceGuidsFilter->Contains(InConstraintFacade.GetTargetCollectionGuid())))
			{
				continue;
			}
			ESpringType Type;
			if (!Private::GetSpringType(InConstraintFacade.GetConstraintName(), Type))
			{
				continue;
			}

			constexpr int32 NoVertexOffset = 0;
			OutSpringFacade.AddGetSpringConstraint().Initialize(InConstraintFacade, NoVertexOffset);
			Private::CopyProperties(InProperties, OutProperties, Type, InConstraintFacade.GetConstraintName());
		}
	}

	int32 FOutfitCrossClothSprings::GetNumSpringSets(const FManagedArrayCollection& CrossClothCollection)
	{
		const ::Chaos::Softs::FEmbeddedSpringCrossCollectionFacade SpringFacade = Private::MakeSpringFacade(CrossClothCollection);
		return SpringFacade.IsValid() ? SpringFacade.GetNumSpringConstraints() : 0;
	}

	void AppendCrossPieceCollections(
		TConstArrayView<TSharedRef<const FManagedArrayCollection>> InCollections,
		const TArray<FGuid>* PieceGuidsFilter,
		TArray<TSharedRef<const FManagedArrayCollection>>& OutCollections)
	{
		while (OutCollections.Num() < InCollections.Num())
		{
			OutCollections.Emplace(MakeShared<FManagedArrayCollection>());
		}
		for (int32 LodIndex = 0; LodIndex < InCollections.Num(); ++LodIndex)
		{
			// Copy on write, the output collections can still be shared with their source
			const TSharedRef<FManagedArrayCollection> OutCollection = MakeShared<FManagedArrayCollection>(*OutCollections[LodIndex]);
			FOutfitCrossClothSprings::AppendSpringSets(InCollections[LodIndex], PieceGuidsFilter, OutCollection);  // Each kind of cross piece data appends itself, and skips an input without any
			OutCollections[LodIndex] = OutCollection;
		}
	}
}

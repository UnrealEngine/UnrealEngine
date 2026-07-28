// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicParameterBagSchema.h"

#include "Algo/AnyOf.h"
#include "EdGraphSchema_K2.h"
#include "SubsonicEventCollection.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"


namespace UE::Subsonic::Editor
{
	namespace ParameterBagSchemaPrivate
	{
		const FProperty* GetContainerLeafProperty(const FProperty* Property)
		{
			if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
			{
				return ArrayProperty->Inner;
			}
			if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
			{
				return SetProperty->ElementProp;
			}
			if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
			{
				return MapProperty->ValueProp;
			}

			return Property;
		}

		// Recurses through the given struct's properties and collects all bindable class types to be surfaced as user-selectable types.
		void CollectBindableObjectClasses(const UStruct* Struct, TSet<const UStruct*>& VisitedStructs, TSet<const UClass*>& OutClasses)
		{
			if (Struct == nullptr)
			{
				return;
			}

			bool bAlreadyVisited = false;
			VisitedStructs.Add(Struct, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				return;
			}

			for (TFieldIterator<FProperty> PropertyIterator(Struct); PropertyIterator; ++PropertyIterator)
			{
				const FProperty* Property = *PropertyIterator;
				if (Property->HasMetaData(TEXT("NoBinding")))
				{
					continue;
				}

				const FProperty* LeafProperty = GetContainerLeafProperty(Property);
				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(LeafProperty))
				{
					const UClass* ObjectClass = ObjectProperty->PropertyClass;
					if (ObjectClass != nullptr && ObjectClass != UObject::StaticClass())
					{
						OutClasses.Add(ObjectClass);
					}
				}
				else if (const FStructProperty* StructProperty = CastField<FStructProperty>(LeafProperty))
				{
					const UScriptStruct* InnerStruct = StructProperty->Struct;
					if (InnerStruct != nullptr && InnerStruct->GetOutermost()->GetName().StartsWith(TEXT("/Script/Subsonic")))
					{
						CollectBindableObjectClasses(InnerStruct, VisitedStructs, OutClasses);
					}
				}
			}
		}

		// Union of object classes declared as bindable properties by every registered Subsonic action and
		// the modifiers reached through their shells. Built once on first use; action structs are compiled
		// types resident for the editor session, so the set is stable.
		const TSet<const UClass*>& GetActionBindableObjectClasses()
		{
			static const TSet<const UClass*> ActionBindableObjectClasses = []()
			{
				TSet<const UClass*> Collected;
				TSet<const UStruct*> VisitedStructs;
				const UStruct* ActionBaseStruct = UE::Subsonic::Core::FSubsonicEventActionBase::StaticStruct();
				for (TObjectIterator<UScriptStruct> StructIterator; StructIterator; ++StructIterator)
				{
					if (StructIterator->IsChildOf(ActionBaseStruct))
					{
						CollectBindableObjectClasses(*StructIterator, VisitedStructs, Collected);
					}
				}
				return Collected;
			}();

			return ActionBindableObjectClasses;
		}
	} // namespace ParameterBagSchemaPrivate

	bool USubsonicParameterBagSchema::IsActionBindableObjectClass(const UClass* CandidateClass)
	{
		if (CandidateClass)
		{
			const TSet<const UClass*>& BindableClasses = ParameterBagSchemaPrivate::GetActionBindableObjectClasses();
			return Algo::AnyOf(BindableClasses, [&CandidateClass](const UClass* DeclaredClass)
			{
				return CandidateClass->IsChildOf(DeclaredClass);
			});
		}

		return false;
	}

	bool USubsonicParameterBagSchema::IsPinTypeAccepted(FEdGraphPinType InPinType, bool bIsChild)
	{
		const FName Category = InPinType.PinCategory;

		// Scalar value types shared by MetaSound inputs and FAudioParameter. PC_Real is a single leaf in
		// the type tree (shown as "Float"); both float and double convert to an FAudioParameter float.
		if (Category == UEdGraphSchema_K2::PC_Boolean
			|| Category == UEdGraphSchema_K2::PC_Int
			|| Category == UEdGraphSchema_K2::PC_Real
			|| Category == UEdGraphSchema_K2::PC_String)
		{
			return true;
		}

		// Object/asset types: the variable type tree groups every object class under one "ObjectTypes"
		// node (UEdGraphSchema_K2::AllObjectTypes); its leaves carry that same category with the class in
		// PinSubCategoryObject. Allow the parent node so it expands, then restrict its leaves to the
		// classes MetaSound registers as object parameters (SoundWave, AudioBus, etc.) or that a registered
		// Subsonic action or modifier declares as a bindable object property.
		if (Category == UEdGraphSchema_K2::AllObjectTypes)
		{
			if (!bIsChild)
			{
				return true;
			}

			const UClass* PinClass = Cast<UClass>(InPinType.PinSubCategoryObject.Get());
			return UE::Subsonic::FGeneratorSourceParameterStore::IsObjectParameterClassSupported(PinClass)
				|| IsActionBindableObjectClass(PinClass);
		}

		return false;
	}

	bool USubsonicParameterBagSchema::SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction>, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const
	{
		return ContainerType == EPinContainerType::None || ContainerType == EPinContainerType::Array || ContainerType == EPinContainerType::Set;
	}
} // namespace UE::Subsonic::Editor

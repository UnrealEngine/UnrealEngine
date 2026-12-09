// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicParameterBagSchema.h"

#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSoundContainer.h"
#include "UObject/Class.h"


namespace UE::Subsonic::Editor
{
	bool USubsonicParameterBagSchema::IsActionBindableObjectClass(const UClass* CandidateClass)
	{
		const USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		return EditorSubsystem != nullptr && EditorSubsystem->IsActionBindableObjectClass(CandidateClass);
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

		// Struct types: the sound container alone, which a binding on a play action's whole container takes (see
		// SoundContainer::IsContainerBound). A struct carries to no MetaSound input, so no other is offered. If an entry names
		// no struct, then it is the parent node, let through so it expands, since the tree also lists Vector, Rotator and
		// Transform at its top level, each naming its struct, which no binding takes.
		if (Category == UEdGraphSchema_K2::PC_Struct)
		{
			const UScriptStruct* PinStruct = Cast<UScriptStruct>(InPinType.PinSubCategoryObject.Get());
			return PinStruct ? PinStruct->IsChildOf(FSoundContainer::StaticStruct()) : !bIsChild;
		}

		return false;
	}

	bool USubsonicParameterBagSchema::SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction>, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const
	{
		// The sound container binds only whole, as one value.
		if (ContainerType == EPinContainerType::None || PinType.PinCategory == UEdGraphSchema_K2::PC_Struct)
		{
			return ContainerType == EPinContainerType::None;
		}

		// An array of a value type or an object, as a MetaSound array input takes, and a set of objects alone, as the
		// concurrency and modulator sets are, since nothing takes a set of values.
		const FName Category = PinType.PinCategory;
		const bool bIsObject = Category == UEdGraphSchema_K2::PC_Object || Category == UEdGraphSchema_K2::PC_SoftObject || Category == UEdGraphSchema_K2::AllObjectTypes;
		return ContainerType == EPinContainerType::Array || (ContainerType == EPinContainerType::Set && bIsObject);
	}
} // namespace UE::Subsonic::Editor

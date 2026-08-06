// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicParameterBagSchema.h"

#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicGeneratorSourceParameterStore.h"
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

		return false;
	}

	bool USubsonicParameterBagSchema::SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction>, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const
	{
		return ContainerType == EPinContainerType::None || ContainerType == EPinContainerType::Array || ContainerType == EPinContainerType::Set;
	}
} // namespace UE::Subsonic::Editor

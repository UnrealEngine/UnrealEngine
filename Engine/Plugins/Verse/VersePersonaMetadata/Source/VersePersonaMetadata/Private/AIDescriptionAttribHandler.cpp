// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIDescriptionAttribHandler.h"

#include "IVerseCustomAttributeHandler.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseStruct.h"

void FAIDescriptionAttribHandler::RegisterHandlerForAttributes()
{
	IVerseCustomAttributeHandler::AttributeHandlers.Add(Verse::Persona::AIDescriptionAttributeName, this);
}

bool FAIDescriptionAttribHandler::ProcessAttribute(const Verse::CAttributeValue& Payload, const Verse::FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	if (Definition.UeProperty)
	{
		UStruct* DeclaredIn = Definition.UeProperty->GetOwnerStruct();
		FString Description;

		const CAttributeClassValue& ClassPayload = static_cast<const CAttributeClassValue&>(Payload);
		const TSharedPtr<CAttributeValue>* DescriptionValuePtr = ClassPayload.Value.Find(Verse::Persona::AIDescriptionFieldName);
		if (DescriptionValuePtr && DescriptionValuePtr->IsValid() && (*DescriptionValuePtr)->Type == EAttributeValueType::String)
		{
			const CAttributeStringValue & StringValue = static_cast<const CAttributeStringValue&>(*DescriptionValuePtr->Get());
			Description = StringValue.Value;
		}
		else
		{
			OutErrorMessages.Add(TEXT("Expected string value"));
			return false;
		}

		if (!Description.IsEmpty())
		{
			if (UVerseClass* VerseClass = Cast<UVerseClass>(DeclaredIn))
			{
				// Module-scoped data can't be sent to the LLM so we don't bother storing the description
				if (!VerseClass->IsVerseModule())
				{
					VerseClass->PropertyMetadata.FindOrAdd(Definition.UeProperty).AIDescription = Description;
				}
			}
			else if (UVerseStruct* VerseStruct = Cast<UVerseStruct>(DeclaredIn))
			{
				VerseStruct->PropertyMetadata.FindOrAdd(Definition.UeProperty).AIDescription = Description;
			}
		}
	}

	return true;
}

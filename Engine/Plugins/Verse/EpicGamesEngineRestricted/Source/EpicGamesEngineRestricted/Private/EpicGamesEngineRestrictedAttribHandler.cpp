// Copyright Epic Games, Inc. All Rights Reserved.

#include "EpicGamesEngineRestrictedAttribHandler.h"

#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

// Replication internal attributes
static const FString Attribute_Replicated(TEXT("replicated_attribute"));
static const FName Payload_ReplicationArgs(TEXT("ReplicationArgs"));
static const FString MetaData_RepNotify(TEXT("RepNotify"));
 
namespace AttribHandlerInternal
{
	static FString GetRepNotifyMethodForVar(const FProperty* Property)
	{
		FString VerseName = Verse::Names::UEPropToVerseName(Property->GetFName());
		return FString::Printf(TEXT("OnRep_%s"), *VerseName);
	}
}

void FEpicGamesEngineRestrictedAttribHandler::RegisterHandlerForAttributes()
{
	// Note that even though meta attributes are a no-op in non-editor (i.e. server) builds, we still want to process them, since the compiler will still emit the task
	IVerseCustomAttributeHandler::AttributeHandlers.Add(*Attribute_Replicated, this);
}

bool FEpicGamesEngineRestrictedAttribHandler::ProcessAttribute(const CAttributeValue& Payload, const FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	if (Payload.Type == EAttributeValueType::Class)
	{
		const CAttributeClassValue& ClassPayload = static_cast<const CAttributeClassValue&>(Payload);
		if (ClassPayload.ClassType->TypeName == Attribute_Replicated)
		{
			const TSharedPtr<CAttributeValue>& ReplicationArgs = *ClassPayload.Value.Find(Payload_ReplicationArgs);
			FStringView PayloadView = static_cast<CAttributeStringValue&>(*ReplicationArgs).Value;

			if (const UClass* OwnerClass = Definition.UeProperty->GetOwnerClass())
			{
				if (OwnerClass->HasAnyClassFlags(CLASS_ReplicationDataIsSetUp))
				{
					OutErrorMessages.Add(TEXT("Attributes are modifying replication data after it has already been setup"));
				}
			}

			Definition.UeProperty->SetPropertyFlags(CPF_Net);

			int32 RepNotifyIndex = PayloadView.Find(MetaData_RepNotify);

			if (RepNotifyIndex != INDEX_NONE)
			{
				int32 EqIndex;
				FName RepNotifyMethod;

				PayloadView = PayloadView.RightChop(RepNotifyIndex + MetaData_RepNotify.Len());

				if (PayloadView.FindChar(TEXT('='), EqIndex))
				{
					RepNotifyMethod = FName(PayloadView.RightChop(EqIndex + 1));
				}
				else
				{
					RepNotifyMethod = FName(AttribHandlerInternal::GetRepNotifyMethodForVar(Definition.UeProperty));
				}

				bool RepNotifyFound = false;
				if (UVerseClass* OwnerClass = Definition.UeProperty->GetOwner<UVerseClass>())
				{
					if (FName* UEName = OwnerClass->DisplayNameToUENameFunctionMap.Find(RepNotifyMethod))
					{
						if (UFunction* Func = OwnerClass->FindFunctionByName(*UEName))
						{
							Definition.UeProperty->RepNotifyFunc = Func->GetFName();
							RepNotifyFound = true;
						}
					}
				}

				if (RepNotifyFound == false)
				{
					OutErrorMessages.Add(TEXT("Replicated property was marked with RepNotify, but RepNotify method was not found."));
					return false;
				}
			}

			return true;
		}
	}

	OutErrorMessages.Add(TEXT("Unhandled attribute type"));
	return false;
}

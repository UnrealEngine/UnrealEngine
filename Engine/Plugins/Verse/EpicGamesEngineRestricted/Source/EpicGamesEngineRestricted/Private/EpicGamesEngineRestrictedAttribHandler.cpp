// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EpicGamesEngineRestrictedAttribHandler.h"

#include "Net/Core/GroupedRepNotify.h"
#include "String/ParseTokens.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "ULangUEUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

// Replication internal attributes
static const FString Attribute_Replicated(TEXT("replicated_attribute"));
static const FName Payload_ReplicationArgs(TEXT("ReplicationArgs"));
static const FString MetaData_RepNotify(TEXT("RepNotify"));
static const FString MetaData_GroupedRepNotify(TEXT("GroupedRepNotify"));
 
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

			// ReplicationArgs is a comma separated list of Key or Key=Value arguments.
			const int32 NumErrorsBeforeParsing = OutErrorMessages.Num();
			bool bNamedNotifyMethod = false;
			bool bGroupedRepNotify = false;
			FStringView RepNotifyMethodName;
			UE::String::ParseTokens(PayloadView, TEXT(','), [&OutErrorMessages, &bNamedNotifyMethod, &bGroupedRepNotify, &RepNotifyMethodName](FStringView Argument)
			{
				FStringView Key = Argument;
				FStringView Value;
				int32 EqIndex;
				const bool bHasValue = Argument.FindChar(TEXT('='), EqIndex);
				if (bHasValue)
				{
					Key = Argument.Left(EqIndex).TrimStartAndEnd();
					Value = Argument.RightChop(EqIndex + 1).TrimStartAndEnd();
				}

				const bool bIsRepNotify = Key.Equals(MetaData_RepNotify);
				const bool bIsGroupedRepNotify = Key.Equals(MetaData_GroupedRepNotify);
				if (!bIsRepNotify && !bIsGroupedRepNotify)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Unknown replication argument '%.*s'."), Argument.Len(), Argument.GetData()));
				}
				else if (bNamedNotifyMethod)
				{
					OutErrorMessages.Add(TEXT("Replicated property can only name one RepNotify or GroupedRepNotify method."));
				}
				else if ((bIsGroupedRepNotify || bHasValue) && Value.IsEmpty())
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Replicated property was marked with %.*s, but does not name its method (%.*s=Method)."), Key.Len(), Key.GetData(), Key.Len(), Key.GetData()));
				}
				else
				{
					bNamedNotifyMethod = true;
					bGroupedRepNotify = bIsGroupedRepNotify;
					RepNotifyMethodName = Value;
				}
			}, UE::String::EParseTokensOptions::Trim | UE::String::EParseTokensOptions::SkipEmpty);

			if (OutErrorMessages.Num() > NumErrorsBeforeParsing)
			{
				return false;
			}

			if (bNamedNotifyMethod)
			{
				const FName RepNotifyMethod = RepNotifyMethodName.IsEmpty() ? FName(AttribHandlerInternal::GetRepNotifyMethodForVar(Definition.UeProperty)) : FName(RepNotifyMethodName);

				UFunction* RepNotifyFunc = nullptr;
				if (UVerseClass* OwnerClass = Definition.UeProperty->GetOwner<UVerseClass>())
				{
					OwnerClass->ForEachClassInHierarchy([OwnerClass, &RepNotifyMethod, &RepNotifyFunc](const UVerseClass* Class)
					{
						if (const FName* UEName = Class->DisplayNameToUENameFunctionMap.Find(RepNotifyMethod))
						{
							RepNotifyFunc = OwnerClass->FindFunctionByName(*UEName);
						}
						return RepNotifyFunc == nullptr;
					});

					// A grouped RepNotify is native, possibly on a non-Verse super class that the walk stops at, whose functions are not in any display name map and are named as declared.
					// Regular RepNotify signatures are not validated, so they don't fall back to native functions.
					if (RepNotifyFunc == nullptr && bGroupedRepNotify)
					{
						RepNotifyFunc = OwnerClass->FindFunctionByName(RepNotifyMethod);
					}
				}

#if WITH_VERSE_VM
				// TODO(SOL-10474): VerseVM creates no UFunction for a method that takes a struct parameter (see VClass::MaybeCreateUFunctionForCallee), so a RepNotify that takes the property's previous value cannot be resolved there and the property replicates without it. Acceptable while VerseVM does not run on clients. Remove this skip once VerseVM can call such a method.
				if (RepNotifyFunc == nullptr && !bGroupedRepNotify)
				{
					return true;
				}
#endif // WITH_VERSE_VM

				if (RepNotifyFunc == nullptr)
				{
					OutErrorMessages.Add(FString::Printf(TEXT("Replicated property was marked with %s, but its method %s was not found."), bGroupedRepNotify ? *MetaData_GroupedRepNotify : *MetaData_RepNotify, *RepNotifyMethod.ToString()));
					return false;
				}

				if (bGroupedRepNotify)
				{
					if (!UE::Net::IsValidGroupedRepNotify(RepNotifyFunc))
					{
						OutErrorMessages.Add(TEXT("Replicated property was marked with GroupedRepNotify, but the RepNotify method does not take a single FGroupedRepNotifyInfo parameter."));
						return false;
					}
					Definition.UeProperty->SetPropertyFlags(CPF_GroupedRepNotify);
				}

				Definition.UeProperty->SetRepNotifyFunc(RepNotifyFunc->GetFName());
			}

			return true;
		}
	}

	OutErrorMessages.Add(TEXT("Unhandled attribute type"));
	return false;
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMCustomAttributeHandler.h"

namespace Verse
{

CAttributeValue::CAttributeValue(EAttributeValueType InType)
	: Type(InType)
{
}

FString CAttributeValue::GetName() const
{
	checkf(false, TEXT("Attempt to get attribute value name from a type that doesn't support it"));
	return {};
}

CAttributeLogicValue::CAttributeLogicValue(bool InValue)
	: CAttributeValue(EAttributeValueType::Logic)
	, Value(InValue)
{
}

TOptional<FString> CAttributeLogicValue::ToString() const
{
	return FString(Value ? "true" : "false");
}

CAttributeIntValue::CAttributeIntValue(int64 InValue)
	: CAttributeValue(EAttributeValueType::Int)
	, Value(InValue)
{
}

TOptional<FString> CAttributeIntValue::ToString() const
{
	return FString::Printf(TEXT("%lld"), Value);
}

CAttributeFloatValue::CAttributeFloatValue(double InValue)
	: CAttributeValue(EAttributeValueType::Float)
	, Value(InValue)
{
}

TOptional<FString> CAttributeFloatValue::ToString() const
{
	return FString::Printf(TEXT("%lf"), Value);
}

CAttributeTypeValue::CAttributeTypeValue()
	: CAttributeValue(EAttributeValueType::Type)
{
}

FString CAttributeTypeValue::GetName() const
{
	return TypeName;
}

TOptional<FString> CAttributeTypeValue::ToString() const
{
	return {};
}

CAttributeClassValue::CAttributeClassValue()
	: CAttributeValue(EAttributeValueType::Class)
{
}

FString CAttributeClassValue::GetName() const
{
	return ClassType->TypeName;
}

TOptional<FString> CAttributeClassValue::ToString() const
{
	// These attributes should have at most one field, which is a string.
	if (Value.Num() != 1)
	{
		return {};
	}

	const CAttributeValueMap::ElementType& Pair = *Value.begin();
	if (Pair.Value->Type != EAttributeValueType::String)
	{
		return {};
	}
	return static_cast<CAttributeStringValue&>(*Pair.Value).Value;
}

CAttributeArrayValue::CAttributeArrayValue()
	: CAttributeValue(EAttributeValueType::Array)
{
}

TOptional<FString> CAttributeArrayValue::ToString() const
{
	return {};
}

CAttributeStringValue::CAttributeStringValue(FString InValue)
	: CAttributeValue(EAttributeValueType::String)
	, Value(InValue)
{
}

TOptional<FString> CAttributeStringValue::ToString() const
{
	return Value;
}

TMap<FName, ICustomAttributeHandler*> ICustomAttributeHandler::AttributeHandlers;

ICustomAttributeHandler::~ICustomAttributeHandler()
{
	TArray<FName> KeysToRemove;

	// Can't modify a TMap while iterating, so save off the keys that we handle...
	for (auto& MapIt : AttributeHandlers)
	{
		if (MapIt.Value == this)
		{
			KeysToRemove.Add(MapIt.Key);
		}
	}

	// ...and then remove them after
	for (FName KeyIt : KeysToRemove)
	{
		AttributeHandlers.Remove(KeyIt);
	}
}

ICustomAttributeHandler* ICustomAttributeHandler::FindHandlerForAttribute(const FName AttributeName)
{
	ICustomAttributeHandler** Handler = AttributeHandlers.Find(AttributeName);
	if (Handler)
	{
		return *Handler;
	}

	return nullptr;
}

bool ICustomAttributeHandler::ProcessAttribute(const CAttributeValue& Payload, const FClassDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	OutErrorMessages.Add(TEXT("ProcessAttribute is unimplemented"));
	return false;
}

bool ICustomAttributeHandler::ProcessAttribute(const CAttributeValue& Payload, const FDataDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	OutErrorMessages.Add(TEXT("ProcessAttribute is unimplemented"));
	return false;
}

bool ICustomAttributeHandler::ProcessAttribute(const CAttributeValue& Payload, const FFunctionDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	OutErrorMessages.Add(TEXT("ProcessAttribute is unimplemented"));
	return false;
}

bool ICustomAttributeHandler::ProcessAttribute(const CAttributeValue& Payload, const FEnumDefinition& Definition, TArray<FString>& OutErrorMessages)
{
	OutErrorMessages.Add(TEXT("ProcessAttribute is unimplemented"));
	return false;
}

} // namespace Verse
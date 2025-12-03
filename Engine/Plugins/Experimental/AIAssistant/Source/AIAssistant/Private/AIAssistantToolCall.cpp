// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantToolCall.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/EngineTypes.h"
#include "Modules/ModuleManager.h"
#include "JsonDomBuilder.h"
#include "Async/Async.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/FieldIterator.h"
#include "JsonSchema/JsonSchemaGenerator.h"

#define LOCTEXT_NAMESPACE "FObjectFunctionToolCall"

PRAGMA_DISABLE_DEPRECATION_WARNINGS

using namespace UE::AIAssistant;

//
// Internal
//

namespace
{
	TSharedPtr<FJsonObject> JsonStringToJsonObject(const FString& JsonString)
	{
		if (!JsonString.IsEmpty())
		{
			const TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JsonString);
			TSharedPtr<FJsonObject> JsonObject;
			if (FJsonSerializer::Deserialize(JsonReader, JsonObject))
			{
				return JsonObject;
			}
		}
		
		return nullptr;			
	}
	
	TSharedPtr<FJsonObject> FunctionInputParamsJsonToJsonObject(
		const FObjectFunctionToolCall::FFunctionInputParamsJson& FunctionInputParamsJson)
	{
		if (FunctionInputParamsJson.IsType<TSharedPtr<FJsonObject>>())
		{
			return FunctionInputParamsJson.Get<TSharedPtr<FJsonObject>>();
		}
		else
		{
			return JsonStringToJsonObject(FunctionInputParamsJson.Get<FString>());
		}
	}
	
	UWorld* GetWorld()
	{
		if (GEngine)
		{
			for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
			{
				if (WorldContext.WorldType == EWorldType::Game || WorldContext.WorldType == EWorldType::PIE)
				{
					return WorldContext.World();
				}
			}
		}
		
		return nullptr;
	}
	
	void MaybeSetWorldContextPropertyInFrameMemory(const UFunction* Function, uint8* FrameMemory)
	{
		const FName WorldContextKey(TEXT("WorldContext"));
		const FName WorldContextParamName = 
			Function->HasMetaData(WorldContextKey) ?
			FName(*Function->GetMetaData(WorldContextKey)) :
			FName(TEXT("WorldContextObject"));
		
		if (FProperty* WorldContextProperty = Function->FindPropertyByName(WorldContextParamName))
		{
			UWorld* World = GetWorld();
			FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(WorldContextProperty);
			if (ObjectProperty && World)
			{
				ObjectProperty->SetObjectPropertyValue_InContainer(FrameMemory, World);
			}
		}
	}
}

//
// AI::AIAssistant::FObjectFunctionToolCall
//

/*static*/ void FObjectFunctionToolCall::Initialize()
{
	FModuleManager::Get().LoadModuleChecked(TEXT("JsonUtilitiesEditor"));
}

FObjectFunctionToolCall::FObjectFunctionToolCall(TNotNull<UObject*> InInstanceObject, TNotNull<UFunction*> InFunction) :
	InstanceObject(InInstanceObject), 
	Function(InFunction)
{
}

FObjectFunctionToolCall::FToolCallResult FObjectFunctionToolCall::Execute(const FFunctionInputParamsJson& FunctionInputParamsJson) const
{
	// Get incoming function params JSON object.
	const TSharedPtr<FJsonObject> FunctionInputParamsJsonObject = 
		FunctionInputParamsJsonToJsonObject(FunctionInputParamsJson);
	
	// Allocate the frame memory.
	uint8* FrameMemory;
	{
		// Invoke must use properties size, because it's allocating locals for e.g. script functions.
		const int32 FrameSize = Function->PropertiesSize; 
		FrameMemory = static_cast<uint8*>(FMemory_Alloca_Aligned(FrameSize, Function->GetMinAlignment()));
		FMemory::Memzero(FrameMemory, FrameSize);
	}
	
	// We need to manually allocate each property in the frame memory.
	for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		if (const FProperty* ParameterProp = *It;
			!ParameterProp->HasAnyPropertyFlags(CPF_ZeroConstructor))
		{
			ParameterProp->InitializeValue_InContainer(FrameMemory);
		}
	}

	// When we exit, we need to manually destroy each property in the frame memory.
	ON_SCOPE_EXIT
	{
		// Invoke will destroy locals, but caller owns parameters. This should also destroy the result parameter.
		for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		{
			It->DestroyValue_InContainer(FrameMemory);
		}
	};

	// Copy the function input params memory into the function's frame memory.
	if (FunctionInputParamsJsonObject)
	{
		const bool bDidConvertObjectToUStruct = FJsonObjectConverter::JsonObjectToUStruct(FunctionInputParamsJsonObject.ToSharedRef(), Function, 
			FrameMemory);
		check(bDidConvertObjectToUStruct);
		if (!bDidConvertObjectToUStruct)
		{
			static const FText ErrorString = LOCTEXT("JsonObjectToUStructFailed", "Could not convert input params JSON object to a UStruct.");
			return MakeError(ErrorString);
		}
	}
	
	// In case this is a Blueprint function that has a world context object parameter, 
	// give that parameter (in the frame memory) the World.
	MaybeSetWorldContextPropertyInFrameMemory(Function, FrameMemory);

	// Invoke function.
	FFrame StackFrame(InstanceObject, Function, FrameMemory, nullptr, Function->ChildProperties);
	const bool bHasReturnParam = (Function->ReturnValueOffset != MAX_uint16);
	uint8* ReturnValueAddress = (bHasReturnParam ? (FrameMemory + Function->ReturnValueOffset) : nullptr);
	Function->Invoke(InstanceObject, StackFrame, ReturnValueAddress);
	
	// Get the return value, if we have one.
	TSharedPtr<FJsonObject> ReturnJsonObject; 
	if (FProperty* ReturnProperty = Function->GetReturnProperty())
	{
		if (const TSharedPtr<FJsonValue> ReturnJsonValue = FJsonObjectConverter::UPropertyToJsonValue(ReturnProperty, ReturnValueAddress);
			ReturnJsonValue->Type == EJson::Object)
		{
			// If value is an object, return it.
			ReturnJsonObject = ReturnJsonValue->AsObject();
		}
		else
		{
			// If value is not an object, return it inside an object.
			ReturnJsonObject = MakeShared<FJsonObject>();
			ReturnJsonObject->SetField(TEXT("returnValue"), ReturnJsonValue);
		}
	}

	return MakeValue(ReturnJsonObject);
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE

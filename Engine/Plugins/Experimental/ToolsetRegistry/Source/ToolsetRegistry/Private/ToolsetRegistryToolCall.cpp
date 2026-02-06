// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistryToolCall.h"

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

PRAGMA_DISABLE_DEPRECATION_WARNINGS

namespace UE::ToolsetRegistry
{
	namespace
	{
		TSharedRef<FJsonObject> JsonStringToValidJsonObject(const FString& JsonString)
		{
			if (!JsonString.IsEmpty())
			{
				const TSharedRef<TJsonReader<>> JsonReader =
					TJsonReaderFactory<>::Create(JsonString);
				TSharedPtr<FJsonObject> JsonObject;
				if (FJsonSerializer::Deserialize(JsonReader, JsonObject))
				{
					return JsonObject.ToSharedRef();
				}
			}

			return MakeShared<FJsonObject>();
		}

		FString JsonObjectToString(const TSharedRef<FJsonObject>& JsonObject)
		{
			FString JsonString;
			TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&JsonString);
			FJsonSerializer::Serialize(JsonObject, JsonWriter);

			return JsonString;
		}

		TSharedRef<FJsonObject> FunctionInputParamsJsonToValidJsonObject(
			const TOptional<FObjectFunctionToolCall::FFunctionInputParamsJson>&
				FunctionInputParamsJson)
		{
			if (FunctionInputParamsJson.IsSet())
			{
				if (FunctionInputParamsJson->IsType<TSharedPtr<FJsonObject>>())
				{
					// Return a copy of the JSON object, since it may be altered, and we 
					// don't want to alter the original.
					const TSharedPtr<FJsonObject> OriginalJsonObject =
						FunctionInputParamsJson->Get<TSharedPtr<FJsonObject>>();
					return OriginalJsonObject
						? MakeShared<FJsonObject>(*OriginalJsonObject)
						: MakeShared<FJsonObject>();
				}
				else
				{
					return JsonStringToValidJsonObject(FunctionInputParamsJson->Get<FString>());
				}
			}

			return MakeShared<FJsonObject>();
		}

		UWorld* GetWorld()
		{
			if (GEngine)
			{
				for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
				{
					if (WorldContext.WorldType == EWorldType::Game ||
						WorldContext.WorldType == EWorldType::PIE)
					{
						return WorldContext.World();
					}
				}
			}

			return nullptr;
		}

		void MaybeSetWorldContextPropertyInFrameMemory(const UFunction* Function,
			uint8* FrameMemory)
		{
			const FName WorldContextKey(TEXT("WorldContext"));
			const FName WorldContextParamName =
				Function->HasMetaData(WorldContextKey) ?
				FName(*Function->GetMetaData(WorldContextKey)) :
				FName(TEXT("WorldContextObject"));

			if (FProperty* WorldContextProperty =
				Function->FindPropertyByName(WorldContextParamName))
			{
				UWorld* World = GetWorld();
				FObjectPropertyBase* ObjectProperty =
					CastField<FObjectPropertyBase>(WorldContextProperty);
				if (ObjectProperty && World)
				{
					ObjectProperty->SetObjectPropertyValue_InContainer(FrameMemory, World);
				}
			}
		}

		/**
		  * Checks whether all the input parameters required by the function schema JSON are
		  * provided in the function input params JSON.
		  * @param FunctionDebugName Name of function, for debugging and error messages.
		  * @param FunctionInputParamsJsonObject The JSON option containing the function call
		  *     params.
		  * @param FunctionSchemaInputSchemaJsonObject The 'inputSchema' sub-JSON in the main
		  *     function schema JSON.
		  *	@param OutErrorString Output error string if a required param is missing, empty
		  *     otherwise.
		  *	@return Whether required params are all supplied.
		  */
		bool AreAllRequiredFunctionInputParamsProvided(
			const FString& FunctionDebugName,
			const TSharedRef<FJsonObject>& FunctionInputParamsJsonObject,
			const TSharedRef<FJsonObject>& FunctionSchemaInputSchemaJsonObject,
			FString* OutErrorString = nullptr)
		{
			// For each required param name, make sure we have a field for it in the function 
			// input params.
			{
				TArray<FString> RequiredParamNames;
				FunctionSchemaInputSchemaJsonObject->TryGetStringArrayField(
					TEXT("required"), RequiredParamNames);

				if (!RequiredParamNames.IsEmpty() &&
					FunctionInputParamsJsonObject->Values.IsEmpty())
				{
					// Caller error. Missing but expected params in incoming function 
					// input params JSON. 
					if (OutErrorString)
					{
						*OutErrorString = FString::Printf(TEXT(
							"Function \"%s\", "
							"input params are required by the function input schema Json, "
							"but incoming function input params Json is empty.\n"
							"Function schema Json -\n"
							"%s"),
							*FunctionDebugName,
							*JsonObjectToString(FunctionSchemaInputSchemaJsonObject));
					}

					return false;
				}

				for (const FString& RequiredParamName : RequiredParamNames)
				{
					if (!FunctionInputParamsJsonObject->HasField(*RequiredParamName))
					{
						// Caller error. A missing but expected param in incoming function 
						// input params JSON.
						if (OutErrorString)
						{
							*OutErrorString = FString::Printf(TEXT(
								"Function \"%s\", "
								"input param \"%s\" is required by the function input schema "
								"Json, but is missing from the incoming function input params "
								"Json.\n"
								"Function schema Json -\n"
								"%s\n"
								"Function input params Json -\n"
								"%s"),
								*FunctionDebugName,
								*RequiredParamName,
								*JsonObjectToString(FunctionSchemaInputSchemaJsonObject),
								*JsonObjectToString(FunctionInputParamsJsonObject));
						}

						return false;
					}
				}
			}

			return true;
		}

		/**
		  * For each input schema property, if we don't have a field for it in the
		  * function input params, then add it to the function input params, and
		  * give it the same value as the default value of the corresponding function
		  * input schema property.
		  * (Note - Checked that we have all the required params first, so we know those
		  * will all be in the function input params JSON. Then this ends up only handling
		  * params that are both non-required and missing from the function input param
		  * JSON. To apply default values, we need a 'default' value to exist for each
		  * corresponding param object in the function input schema.)
		  * @param FunctionDebugName Name of the function, used for error message if needed.
		  * @param FunctionInputParamsJsonObject The JSON object containing the function call
		  *     params.
		  * @param FunctionSchemaInputSchemaJsonObject The 'inputSchema' sub-JSON in the main
		  *     function schema JSON.
		  * @param OutErrorString Error message, if function fails.
		  * @return Whether this function could provide defaults for all missing function input params.
		 */
		bool ProvideDefaultsForMissingFunctionInputParams(
			const FString& FunctionDebugName,
			const TSharedRef<FJsonObject>& FunctionInputParamsJsonObject,
			const TSharedRef<FJsonObject>& FunctionSchemaInputSchemaJsonObject,
			FString* OutErrorString = nullptr)
		{
			if (const TSharedPtr<FJsonObject>* InputPropertiesJsonObject;
				FunctionSchemaInputSchemaJsonObject->TryGetObjectField(
					TEXT("properties"), InputPropertiesJsonObject))
			{
				for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair :
					(*InputPropertiesJsonObject)->Values)
				{
					const FString& InputParamPropertyName = Pair.Key;

					const TSharedPtr<FJsonObject>& InputPropertyJsonObject =
						Pair.Value->AsObject();
					if (!InputPropertyJsonObject)
					{
						// Caller error. Missing but expected Json for an input param 
						// in incoming function input params JSON. 
						if (OutErrorString)
						{
							*OutErrorString = FString::Printf(TEXT(
								"Function \"%s\", "
								"input param \"%s\" has no Json object field in input params.\n"
								"Function input params Json -\n"
								"%s"),
								*FunctionDebugName,
								*InputParamPropertyName,
								*JsonObjectToString(FunctionInputParamsJsonObject));
						}

						return false;
					}

					if (!FunctionInputParamsJsonObject->HasField(*InputParamPropertyName))
					{
						const TSharedPtr<FJsonValue> InputPropertyDefaultJsonValue =
							InputPropertyJsonObject->TryGetField(TEXT("default"));

						if (!InputPropertyDefaultJsonValue)
						{
							// Caller error. Missing but expected Json for an input param's 
							// default in incoming function input params JSON. 
							if (OutErrorString)
							{
								*OutErrorString = FString::Printf(TEXT(
									"Function \"%s\", "
									"input param \"%s\" needs a default value."
									"Function input params Json -\n"
									"%s"),
									*FunctionDebugName,
									*InputParamPropertyName,
									*JsonObjectToString(FunctionInputParamsJsonObject));
							}

							return false;
						}

						FunctionInputParamsJsonObject->SetField(*InputParamPropertyName,
							InputPropertyDefaultJsonValue);
					}
				}
			}

			return true;
		}
	}

	//
	// UE::ToolsetRegistry::FObjectFunctionToolCall
	//

	/*static*/ void FObjectFunctionToolCall::Initialize()
	{
		FModuleManager::Get().LoadModuleChecked(TEXT("JsonUtilitiesEditor"));
	}

	FObjectFunctionToolCall::FObjectFunctionToolCall(
		TNotNull<UObject*> InInstanceObject, TNotNull<UFunction*> InFunction) :
		InstanceObject(InInstanceObject),
		Function(InFunction)
	{
		FunctionSchemaJsonObject = FJsonSchemaGenerator::UStructToJsonSchemaObject(Function);
		check(FunctionSchemaJsonObject);
	}

	/*static*/ FObjectFunctionToolCall FObjectFunctionToolCall::ConstructWithNamedClassFunction(
		TNotNull<UObject*> InInstanceObject, const FName& InFunctionName)
	{
		check(!InFunctionName.IsNone());

		UFunction* Function = InInstanceObject->GetClass()->FindFunctionByName(InFunctionName);
		check(Function);

		return FObjectFunctionToolCall(InInstanceObject, Function);
	}

	FObjectFunctionToolCall::FToolCallResult FObjectFunctionToolCall::Execute(
		const TOptional<FFunctionInputParamsJson>& FunctionInputParamsJson) const
	{
		// Get function input params JSON as a JSON object.
		TSharedPtr<FJsonObject> FunctionInputParamsJsonObject;
		if (const TValueOrError<const TSharedRef<FJsonObject>, const FString> JsonObjectOrError =
			BuildValidFunctionInputParamsJsonObject(FunctionInputParamsJson);
			JsonObjectOrError.HasError())
		{
			return MakeError(JsonObjectOrError.GetError());
		}
		else
		{
			FunctionInputParamsJsonObject = JsonObjectOrError.GetValue();
		}

		// Allocate the frame memory.
		uint8* FrameMemory;
		{
			// Invoke must use properties size, because it's allocating locals, 
			// i.e. for script functions.
			const int32 FrameSize = Function->PropertiesSize;
			FrameMemory = static_cast<uint8*>(FMemory_Alloca_Aligned(FrameSize,
				Function->GetMinAlignment()));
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
			// Invoke will destroy locals, but caller owns parameters. This should also 
			// destroy the result parameter.
			for (TFieldIterator<FProperty> It(Function);
				It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
			{
				It->DestroyValue_InContainer(FrameMemory);
			}
		};

		// Copy the function input params memory into the function's frame memory.
		if (!FJsonObjectConverter::JsonObjectToUStruct(
			FunctionInputParamsJsonObject.ToSharedRef(), Function, FrameMemory))
		{
			// Caller error. Ill-formed incoming function input params JSON. 
			return MakeError(FString::Printf(TEXT(
				"Function \"%s\", "
				"could not convert incoming function input params Json to a UStruct. "
				"Incoming function input params Json may be incorrect or contain unsupported "
				"types.\n"
				"Function input params Json -\n"
				"%s"),
				*Function->GetName(),
				*JsonObjectToString(FunctionInputParamsJsonObject.ToSharedRef())));
		}

		// In case this is a Blueprint function that has a world context object parameter, 
		// give that parameter (in the frame memory) the World.
		MaybeSetWorldContextPropertyInFrameMemory(Function, FrameMemory);

		// Invoke function.
		// TODO: A lot of this logic is duplicated from ScriptCore and should be ported to use existing function invocation logic.
		FFrame StackFrame(InstanceObject, Function, FrameMemory, nullptr,
			Function->ChildProperties);

		// If the function has out parameters, fill the stack frame's out parameter info with the info for those params 
		if (Function->HasAnyFunctionFlags(FUNC_HasOutParms))
		{
			FOutParmRec** LastOut = &StackFrame.OutParms;
			for (FProperty* Property = (FProperty*)(Function->ChildProperties); Property && (Property->PropertyFlags & (CPF_Parm)) == CPF_Parm; Property = (FProperty*)Property->Next)
			{
				// this is used for optional parameters - the destination address for out parameter values is the address of the calling function
				// so we'll need to know which address to use if we need to evaluate the default parm value expression located in the new function's
				// bytecode
				if (Property->HasAnyPropertyFlags(CPF_OutParm))
				{
					CA_SUPPRESS(6263)
					FOutParmRec* Out = (FOutParmRec*)FMemory_Alloca(sizeof(FOutParmRec));
					// set the address and property in the out param info
					// note that since C++ doesn't support "optional out" we can ignore that here
					Out->PropAddr = Property->ContainerPtrToValuePtr<uint8>(FrameMemory);
					Out->Property = Property;

					// add the new out param info to the stack frame's linked list
					if (*LastOut)
					{
						(*LastOut)->NextOutParm = Out;
						LastOut = &(*LastOut)->NextOutParm;
					}
					else
					{
						*LastOut = Out;
					}
				}
			}

			// set the next pointer of the last item to NULL to mark the end of the list
			if (*LastOut)
			{
				(*LastOut)->NextOutParm = NULL;
			}
		}

		const bool bHasReturnParam = (Function->ReturnValueOffset != MAX_uint16);
		uint8* ReturnValueAddress = (bHasReturnParam ?
			(FrameMemory + Function->ReturnValueOffset) : nullptr);
		Function->Invoke(InstanceObject, StackFrame, ReturnValueAddress);

		// Get the return value, if we have one.
		TSharedPtr<FJsonObject> ReturnJsonObject;
		if (FProperty* ReturnProperty = Function->GetReturnProperty())
		{
			const TSharedPtr<FJsonValue> ReturnJsonValue =
				FJsonObjectConverter::UPropertyToJsonValue(ReturnProperty, ReturnValueAddress);
			if (!ReturnJsonValue)
			{
				// Caller error. Unsupported return value type. 
				return MakeError(FString::Printf(TEXT(
					"Function \"%s\", "
					"could not convert function return value to Json value. "
					"Function return value type (%s) may be unsupported."),
					*Function->GetName(),
					*ReturnProperty->GetClass()->GetName()));
			}

			if (ReturnJsonValue->Type == EJson::Object)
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
		else
		{
			// If the return value is void, declare the returnValue type as "null".
			ReturnJsonObject = MakeShared<FJsonObject>();
			ReturnJsonObject->SetStringField(FString("returnValue"), FString("null"));
		}

		return MakeValue(ReturnJsonObject);
	}

	TValueOrError<const TSharedRef<FJsonObject>, const FString>
		FObjectFunctionToolCall::BuildValidFunctionInputParamsJsonObject(
			const TOptional<FFunctionInputParamsJson>& FunctionInputParamsJson) const
	{
		// Get incoming function params as JSON object.
		const TSharedRef<FJsonObject> FunctionInputParamsJsonObject =
			FunctionInputParamsJsonToValidJsonObject(FunctionInputParamsJson);

		// With function schema JSON -
		// (1) Validate the function input JSON against the function schema's input schema JSON.
		// (2) Set any missing params in the function input params JSON to the defaults from 
		//		function schema's input schema JSON.
		if (const TSharedPtr<FJsonObject>* FunctionSchemaInputSchemaJsonObjectPtr;
			FunctionSchemaJsonObject->TryGetObjectField(
				TEXT("inputSchema"), FunctionSchemaInputSchemaJsonObjectPtr))
		{
			// TODO - We should ultimately be fully validating the function input params JSON 
			// against the function schema's input schema JSON instead of this. This isn't 
			// validating type compatibility, only checking existence of params.
			if (FString ErrorString;
				!AreAllRequiredFunctionInputParamsProvided(
					Function->GetName(),
					FunctionInputParamsJsonObject,
					FunctionSchemaInputSchemaJsonObjectPtr->ToSharedRef(),
					&ErrorString))
			{
				return MakeError(ErrorString);
			}

			if (FString ErrorString;
				!ProvideDefaultsForMissingFunctionInputParams(
					Function->GetName(),
					FunctionInputParamsJsonObject,
					FunctionSchemaInputSchemaJsonObjectPtr->ToSharedRef(),
					&ErrorString))
			{
				return MakeError(ErrorString);
			}
		}

		return MakeValue(FunctionInputParamsJsonObject);
	}
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Misc/NotNull.h"
#include "Misc/TVariant.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "Dom/JsonObject.h"

//
// AI::AIAssistant::FObjectFunctionToolCall
//

namespace UE::AIAssistant
{
	class FObjectFunctionToolCall
	{
	public:

		/**
		 * Holds either a JSON object or a JSON string.
		 * Usage -
		 *		FFunctionInputParamsJson FunctionInputParamsJson;
		 *		...
		 *		FunctionInputParamsJson.Set<FString>(SomeJsonString);
		 *		or
		 *		FunctionInputParamsJson.Set<TSharedPtr<FJsonObject>>(SomeJsonSharedObjectPtr);
		 */
		using FFunctionInputParamsJson = TVariant<TSharedPtr<FJsonObject>, FString>;

		/**
		 * Tool call result.
		 * Either JSON object or text describing the error.
		 */
		using FToolCallResult = TValueOrError<const TSharedPtr<FJsonObject>, const FText>;
		
		/**
		 * Initializes use of this class.
		 */
		static void Initialize();
		
		/**
		 * Constructs with a UFunction on a UObject instance. 
		 * @param InInstanceObject UObject to call the function on.
		 * @param InFunction UFunction to call on the UObject.
		 */
		FObjectFunctionToolCall(TNotNull<UObject*> InInstanceObject, TNotNull<UFunction*> InFunction);
		
		/**
		 * Constructs with a UFunction on a UObject instance, but specialized for UObjects that are UClasses where the function can be found by name.
		 * @param InInstanceObject UObject to call the function on.
		 * @param InFunctionName UFunction name to find and call on the UObject.
		 */
		static TOptional<FObjectFunctionToolCall> FromNamedClassFunction(TNotNull<UObject*> InInstanceObject, const FName& InFunctionName)
		{
			check(!InFunctionName.IsNone());
		
			UFunction* Function = InInstanceObject->GetClass()->FindFunctionByName(InFunctionName);
			check(Function);

			return TOptional(FObjectFunctionToolCall(InInstanceObject, Function));
		}
		
		/**
		 * Given a JSON containing input parameters for a tool call, execute a function with those input parameters.
		 * @param FunctionInputParamsJson The JSON object or string containing the function parameters.
		 * @return Tool call result. (See above). When tool result does not have an error -
 		 *		Returned objects will either be (1) the object itself, or (2) a value named 'returnValue' inside an object.
		 *		May be null if (1) function does not return a value, or (2) if function does return a value and that return value was null.
		 */
		FToolCallResult Execute(const FFunctionInputParamsJson& FunctionInputParamsJson) const;
		
	private:
		
		TNotNull<UObject*> InstanceObject;
		TNotNull<UFunction*> Function;
	};
}

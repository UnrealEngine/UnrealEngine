// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Misc/NotNull.h"
#include "Misc/TVariant.h"
#include "Templates/ValueOrError.h"
#include "UObject/Class.h"
#include "Dom/JsonObject.h"

//
// UE::ToolsetRegistry::FObjectFunctionToolCall
//

namespace UE::ToolsetRegistry
{
	class TOOLSETREGISTRY_API FObjectFunctionToolCall
	{
	public:

		/**
		 * Function input params.
		 * Holds either a JSON object or a JSON string.
		 */
		using FFunctionInputParamsJson = TVariant<TSharedPtr<FJsonObject>, FString>;

		/**
		 * Tool call output result.
		 * Either a JSON object or a string describing an error.
		 */
		using FToolCallResult = TValueOrError<const TSharedPtr<FJsonObject>, const FString>;
		
		/**
		 * Initializes use of this class.
		 * Makes sure necessary modules are loaded.
		 */
		static void Initialize();
		
		/**
		 * Constructs with a UFunction on a UObject instance. 
		* @param InInstanceObject UObject containing the function.
		 * @param InFunction UFunction contained in the UObject.
		 */
		FObjectFunctionToolCall(
			TNotNull<UObject*> InInstanceObject, TNotNull<UFunction*> InFunction);
		
		/**
		 * Constructs with a UFunction on a UObject instance, but using the UObject's UClass 
		 * where the function can be found by name.
		 * @param InInstanceObject UObject containing the function.
		 * @param InFunctionName UFunction name contained in the UObject.
		 * @return A function call object.
		 */
		static FObjectFunctionToolCall ConstructWithNamedClassFunction(
			TNotNull<UObject*> InInstanceObject, const FName& InFunctionName);
		
		/**
		 * Given a JSON containing input parameters for a tool call, execute the function with those 
		 * input parameters.
		 * @param FunctionInputParamsJson The optional JSON object or string containing the function 
		 *		parameters. If the function this class was initialized with has required params, then
		 *		this must be supplied with JSON that provides those required params. Otherwise, an
		 *		error will result. If the function this class was initialized with has no required 
		 *		params, then this does not need to be supplied.
		 * @return Tool call result. (See above). When tool result does not have an error -
 		 *		Returned objects will either be (1) the object itself, or (2) a value named 
 		 *		'returnValue' inside an object. And this may be null if (1) function does not 
 		 *		return a value, or (2) if function does return a value and that return value 
 		 *		is null.
		 */
		FToolCallResult Execute(const TOptional<FFunctionInputParamsJson>& FunctionInputParamsJson = 
			TOptional<FFunctionInputParamsJson>()) const;
		
	private:

		TValueOrError<const TSharedRef<FJsonObject>, const FString> 
		BuildValidFunctionInputParamsJsonObject(
			const TOptional<FFunctionInputParamsJson>& FunctionInputParamsJson) const;

		TSharedPtr<FJsonObject> MakeReturnObject(
			const TSharedPtr<FJsonValue>& InReturnValue, FString& OutErrorMessage) const;

		TNotNull<UObject*> InstanceObject;
		TNotNull<UFunction*> Function;
		TSharedPtr<FJsonObject> FunctionSchemaJsonObject;
	};
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Templates/ValueOrError.h"
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetJsonSchema.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistry/ValueOrErrorFuture.h"

#if WITH_EDITOR
namespace UE::ToolsetRegistry::TestHelpers
{
	// Walks a dotted path of nested JSON object fields (e.g. inputSchema.properties.testEnum),
	// asserting each step exists along the way. Returns the final object, or an invalid pointer
	// if any step is missing.
	inline TSharedPtr<FJsonObject> TestHasObjectField(
		FAutomationTestBase& Test, const TSharedPtr<FJsonObject>& Schema,
		const FString& RootObjectName, const TArrayView<FString>& FieldPath)
	{
		const TSharedPtr<FJsonObject>* MaybeObjectField = nullptr;
		TSharedPtr<FJsonObject> OutputObject;
		verify(FieldPath.Num() > 0);
		const FString& FieldName = FieldPath[0];
		FString ParentName =
			FieldPath.Num() > 1
			? FString::Printf(TEXT("%s.%s"), *RootObjectName, *FieldName)
			: RootObjectName;
		if (Schema.IsValid() &&
			Test.TestTrue(
				FString::Printf(TEXT("%s has field %s"), *ParentName, *FieldName),
				Schema->TryGetObjectField(*FieldName, MaybeObjectField) &&
				MaybeObjectField && MaybeObjectField->IsValid()) &&
			MaybeObjectField)
		{
			OutputObject =
				FieldPath.Num() > 1
				? TestHasObjectField(
					Test, *MaybeObjectField, ParentName, FieldPath.Right(FieldPath.Num() - 1))
				: *MaybeObjectField;
		}
		return OutputObject;
	}


	// Bake a per-tool entry directly from a UFunction lookup on Class. Skips the AICallable
	// filter (test fixtures aren't required to be UToolsetDefinition subclasses).
	inline FToolsetToolManifestEntry BakeToolEntry(UClass* Class, FName FunctionName)
	{
		if (UFunction* Function = Class->FindFunctionByName(FunctionName))
		{
			return BakeEntryForToolFunction(Function);
		}
		return FToolsetToolManifestEntry{};
	}

	// Helper to execute a tool call for parameter validation. Instantiates a tool call script
	// exception handler to capture errors raised during parameter validation before invoking
	// the function.
	inline FJsonValueOrError ExecuteToolCallWithJson(
		UObject* TestObject,
		const FString& FunctionName,
		const FString& InputJson)
	{
		check(TestObject);
		UFunction* Function = TestObject->GetClass()->FindFunctionByName(*FunctionName);
		if (!Function)
		{
			return MakeError(FString(TEXT("Function not found")));
		}

		const FToolsetToolManifestEntry ToolEntry =
			BakeToolEntry(TestObject->GetClass(), Function->GetFName());
		auto ToolCall = MakeShared<FObjectFunctionToolCall>(TestObject, Function, ToolEntry);
		TSharedPtr<FToolCallExceptionHandler> ExceptionHandler =
			MakeShared<FToolCallExceptionHandler>();

		TFuture<FJsonValueOrError> ResultFuture = ToolCall->Execute(
			FObjectFunctionToolCall::FFunctionInputParamsJson(
				TInPlaceType<FString>(), InputJson),
			ExceptionHandler);

		return ResultFuture.Get();
	}
}
#endif // WITH_EDITOR

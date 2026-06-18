// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/ValueOrError.h"
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ObjectFunctionToolCall.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetManifestBaker.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"
#include "ToolsetRegistry/ValueOrErrorFuture.h"

#if WITH_EDITOR
namespace UE::ToolsetRegistry::TestHelpers
{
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

	// Minimal FToolset that holds a baked manifest entry without requiring its backing class
	// to be a UToolsetDefinition. Lets converter tests register an entry against the live
	// subsystem so IsBakedParamNullable can resolve to it the same way it does for production
	// toolsets. ExecuteToolInternal is never invoked because tests call FObjectFunctionToolCall
	// directly; if anyone routes through ExecuteTool by mistake it returns an error.
	class FTestToolset : public FToolset
	{
	public:
		FTestToolset(UClass* InClass, FToolsetManifestEntry&& InEntry)
			: Entry(MoveTemp(InEntry))
		{
			ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(InClass);
		}

		virtual FString GetToolsetName() const override { return ToolsetName; }
		virtual FString GetToolsetVersion() const override { return TEXT("1.0"); }
		virtual FString GetToolsetDescription() const override { return Entry.Description; }

	protected:
		virtual TFuture<TValueOrError<FString, FString>> ExecuteToolInternal(
			const FString&, const FString&) override
		{
			return Internal::FStringValueOrErrorFuture::MakeError(
				TEXT("FTestToolset::ExecuteToolInternal is not used; call FObjectFunctionToolCall::Execute directly"));
		}
		virtual FString GetJsonSchemaInternal() const override { return Entry.JsonSchema; }

		virtual const FToolsetManifestEntry* GetManifestEntry() const override
		{
			return &Entry;
		}

	private:
		FToolsetManifestEntry Entry;
		FString ToolsetName;
	};

	// Helper to execute a tool call for parameter validation. Instantiates a tool call script
	// exception handler to capture errors raised during parameter validation before invoking
	// the function. Registers a synthetic FTestToolset with the subsystem for the duration of
	// the call so IsBakedParamNullable (used by converters for null-validation) can resolve to
	// the freshly-baked entry.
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

		FToolsetToolManifestEntry ToolEntry =
			BakeToolEntry(TestObject->GetClass(), Function->GetFName());

		// Wrap the baked tool entry in a synthetic toolset and register it so converters can
		// resolve baked param data via the standard subsystem-walk path during the call.
		FToolsetManifestEntry FullEntry;
		FullEntry.Tools.Add(Function->GetFName(), ToolEntry);
		TSharedPtr<FTestToolset> Synthetic =
			MakeShared<FTestToolset>(TestObject->GetClass(), MoveTemp(FullEntry));

		auto SubsystemOrError = UToolsetRegistrySubsystem::Get();
		const bool bRegistered =
			SubsystemOrError.HasValue() &&
			SubsystemOrError.GetValue()->ToolsetRegistry.RegisterToolset(Synthetic);

		auto ToolCall = MakeShared<FObjectFunctionToolCall>(TestObject, Function, ToolEntry);
		TSharedPtr<FToolCallExceptionHandler> ExceptionHandler =
			MakeShared<FToolCallExceptionHandler>();

		TFuture<FJsonValueOrError> ResultFuture = ToolCall->Execute(
			FObjectFunctionToolCall::FFunctionInputParamsJson(
				TInPlaceType<FString>(), InputJson),
			ExceptionHandler);

		FJsonValueOrError Result = ResultFuture.Get();

		if (bRegistered)
		{
			SubsystemOrError.GetValue()->ToolsetRegistry.UnregisterToolset(Synthetic);
		}

		return Result;
	}
}
#endif

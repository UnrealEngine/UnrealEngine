// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextFunctionReference.h"
#include "Containers/ArrayView.h"

#include "UAFFunctionCall.generated.h"

class UObject;
struct FUAFAssetInstance;
struct FUAFScriptComponent;

namespace UE::UAF
{
	struct FFunctionArg;
}

namespace UE::UAF::Editor
{
	class FUAFFunctionCallCustomization;
}

// A RigVM function to call.
USTRUCT()
struct FUAFFunctionCall
{
	GENERATED_BODY()

	FUAFFunctionCall() = default;

	explicit FUAFFunctionCall(const FAnimNextFunctionReference& InFunction);

	[[nodiscard]] bool IsNone() const;

	[[nodiscard]] TObjectPtr<const UObject> GetObject() const;

	[[nodiscard]] FString GetDebugName() const;

	[[nodiscard]] const FAnimNextFunctionReference& GetFunction() const;

	// Calls the function through InScriptComponent.
	// InOutputs receive the function's outputs, and a single output named NAME_None receives its only output.
	// Returns false when there is no function or the call fails.
	UAF_API bool Call(FUAFAssetInstance& InArgumentInstance, FUAFScriptComponent& InScriptComponent, TArrayView<UE::UAF::FFunctionArg> InOutputs) const;

#if WITH_EDITOR
	bool operator==(const FUAFFunctionCall& Other) const
	{
		return Function == Other.Function;
	}
#endif

private:
	friend class UE::UAF::Editor::FUAFFunctionCallCustomization;

	// The function to call.
	UPROPERTY(EditAnywhere, Category = "Function")
	FAnimNextFunctionReference Function;
};

inline FUAFFunctionCall::FUAFFunctionCall(const FAnimNextFunctionReference& InFunction)
	: Function(InFunction)
{
}

inline bool FUAFFunctionCall::IsNone() const
{
	return Function.IsNone();
}

inline TObjectPtr<const UObject> FUAFFunctionCall::GetObject() const
{
	return Function.GetObject();
}

inline FString FUAFFunctionCall::GetDebugName() const
{
	return Function.GetDebugName();
}

inline const FAnimNextFunctionReference& FUAFFunctionCall::GetFunction() const
{
	return Function;
}
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Templates/SharedPointer.h"
#include "ToolsetRegistry/ToolCallAsyncResult.h"

#include "ToolCallAsyncResultJson.generated.h"

// Async tool call result whose value is an arbitrary JSON value.
// Subclasses describe the concrete shape via MakeJsonSchema().
UCLASS(BlueprintType, Abstract, MinimalAPI)
class UToolCallAsyncResultJson : public UToolCallAsyncResult
{
	GENERATED_BODY()

public:
	bool SetValue(TSharedPtr<FJsonValue> InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	virtual TSharedPtr<FJsonValue> GetValueAsJson() const override
	{
		if (!bIsComplete || !Error.IsEmpty())
		{
			return TSharedPtr<FJsonValue>();
		}
		return Value;
	}

protected:
#if WITH_EDITOR
	virtual TSharedRef<FJsonObject> GetValueJsonSchemaImpl() const final override
	{
		return MakeJsonSchema();
	}

	virtual TSharedRef<FJsonObject> MakeJsonSchema() const
		PURE_VIRTUAL(UToolCallAsyncResultJson::MakeJsonSchema,
			return MakeShared<FJsonObject>(); );
#endif

private:
	// Intentionally not a UPROPERTY: TSharedPtr<FJsonValue> isn't reflectable.
	TSharedPtr<FJsonValue> Value;
};

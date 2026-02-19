// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ToolCallAsyncResultVoid.h"

#include "Dom/JsonValue.h"
#include "Templates/SharedPointer.h"

TSharedPtr<FJsonValue> UToolCallAsyncResultVoid::GetValueAsJson() const
{
	return bIsComplete ? MakeShared<FJsonValueNull>() : TSharedPtr<FJsonValue>();
}

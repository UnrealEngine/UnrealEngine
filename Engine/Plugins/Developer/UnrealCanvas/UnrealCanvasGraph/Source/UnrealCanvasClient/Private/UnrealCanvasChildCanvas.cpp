// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasChildCanvas.h"

#include "Dom/JsonObject.h"

FString UnrealCanvasChildCanvas::ResolveLiveId(const TSharedPtr<FJsonObject>& NodeJson)
{
	if (!NodeJson.IsValid())
	{
		return FString();
	}

	const TSharedPtr<FJsonObject>* Params = nullptr;
	if (NodeJson->TryGetObjectField(TEXT("params"), Params) && Params)
	{
		FString FromParams;
		if ((*Params)->TryGetStringField(TEXT("subgraphId"), FromParams) && !FromParams.IsEmpty())
		{
			return FromParams;
		}
	}

	FString Legacy;
	NodeJson->TryGetStringField(TEXT("subgraphId"), Legacy);
	return Legacy;
}

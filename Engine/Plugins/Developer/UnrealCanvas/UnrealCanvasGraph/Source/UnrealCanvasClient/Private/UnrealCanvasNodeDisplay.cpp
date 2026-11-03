// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasNodeDisplay.h"

#include "UnrealCanvasJsonRead.h"
#include "UnrealCanvasNodeKindManifest.h"

namespace UnrealCanvasNodeDisplay
{
	FString Label(const TSharedPtr<FJsonObject>& NodeJson, const FUnrealCanvasNodeKindManifest& Manifest)
	{
		const FString Name = UnrealCanvasJson::ReadString(NodeJson, TEXT("name"));
		if (!Name.IsEmpty())
		{
			return Name;
		}

		const FString Kind = UnrealCanvasJson::ReadString(NodeJson, TEXT("kind"));
		if (const FUnrealCanvasNodeKind* KindDef = Manifest.FindKind(FName(*Kind)))
		{
			if (!KindDef->Label.IsEmpty())
			{
				return KindDef->Label;
			}
		}

		return Kind;
	}
}

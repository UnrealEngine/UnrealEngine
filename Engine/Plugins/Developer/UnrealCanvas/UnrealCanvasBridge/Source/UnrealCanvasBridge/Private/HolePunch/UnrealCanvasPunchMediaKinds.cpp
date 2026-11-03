// Copyright Epic Games, Inc. All Rights Reserved.

#include "HolePunch/UnrealCanvasPunchMediaKinds.h"

namespace
{
	TSet<FString>& MediaKinds()
	{
		static TSet<FString> Kinds;
		return Kinds;
	}
}

void FUnrealCanvasPunchMediaKinds::Register(const FString& ViewKind)
{
	MediaKinds().Add(ViewKind);
}

bool FUnrealCanvasPunchMediaKinds::Contains(const FString& ViewKind)
{
	EnsureBuiltInsRegistered();
	return MediaKinds().Contains(ViewKind);
}

TArray<FString> FUnrealCanvasPunchMediaKinds::Get()
{
	EnsureBuiltInsRegistered();
	return MediaKinds().Array();
}

void FUnrealCanvasPunchMediaKinds::EnsureBuiltInsRegistered()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	Register(TEXT("video"));
	Register(LiveViewKind);
}

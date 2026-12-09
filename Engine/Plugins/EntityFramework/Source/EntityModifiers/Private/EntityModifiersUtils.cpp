// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityModifiersUtils.h"

#include "Engine/EngineBaseTypes.h"
#include "Engine/World.h"

DEFINE_LOG_CATEGORY(LogEntityModifiers);

namespace verse::Modifiers
{

FString NetModeToString(const UObject* InWorldObject)
{
	if (InWorldObject == nullptr)
	{
		return TEXT("Net Mode: Null object");
	}
	
	UWorld* World = InWorldObject->GetWorld();
	if (World == nullptr)
	{
		return TEXT("Net Mode: Null world");
	}
	
	const ENetMode NetMode = World->GetNetMode();
	switch(NetMode)
	{
	case ENetMode::NM_Client:
		return FString("Client");
	case ENetMode::NM_DedicatedServer:
		return FString("DedicatedServer");
	case ENetMode::NM_ListenServer:
		return FString("ListenServer");
	case ENetMode::NM_Standalone:
		return FString("Standalone");
	default:
		break;
	}

	return FString("Net Mode: Invalid");
}

}

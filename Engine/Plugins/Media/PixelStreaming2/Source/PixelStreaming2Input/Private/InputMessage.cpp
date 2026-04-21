// Copyright Epic Games, Inc. All Rights Reserved.

#include "InputMessage.h"
#include "PixelStreaming2InputEnums.h"

namespace UE::PixelStreaming2Input
{

	FInputMessage::FInputMessage(const FString& InName, uint8 InId)
		: Name(InName)
		,Id(InId)
		, Structure({})
	{
	}

	FInputMessage::FInputMessage(const FString& InName, uint8 InId, TArray<EPixelStreaming2MessageTypes> InStructure)
		: Name(InName)
		, Id(InId)
		, Structure(InStructure)
	{
	}

} // namespace UE::PixelStreaming2Input
// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolSettings.h"

#include "Misc/CommandLine.h"
#include "ModelContextProtocol.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModelContextProtocolSettings)

bool UE::ModelContextProtocol::ShouldAutoStartServer()
{
	if (FParse::Param(FCommandLine::Get(), TEXT("StartModelContextProtocolServer")))
	{
		return true;
	}
	
	return GetDefault<UModelContextProtocolSettings>()->bAutoStartServer;
}

uint32 UE::ModelContextProtocol::GetServerPortNumber()
{
	uint32 Port = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("ModelContextProtocolPort="), Port))
	{
		if (Port >= 1 && Port <= 65535)
		{
			return Port;
		}
		UE_LOG(LogModelContextProtocol, Warning, TEXT("Invalid command-line port %u. Must be 1-65535. Falling back to settings."), Port);
	}

	return GetDefault<UModelContextProtocolSettings>()->ServerPortNumber;
}

FString UE::ModelContextProtocol::GetServerUrlPath()
{
	return GetDefault<UModelContextProtocolSettings>()->ServerUrlPath;
}

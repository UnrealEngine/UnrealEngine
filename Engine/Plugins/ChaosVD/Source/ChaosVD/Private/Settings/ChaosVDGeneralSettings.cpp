// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/ChaosVDGeneralSettings.h"

#include "ChaosVDModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosVDGeneralSettings)

EChaosVDTransportMode UChaosVDGeneralSettings::GetTransportModeForTarget(EBuildTargetType TargetType) const
{
	switch (TargetType)
	{
	case EBuildTargetType::Server:
		return GameServerDataTransportMode;
	case EBuildTargetType::Game:
	case EBuildTargetType::Client:
		return GameClientDataTransportMode;
	case EBuildTargetType::Editor:
	case EBuildTargetType::Unknown:
	case EBuildTargetType::Program:
	default:
		return EChaosVDTransportMode::Direct;
	}
}

void UChaosVDGeneralSettings::SetTransportModeForTarget(EBuildTargetType TargetType, EChaosVDTransportMode NewTransportMode)
{
	switch (TargetType)
	{
	case EBuildTargetType::Server:
		{
			GameServerDataTransportMode = NewTransportMode;
			break;
		}
	case EBuildTargetType::Game:
	case EBuildTargetType::Client:
		{
			GameClientDataTransportMode = NewTransportMode;
			break;
		}
	case EBuildTargetType::Editor:
	case EBuildTargetType::Unknown:
	case EBuildTargetType::Program:
	default:
		{
			const FString ErrorMessage = FString::Printf(TEXT("[%hs Changing transport mode in the selected target type is not supported. Target type [%s]]"), __func__, LexToString(TargetType));

			ensureMsgf(false, TEXT("[%s]"), *ErrorMessage);
			UE_LOG(LogChaosVDEditor, Error, TEXT("[%s]"),*ErrorMessage);
			return;
		}
	}
}

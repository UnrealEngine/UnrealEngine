// Copyright Epic Games, Inc. All Rights Reserved.

#include "RewindDebuggerSettings.h"

#include "IRewindDebugger.h"
#include "TraceDataRelayTransport.h"
#include "Misc/CoreDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RewindDebuggerSettings)

URewindDebuggerSettings::URewindDebuggerSettings()
	: CameraMode(ERewindDebuggerCameraMode::Replay)
	, bShouldAutoEject(false)
	, bShouldAutoRecordOnPIE(false)
	, GameServerDataTransportMode(UE::TraceBasedDebuggers::ETraceTransportMode::Direct)
	, GameClientDataTransportMode(UE::TraceBasedDebuggers::ETraceTransportMode::Direct)
{
	FCoreDelegates::OnPreExit.AddLambda([]()
	{
		Get().SaveConfig();
	});
}

#if WITH_EDITOR

FText URewindDebuggerSettings::GetSectionText() const
{
	return NSLOCTEXT("RewindDebugger", "RewindDebuggerSettingsName", "Rewind Debugger");
}

FText URewindDebuggerSettings::GetSectionDescription() const
{
	return NSLOCTEXT("RewindDebugger", "RewindDebuggerSettingsDescription", "Configure options for the Rewind Debugger.");
}

#endif

FName URewindDebuggerSettings::GetCategoryName() const
{
	return FName(TEXT("Plugins"));
}

UE::TraceBasedDebuggers::ETraceTransportMode URewindDebuggerSettings::GetTransportModeForTargetType(const EBuildTargetType InTargetType) const
{
	switch (InTargetType)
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
		return UE::TraceBasedDebuggers::ETraceTransportMode::Direct;
	}
}

void URewindDebuggerSettings::SetTransportModeForTargetType(const EBuildTargetType InTargetType, const UE::TraceBasedDebuggers::ETraceTransportMode InTransportMode)
{
	switch (InTargetType)
	{
	case EBuildTargetType::Server:
		GameServerDataTransportMode = InTransportMode;
		break;
	case EBuildTargetType::Game:
	case EBuildTargetType::Client:
		GameClientDataTransportMode = InTransportMode;
		break;
	case EBuildTargetType::Editor:
	case EBuildTargetType::Unknown:
	case EBuildTargetType::Program:
	default:
		UE_LOG(LogRewindDebugger, Error, TEXT("%hs Changing transport mode in the selected target type is not supported. Target type [%s]"), __func__, LexToString(InTargetType));
	}
}

URewindDebuggerSettings& URewindDebuggerSettings::Get()
{
	URewindDebuggerSettings* MutableCDO = GetMutableDefault<URewindDebuggerSettings>();
	check(MutableCDO != nullptr)
	return *MutableCDO;
}


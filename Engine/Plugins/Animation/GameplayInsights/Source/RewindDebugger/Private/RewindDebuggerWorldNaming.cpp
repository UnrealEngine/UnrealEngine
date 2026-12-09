// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RewindDebuggerWorldNaming.h"

#include "IGameplayProvider.h"

#define LOCTEXT_NAMESPACE "RewindDebuggerWorldNaming"

namespace UE::RewindDebugger
{

FText QualifyNameWithWorld(const FString& InName, const FWorldInfo* const InWorldInfo, const EWorldQualification InQualification)
{
	if (InWorldInfo == nullptr)
	{
		return FText::FromString(InName);
	}

	const FText NameText = FText::FromString(InName);
	// FString::FromInt rather than FText::AsNumber, whose default formatting would group the digits of an instance id by locale.
	const FText InstanceText = FText::FromString(FString::FromInt(InWorldInfo->PIEInstanceId));

	switch (InWorldInfo->NetMode)
	{
	case FWorldInfo::ENetMode::DedicatedServer:
	case FWorldInfo::ENetMode::ListenServer:
		// Numbered where worlds are listed against each other: a recording can hold more than one authority world.
		if (InQualification == EWorldQualification::AllInstances && InWorldInfo->PIEInstanceId >= 0)
		{
			return FText::Format(LOCTEXT("ServerWorldName", "{0} (Server {1})"), NameText, InstanceText);
		}

		// Namespace and key are carried over from the track label this replaced, keeping its existing translations.
		return FText::Format(NSLOCTEXT("RewindDebuggerTrack", " (Server)", "{0} (Server)"), NameText);

	case FWorldInfo::ENetMode::Client:
		// A client world without an instance id ran outside PIE and is left bare; ServersOnly leaves clients bare too.
		if (InQualification != EWorldQualification::ServersOnly && InWorldInfo->PIEInstanceId >= 0)
		{
			return FText::Format(LOCTEXT("ClientWorldName", "{0} (Client {1})"), NameText, InstanceText);
		}
		break;

	case FWorldInfo::ENetMode::Standalone:
		// Numbered only where worlds are listed against each other; ServersAndClients qualifies by net role and leaves standalone bare.
		if (InQualification == EWorldQualification::AllInstances && InWorldInfo->PIEInstanceId >= 0)
		{
			return FText::Format(LOCTEXT("StandaloneWorldName", "{0} (Standalone {1})"), NameText, InstanceText);
		}
		break;
	}

	return NameText;
}

} // namespace UE::RewindDebugger

#undef LOCTEXT_NAMESPACE

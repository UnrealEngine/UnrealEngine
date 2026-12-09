// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "Styling/StyleColors.h"

#define LOCTEXT_NAMESPACE "AudioModulationInsights"

namespace AudioModulationInsights
{
	/*
	* Note: The following mirrors data from Engine/Plugins/Runtime/AudioModulation
	*
	* Duplication is required as AudioInsights cannot depend on any engine code
	* As it must be able to run in standalone (where engine code is not available)
	* 
	* Caution: Since this means we no longer have a single source of truth
	* We must maintain this data if the underlying engine types change
	*/

	using FBusId = uint32;								// mirrors FBusId: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/SoundControlBusProxy.h
	using FModulatorId = uint32;						// mirrors FModulatorId: Engine/Source/Runtime/AudioExtensions/Public/IAudioModulation.h
	using FModulatorTypeId = uint32;					// mirrors FModulatorTypeId: Engine/Source/Runtime/AudioExtensions/Public/IAudioModulation.h
	enum class EModulatorTraceType : FModulatorTypeId	// mirrors EModulatorTraceType: Engine/Plugins/Runtime/AudioModulation/Source/AudioModulation/Private/AudioModulationSystem.h
	{
		ControlBus,
		ControlBusMix,
		Generator,
		ParameterPatch,

		COUNT
	};

	static inline FText GetModulatorTraceTypeName(const EModulatorTraceType InModulatorTraceType)
	{
		switch (InModulatorTraceType) 
		{
			case EModulatorTraceType::ControlBus:		return LOCTEXT("AudioModulation_ModulatorTypeControlBus", "Control Bus");
			case EModulatorTraceType::ControlBusMix:	return LOCTEXT("AudioModulation_ModulatorTypeBusMix", "Bus Mix");
			case EModulatorTraceType::Generator:		return LOCTEXT("AudioModulation_ModulatorTypeGenerator", "Generator");
			case EModulatorTraceType::ParameterPatch:	return LOCTEXT("AudioModulation_ModulatorTypePatch", "Parameter Patch");
			case EModulatorTraceType::COUNT:			break;
		}

		return FText::GetEmpty();
	}

	// Icon brush names resolved against the "AudioInsights" style set
	static inline FName GetModulatorTraceTypeIconName(const EModulatorTraceType InModulatorTraceType)
	{
		switch (InModulatorTraceType)
		{
			case EModulatorTraceType::ControlBus:		return FName("AudioInsights.Icon.Modulation.ControlBus");
			case EModulatorTraceType::ControlBusMix:	return FName("AudioInsights.Icon.Modulation.ControlBusMix");
			case EModulatorTraceType::Generator:		return FName("AudioInsights.Icon.Modulation.Generator");
			case EModulatorTraceType::ParameterPatch:	return FName("AudioInsights.Icon.Modulation.ParameterPatch");
			case EModulatorTraceType::COUNT:			break;
		}

		return NAME_None;
	}

	// Type of live destination a modulator value is applied to
	// Mirrors EModulationDestinationOwnerType: Engine/Source/Runtime/Engine/Classes/Sound/SoundModulationDestination.h
	enum class EModulationDestinationTraceType : uint8
	{
		MixerSource,			// Volume/Pitch/Lowpass/Highpass destinations on an active source
		Submix,					// Volume/DryLevel/WetLevel destinations on a submix
		VirtualLoop,			// Destinations on a virtualized sound
		SourceEffect,			// Modulated source effect parameters
		MetaSoundNode,			// Modulation nodes inside a MetaSound graph
		BlueprintDestination,	// Blueprint-facing modulation watcher objects

		COUNT
	};

	static inline FText GetModulationDestinationTypeName(const EModulationDestinationTraceType InDestinationTraceType)
	{
		switch (InDestinationTraceType)
		{
			case EModulationDestinationTraceType::MixerSource:			return LOCTEXT("AudioModulation_DestinationTypeMixerSource", "Source");
			case EModulationDestinationTraceType::Submix:				return LOCTEXT("AudioModulation_DestinationTypeSubmix", "Submix");
			case EModulationDestinationTraceType::VirtualLoop:			return LOCTEXT("AudioModulation_DestinationTypeVirtualLoop", "Virtual Loop");
			case EModulationDestinationTraceType::SourceEffect:		return LOCTEXT("AudioModulation_DestinationTypeSourceEffect", "Source Effect");
			case EModulationDestinationTraceType::MetaSoundNode:		return LOCTEXT("AudioModulation_DestinationTypeMetaSoundNode", "MetaSound Node");
			case EModulationDestinationTraceType::BlueprintDestination:	return LOCTEXT("AudioModulation_DestinationTypeBlueprintDestination", "Blueprint Destination");
			case EModulationDestinationTraceType::COUNT:				break;
		}

		return FText::GetEmpty();
	}

	// Icon brush names resolved against the "AudioInsights" style set
	static inline FName GetModulationDestinationTypeIconName(const EModulationDestinationTraceType InDestinationTraceType)
	{
		switch (InDestinationTraceType)
		{
			case EModulationDestinationTraceType::MixerSource:			return FName("AudioInsights.Icon.SoundDashboard.SoundWave");
			case EModulationDestinationTraceType::MetaSoundNode:		return FName("AudioInsights.Icon.SoundDashboard.MetaSound");
			case EModulationDestinationTraceType::VirtualLoop:			return FName("AudioInsights.Icon.SoundDashboard.Pin");
			case EModulationDestinationTraceType::Submix:				return FName("AudioInsights.Icon.Modulation.Parameter");
			case EModulationDestinationTraceType::SourceEffect:		return FName("AudioInsights.Icon.Modulation.Parameter");
			case EModulationDestinationTraceType::BlueprintDestination:	return FName("AudioInsights.Icon.Modulation.Parameter");
			case EModulationDestinationTraceType::COUNT:				break;
		}

		return NAME_None;
	}

	// Column names used across multiple view factories
	namespace ModulatorColumnNames
	{
		const FName ModulatorIDColumnName{"ModulatorID"};
		const FName ModulatorNameColumnName{"ModulatorName"};
		const FName ModulatorTypeColumnName{"ModulatorType"};
		const FName ModulatorValueColumnName{"ModulatorValue"};
		const FName ModulatorAssetColumnName{"Asset"};
		const FName ModulatorBypassedColumnName{"Bypassed"};
		const FName ModulatorSoloedColumnName{"Soloed"};
		const FName ModulatorMutedColumnName{"Muted"};
	}

	namespace ModulationDestinationColumnNames
	{
		const FName ModulationDestinationAssetColumnName{"ModulationDestinationAsset"};
		const FName ModulationDestinationTypeColumnName{"ModulationDestinationType"};
		const FName ModulationDestinationColumnName{"ModulationDestination"};
		const FName ModulationDestinationValueColumnName{"ModulationDestinationValue"};
		const FName ModulationDestinationReferenceColumnName{"ModulationDestinationReference"};
	}

	namespace ModulatorColors
	{
		const FSlateColor Default = FSlateColor(FColor::White);
		const FSlateColor SelectedModulator = FSlateColor(FColor::Green);
		const FSlateColor SelectedContributor = FSlateColor(FColor::Yellow);
	}

	static const FModulatorId InvalidModulatorId = -1;

	// Info about a modulator the watched modulator contributes to (directly or transitively), keyed by modulator id
	struct FReachableModulatorInfo
	{
		EModulatorTraceType ModulatorType = EModulatorTraceType::COUNT;
		FString DisplayName;

		// Note: Equality exists solely to enable TMap::OrderIndependentCompareEqual change detection
		bool operator==(const FReachableModulatorInfo& InOther) const
		{
			return (ModulatorType == InOther.ModulatorType) && (DisplayName == InOther.DisplayName);
		}
	};

} // namespace AudioModulationInsights

#undef LOCTEXT_NAMESPACE

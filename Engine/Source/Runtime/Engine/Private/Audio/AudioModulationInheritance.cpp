// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioModulationInheritance.h"

#include "Sound/SoundModulationDestination.h"
#include "Sound/SoundClass.h"

namespace AudioModulationInheritance
{
	float MixInRoutedValue(const Audio::FModulationParameter& InParam, float InValueA, float InValueB)
	{
		if (InParam.bRequiresConversion)
		{
			InParam.NormalizedFunction(InValueA);
			InParam.NormalizedFunction(InValueB);
		}
		InParam.MixFunction(InValueA, InValueB);
		if (InParam.bRequiresConversion)
		{
			InParam.UnitFunction(InValueA);
		}

		return InValueA;
	}

	TSet<TObjectPtr<USoundModulatorBase>> GetEffectiveVolumeModulatorsFromWaveInstance(const FWaveInstance& InWaveInstance, const FActiveSound& InActiveSound)
	{
		const EModulationRouting& InWaveRouting = InWaveInstance.WaveData->ModulationSettings.VolumeRouting;
		const FSoundModulationDestinationSettings& InWaveSettings = InWaveInstance.WaveData->ModulationSettings.VolumeModulationDestination;

		const USoundClass* InSoundClass = InActiveSound.GetSoundClass();
		const Audio::FModulationParameter& InParam = Audio::GetModulationParameter("Volume");

		auto UnionSoundClassSettings = [&](FSoundModulationDestinationSettings& InOutSettings)
			{
				if (InSoundClass)
				{
					const FSoundModulationDestinationSettings& ClassSettings = InSoundClass->Properties.ModulationSettings.VolumeModulationDestination;
					InOutSettings.Value = MixInRoutedValue(InParam, InOutSettings.Value, ClassSettings.Value);
					InOutSettings.Modulators = InOutSettings.Modulators.Union(ClassSettings.Modulators);
				}
			};

		switch (InActiveSound.ModulationRouting.VolumeRouting)
		{
		case EModulationRouting::Union:
		{
			FSoundModulationDestinationSettings UnionSettings = InActiveSound.ModulationRouting.VolumeModulationDestination;
			switch (InWaveRouting)
			{
			case EModulationRouting::Union:
			{
				UnionSettings.Value = MixInRoutedValue(InParam, UnionSettings.Value, InWaveSettings.Value);
				UnionSettings.Modulators = UnionSettings.Modulators.Union(InWaveSettings.Modulators);
				UnionSoundClassSettings(UnionSettings);
				return UnionSettings.Modulators;
			}

			case EModulationRouting::Inherit:
			{
				UnionSoundClassSettings(UnionSettings);
			}
			break;

			case EModulationRouting::Override:
			{
				UnionSettings.Value = MixInRoutedValue(InParam, UnionSettings.Value, InWaveSettings.Value);
				UnionSettings.Modulators = UnionSettings.Modulators.Union(InWaveSettings.Modulators);
			}
			break;

			case EModulationRouting::Disable:
			default:
				break;
			}

			return UnionSettings.Modulators;
		}

		case EModulationRouting::Inherit:
		{
			switch (InWaveRouting)
			{
			case EModulationRouting::Union:
			{
				FSoundModulationDestinationSettings UnionSettings = InWaveSettings;
				UnionSoundClassSettings(UnionSettings);
				return UnionSettings.Modulators;
			}

			case EModulationRouting::Inherit:
			{
				if (InSoundClass)
				{
					return InSoundClass->Properties.ModulationSettings.VolumeModulationDestination.Modulators;
				}
			}
			break;

			case EModulationRouting::Override:
			{
				return InWaveSettings.Modulators;
			}

			case EModulationRouting::Disable:
			default:
				break;
			}
		}
		break;

		case EModulationRouting::Override:
		{
			return InActiveSound.ModulationRouting.VolumeModulationDestination.Modulators;
		}

		case EModulationRouting::Disable:
		default:
			break;
		}

		return TSet<TObjectPtr<USoundModulatorBase>>();
	}

	// This function gets all the Modulators which apply to a sound, factoring in the inheritance path
	// i.e. Audio Component inherits modulation settings from Sound, and sounds inherit from sound class.
	TArray<TSet<TObjectPtr<USoundModulatorBase>>> GetEffectiveVolumeModulatorsFromActiveSound(const FActiveSound& InActiveSound)
	{
		TArray<TSet<TObjectPtr<USoundModulatorBase>>> ModulatorSets;
		for (const TPair<UPTRINT, FWaveInstance*>& Pair : InActiveSound.GetWaveInstances())
		{
			if (const FWaveInstance* WaveInstance = Pair.Value)
			{
				TSet<TObjectPtr<USoundModulatorBase>> VolumeModulators = GetEffectiveVolumeModulatorsFromWaveInstance(*WaveInstance, InActiveSound);
				if (!VolumeModulators.IsEmpty())
				{
					ModulatorSets.Add(VolumeModulators);
				}
			}
		}

		return ModulatorSets;
	}
	
} // namespace AudioModulationInheritance

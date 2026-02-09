// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundChannelAgnosticType.h"
#include "TypeFamily/TypeFamily.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "MetasoundPolymorphic.h"

namespace Metasound
{
	namespace ChannelAgnosticTypePrivate
	{
		static void EnsureDefaultTypesRegistered();
		
		static const FName NAME_Mono(TEXT("Cat:Mono"));
		static const FName NAME_Mono1Dot0(TEXT("Cat:Mono1Dot0"));
		static const FName NAME_Discrete(TEXT("Cat:Discrete"));
	}
	
	/**
	 * Returns the default (i.e. default constructed) format of a CAT. Static.
	 * @return Name to Pass to Registry. 
	 */
	FName FChannelAgnosticType::GetDefaultCatFormat()
	{
		static const FName DefaultFormat(TEXT("Cat:Mono1Dot0"));
		if (Audio::GetChannelRegistry().FindConcreteChannel(DefaultFormat) == nullptr)
		{
			UE_LOG(LogMetaSound, Warning, TEXT("The default channel type '%s' is not registered. Calling EnsureDefaultTypesRegistered() "), 
				*DefaultFormat.ToString());
			ChannelAgnosticTypePrivate::EnsureDefaultTypesRegistered();
		}
		return DefaultFormat;
	}

	FChannelAgnosticType::FChannelAgnosticType(const FOperatorSettings& InSettings, const FName& InChannelTypeName)
		: FChannelAgnosticType(InSettings.GetNumFramesPerBlock(), InChannelTypeName)
	{}
	
	FChannelAgnosticType::FChannelAgnosticType(const int32 InNumFramesPerBlock, const FName& InChannelTypeName)
		: Super(Audio::GetChannelRegistry().FindConcreteChannelChecked(InChannelTypeName), InNumFramesPerBlock)
	{}
	
	// Register.
	REGISTER_METASOUND_DATATYPE(FChannelAgnosticType, "Cat");
	REGISTER_METASOUND_POLY_TYPE(FChannelAgnosticType);

	REGISTER_METASOUND_DATATYPE(FCompositeChannelAgnosticType, "Cat:Composite");
	REGISTER_METASOUND_POLY_TYPE(FCompositeChannelAgnosticType);

	REGISTER_METASOUND_DATATYPE(FDiscreteChannelAgnosticType, "Cat:Discrete");
	REGISTER_METASOUND_POLY_TYPE(FDiscreteChannelAgnosticType);

	REGISTER_METASOUND_DATATYPE(FSoundfieldChannelAgnosticType, "Cat:Soundfield");
	REGISTER_METASOUND_POLY_TYPE(FSoundfieldChannelAgnosticType);
	
	namespace ChannelAgnosticTypePrivate 
	{
		void EnsureDefaultTypesRegistered()
		{
			using namespace Audio; 
			
			IChannelTypeRegistry& Registry = GetChannelRegistry();
		
			if (!Registry.FindChannel(NAME_Discrete))
			{
				RegisterCatBaseClassesWithChannelRegistry();
			}
					
			if (!Registry.FindChannel(NAME_Mono))
			{
				// Mono abstract.
				Registry.RegisterType(
					NAME_Mono,
					MakeUnique<FDiscreteChannelTypeFamily>(
						NAME_Mono,
						Registry.FindChannel(NAME_Discrete), 
						TEXT("Mono"),
						TArray<FDiscreteChannelTypeFamily::FSpeaker>(),
						true,		// Parents default
						true));		// Abstract
			}
			
			if (!Registry.FindChannel(NAME_Mono1Dot0))
			{
				// Mono (1.0)
				Registry.RegisterType(
					NAME_Mono1Dot0,
					MakeUnique<FDiscreteChannelTypeFamily>(
						NAME_Mono1Dot0,
						Registry.FindChannel(NAME_Mono), 
						TEXT("Mono (1.0)"),
						TArray
							{
								FDiscreteChannelTypeFamily::FSpeaker
								{
									.ID =TEXT("FL"),		// Note use of FL (but azimuth of center).
									.AzimuthDegrees = 0,
									.ElevationDegrees = 0,
									.bIsSpatialized = true
								}
							},
						true,			// Parents default.
						false));		// Abstract
			}
		}
	}
}







// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetasoundChannelAgnosticType.h"
#include "TypeFamily/TypeFamily.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "MetasoundPolymorphic.h"

namespace Metasound
{
	// TODO: Pass this in via the operator settings some how. possibly on the environment.
	//static Audio::TFamilyRegistry<Audio::FChannelTypeFamily> GetChannelTypeRegistry()
	//{
	//	using namespace Audio;
	//	return TFamilyRegistry<FChannelTypeFamily>(GetChannelRegistry());
	//}

	/**
	 * Returns the default (i.e. default constructed) format of a CAT. Static.
	 * @return Name to Pass to Registry. 
	 */
	FName FChannelAgnosticType::GetDefaultCatFormat()
	{
		static const FName DefaultFormat(TEXT("Cat:Mono1Dot0"));
		check(Audio::GetChannelRegistry().FindConcreteChannel(DefaultFormat) != nullptr);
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
}







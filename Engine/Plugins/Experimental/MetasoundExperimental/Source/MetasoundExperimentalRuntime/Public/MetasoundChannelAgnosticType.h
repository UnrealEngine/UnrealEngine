// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundPolymorphic.h"
#include "ChannelAgnostic/ChannelAgnosticType.h"
#include "MetasoundDataTypeRegistrationMacro.h"

#include "MetasoundChannelAgnosticType.generated.h"

namespace Metasound
{
	class FChannelAgnosticType : public Audio::FChannelAgnosticType
	{
	public:
		using Super = Audio::FChannelAgnosticType;
		using Super::Super;

		/**
		 * Returns the default (i.e. default constructed) format of a CAT.
		 * @return Name to Pass to Registry. 
		 */
		static FName GetDefaultCatFormat();

		METASOUNDEXPERIMENTALRUNTIME_API explicit FChannelAgnosticType(const FOperatorSettings& InSettings, const FName& InChannelTypeName = GetDefaultCatFormat());
		
		explicit FChannelAgnosticType(const int32 InNumFramesPerBlock, const FName& InChannelTypeName = GetDefaultCatFormat());

		static FName LiteralToFName(const FString& In)
		{
			if (In.IsEmpty())
			{
				static const FName Default = TEXT("Cat:Mono1Dot0");
				return Default;
			}
			return FName(In);
		}
		/* FLiteral compatible Constructor
		 * TODO: Literals only support FString and not FNames, so there is a conversion here.
		 */
		METASOUNDEXPERIMENTALRUNTIME_API explicit FChannelAgnosticType(const FOperatorSettings& InSettings, const FString& InChannelTypeName)
			: FChannelAgnosticType(InSettings, LiteralToFName((InChannelTypeName)))
		{}
	};

	class FDiscreteChannelAgnosticType : public FChannelAgnosticType
	{
		using Super = FChannelAgnosticType;
		using Super::Super;
	};
	class FSoundfieldChannelAgnosticType : public FChannelAgnosticType
	{
		using Super = FChannelAgnosticType;
		using Super::Super;
	};
	class FCompositeChannelAgnosticType : public FChannelAgnosticType
	{
		using Super = FChannelAgnosticType;
		using Super::Super;
	};
}

USTRUCT()
struct FCatDataTypeSchema
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FName BaseType;

	UPROPERTY()
	FName FamilyType;

	UPROPERTY()
	FString FriendlyName;

	UPROPERTY()
	bool bIsAbstract = false;

	UPROPERTY()
	bool bIsParentsDefault = false;
};

USTRUCT()
struct FCatSoundfieldDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()

	UPROPERTY()
	int32 NumOrders = 1;
};

USTRUCT()
struct FCatDiscreteChannel
{
	GENERATED_BODY()

	UPROPERTY()
	float ElevationDegrees = 0;			// In Degrees. +180 to -180

	UPROPERTY()
	float AzimuthDegrees = 0;			// -180 to 180 azimuth.

	UPROPERTY()
	FName ID;							// This should really be the speaker enum.

	UPROPERTY()
	bool bIsSpatialized = true;			// If this is off, azimuth+degrees do nothing. (for excluding from panner). 
};

USTRUCT()
struct FCatDiscreteDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FCatDiscreteChannel> Order;
};

USTRUCT()
struct FCatCompositeDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()
};

namespace  Metasound
{
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FChannelAgnosticType,				METASOUNDEXPERIMENTALRUNTIME_API, FChannelAgnosticTypeTypeInfo,				FChannelAgnosticTypeReadRef,			FChannelAgnosticTypeWriteRef);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FCompositeChannelAgnosticType,	METASOUNDEXPERIMENTALRUNTIME_API, FCompositeChannelAgnosticTypeTypeInfo,	FCompositeChannelAgnosticTypeReadRef,	FCompositeChannelAgnosticTypeWriteRef);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FDiscreteChannelAgnosticType,		METASOUNDEXPERIMENTALRUNTIME_API, FDiscreteChannelAgnosticTypeTypeInfo,		FDiscreteChannelAgnosticTypeReadRef,	FDiscreteChannelAgnosticTypeWriteRef);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FSoundfieldChannelAgnosticType,	METASOUNDEXPERIMENTALRUNTIME_API, FSoundfieldChannelAgnosticTypeTypeInfo,	FSoundfieldChannelAgnosticTypeReadRef,	FSoundChannelAgnosticTypeWriteRef);

	DECLARE_METASOUND_POLY_TYPE(FChannelAgnosticType,			void, true);
	DECLARE_METASOUND_POLY_TYPE(FCompositeChannelAgnosticType,	Metasound::FChannelAgnosticType, true);
	DECLARE_METASOUND_POLY_TYPE(FDiscreteChannelAgnosticType,	Metasound::FChannelAgnosticType, true);
	DECLARE_METASOUND_POLY_TYPE(FSoundfieldChannelAgnosticType,	Metasound::FChannelAgnosticType, true);
}
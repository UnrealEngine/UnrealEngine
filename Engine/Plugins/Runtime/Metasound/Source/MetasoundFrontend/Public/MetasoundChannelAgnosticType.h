// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundPolymorphic.h"
#include "ChannelAgnostic/ChannelAgnosticType.h"
#include "MetasoundDataTypeRegistrationMacro.h"

namespace Metasound
{
	class FChannelAgnosticType : public Audio::FChannelAgnosticType
	{
	public:
		using Super = Audio::FChannelAgnosticType;
		using Super::Super;

		static FName GetRegisteredTypeName()
		{
			static const FName Name("Cat");			
			return Name;
		}						

		/**
		 * Returns the default (i.e. default constructed) format of a CAT.
		 * @return Name to Pass to Registry. 
		 */
		UE_EXPERIMENTAL(5.8, "Channel Angostic Types are Experimental")
		METASOUNDFRONTEND_API static FName GetDefaultCatFormat();

		UE_EXPERIMENTAL(5.8, "Channel Angostic Types are Experimental")
		METASOUNDFRONTEND_API explicit FChannelAgnosticType(const FOperatorSettings& InSettings, const FName& InChannelTypeName = GetDefaultCatFormat());
		
		UE_EXPERIMENTAL(5.8, "Channel Angostic Types are Experimental")
		METASOUNDFRONTEND_API explicit FChannelAgnosticType(const int32 InNumFramesPerBlock, const FName& InChannelTypeName = GetDefaultCatFormat());
		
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
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS		
		UE_EXPERIMENTAL(5.8, "Channel Angostic Types are Experimental")
		explicit FChannelAgnosticType(const FOperatorSettings& InSettings, const FString& InChannelTypeName)
			: FChannelAgnosticType(InSettings, LiteralToFName((InChannelTypeName)))
		{}
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	};

	class FDiscreteChannelAgnosticType : public FChannelAgnosticType
	{
		static FName GetRegisteredTypeName()
		{
			static const FName Name("Cat:Discrete");			
			return Name;
		}				
		using Super = FChannelAgnosticType;
		using Super::Super;
	};
	class FSoundfieldChannelAgnosticType : public FChannelAgnosticType
	{
		static FName GetRegisteredTypeName()
		{
			static const FName Name("Cat:Soundfield");			
			return Name;
		}		
		using Super = FChannelAgnosticType;
		using Super::Super;
	};
	class FCompositeChannelAgnosticType : public FChannelAgnosticType
	{
		static FName GetRegisteredTypeName()
		{
			static const FName Name("Cat:Composite");			
			return Name;
		}
		using Super = FChannelAgnosticType;
		using Super::Super;
	};
}

namespace Metasound
{
	// Declare Metasound Data reference Types. 
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FChannelAgnosticType,				METASOUNDFRONTEND_API, FChannelAgnosticTypeTypeInfo,				FChannelAgnosticTypeReadRef,			FChannelAgnosticTypeWriteRef);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FCompositeChannelAgnosticType,	METASOUNDFRONTEND_API, FCompositeChannelAgnosticTypeTypeInfo,	FCompositeChannelAgnosticTypeReadRef,	FCompositeChannelAgnosticTypeWriteRef);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FDiscreteChannelAgnosticType,		METASOUNDFRONTEND_API, FDiscreteChannelAgnosticTypeTypeInfo,		FDiscreteChannelAgnosticTypeReadRef,	FDiscreteChannelAgnosticTypeWriteRef);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES(Metasound::FSoundfieldChannelAgnosticType,	METASOUNDFRONTEND_API, FSoundfieldChannelAgnosticTypeTypeInfo,	FSoundfieldChannelAgnosticTypeReadRef,	FSoundChannelAgnosticTypeWriteRef);

	// Declare Polymorphic DataTypes.
	DECLARE_METASOUND_POLY_TYPE(FChannelAgnosticType,			void, true);
	DECLARE_METASOUND_POLY_TYPE(FCompositeChannelAgnosticType,	Metasound::FChannelAgnosticType, true);
	DECLARE_METASOUND_POLY_TYPE(FDiscreteChannelAgnosticType,	Metasound::FChannelAgnosticType, true);
	DECLARE_METASOUND_POLY_TYPE(FSoundfieldChannelAgnosticType,	Metasound::FChannelAgnosticType, true);

	// Disable auto-generated array nodes. CAT types are polymorphic/abstract and
	// should not expose array variants in the MetaSound editor.
	template<> struct TEnableAutoArrayTypeRegistration<FChannelAgnosticType> { static constexpr bool Value = false; };
	template<> struct TEnableAutoArrayTypeRegistration<FCompositeChannelAgnosticType> { static constexpr bool Value = false; };
	template<> struct TEnableAutoArrayTypeRegistration<FDiscreteChannelAgnosticType> { static constexpr bool Value = false; };
	template<> struct TEnableAutoArrayTypeRegistration<FSoundfieldChannelAgnosticType> { static constexpr bool Value = false; };
}
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Marshalling/GenericProfileMarshaller.h"

namespace CustomLaunchUI
{

	class FBasicProfileMarshaller : public FGenericProfileMarshaller
	{
	public:
		FBasicProfileMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<FModel>& InModel );
		virtual ~FBasicProfileMarshaller() = default;

		virtual void Construct() override;

		virtual FString GetName() const override
		{
			return TEXT("BasicProfile");
		}
	};




	class CUSTOMLAUNCHUI_API FBasicProfileMarshallerFactory : public ILaunchProfileMarshallerFactory
	{
	public:
		virtual TSharedPtr<ILaunchProfileMarshaller> TryCreateMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<FModel>& InModel ) override;

		virtual bool IsProfileTypeSupported(EProfileType ProfileType ) const override { return ProfileType == EProfileType::Basic; }

	};
}

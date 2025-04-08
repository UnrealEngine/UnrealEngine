// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Marshalling/GenericProfileMarshaller.h"

namespace CustomLaunchUI
{
	class CUSTOMLAUNCHUI_API FCustomProfileMarshaller : public FGenericProfileMarshaller
	{
	public:
		FCustomProfileMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<FModel>& InModel );
		virtual ~FCustomProfileMarshaller() = default;

		virtual void Construct() override;

		virtual FString GetName() const override
		{
			return TEXT("CustomProfile");
		}
	};


	class CUSTOMLAUNCHUI_API FCustomProfileMarshallerFactory : public ILaunchProfileMarshallerFactory
	{
	public:
		virtual TSharedPtr<ILaunchProfileMarshaller> TryCreateMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<FModel>& InModel ) override;

		virtual bool IsProfileTypeSupported(EProfileType ProfileType ) const override { return ProfileType == EProfileType::Custom; }

	};

}

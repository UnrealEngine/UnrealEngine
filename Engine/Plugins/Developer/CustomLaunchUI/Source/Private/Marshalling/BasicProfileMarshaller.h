// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Marshalling/ILaunchProfileMarshaller.h"


class FBasicProfileMarshallerFactory : public ILaunchProfileMarshallerFactory
{
public:
	virtual TSharedPtr<ILaunchProfileMarshaller> TryCreateMarshaller( const ILauncherProfileRef& InProfile, const TSharedRef<CustomLaunchUI::FModel>& InModel ) override;

};

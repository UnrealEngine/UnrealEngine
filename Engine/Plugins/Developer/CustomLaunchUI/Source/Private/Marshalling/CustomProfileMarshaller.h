// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Marshalling/ILaunchProfileMarshaller.h"


class FCustomProfileMarshallerFactory : public ILaunchProfileMarshallerFactory
{
public:
	virtual TSharedPtr<ILaunchProfileMarshaller> TryCreateMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<CustomLaunchUI::FModel>& InModel ) override;

};

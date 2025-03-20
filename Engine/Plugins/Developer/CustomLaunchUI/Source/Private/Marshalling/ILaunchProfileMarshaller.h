// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Marshalling/LaunchProfileTreeData.h"
#include "ILauncherProfile.h"

class ILaunchProfileMarshaller
{
public:
	virtual void Construct() = 0;
	virtual FLaunchProfileTreeDataRef GetProfileTree() = 0;
	virtual FString GetName() const = 0;
	virtual void OnPropertyChanged() = 0;
};


class ILaunchProfileMarshallerFactory
{
public:
	static void Register( TSharedRef<ILaunchProfileMarshallerFactory> Marshaller );
	static void Unregister( TSharedRef<ILaunchProfileMarshallerFactory> Marshaller );
	static TSharedRef<ILaunchProfileMarshaller> Marshall( const ILauncherProfilePtr& InProfile, TSharedRef<CustomLaunchUI::FModel> InModel );

	virtual TSharedPtr<ILaunchProfileMarshaller> TryCreateMarshaller( const ILauncherProfileRef& Profile, const TSharedRef<CustomLaunchUI::FModel>& InModel ) = 0;
	virtual int GetPriority() const { return 0; }
};



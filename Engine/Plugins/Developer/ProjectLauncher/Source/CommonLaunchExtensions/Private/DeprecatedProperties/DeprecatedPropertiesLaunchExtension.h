// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"


class FDeprecatedPropertiesLaunchExtensionInstance : public ProjectLauncher::FLaunchExtensionInstance
{
public:
	FDeprecatedPropertiesLaunchExtensionInstance( FArgs& InArgs );
	virtual ~FDeprecatedPropertiesLaunchExtensionInstance() = default;

	virtual void CustomizeTree( ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData ) override;

	virtual bool HasCustomExtensionMenu() const { return true; }
	virtual void MakeCustomExtensionSubmenu( FMenuBuilder& MenuBuilder ) override;
	virtual void GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const override;

protected:
	bool bEnabled = false;
	bool bHasBeenShown = false;
	bool HasDeprecatedProperties() const;
};


class FDeprecatedPropertiesLaunchExtension : public ProjectLauncher::FLaunchExtension
{
public:
	virtual TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs ) override;
	virtual const TCHAR* GetInternalName() const override;
	virtual FText GetDisplayName() const override;
};
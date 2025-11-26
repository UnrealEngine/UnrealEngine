// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"

class FProfileWizardLaunchExtensionInstance : public ProjectLauncher::FLaunchExtensionInstance
{
public:
	FProfileWizardLaunchExtensionInstance( FArgs& InArgs );
	virtual ~FProfileWizardLaunchExtensionInstance() = default;

	virtual bool HasCustomExtensionMenu() const { return true; }
	virtual void MakeCustomExtensionSubmenu( FMenuBuilder& MenuBuilder ) override;
	virtual void GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const override;

protected:
};


class FProfileWizardLaunchExtension : public ProjectLauncher::FLaunchExtension
{
public:
	virtual TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs ) override;
	virtual const TCHAR* GetInternalName() const override;
	virtual FText GetDisplayName() const override;
};
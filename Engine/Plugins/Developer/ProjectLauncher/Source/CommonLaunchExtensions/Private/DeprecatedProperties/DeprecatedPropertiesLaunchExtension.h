// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"


class FDeprecatedPropertiesLaunchExtensionInstance : public ProjectLauncher::FLaunchExtensionInstance
{
public:
	FDeprecatedPropertiesLaunchExtensionInstance( FArgs& InArgs );
	virtual ~FDeprecatedPropertiesLaunchExtensionInstance() = default;

	virtual void CustomizeTree( ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData ) override;
	virtual bool CanBeRemoved() const override;

protected:
	TSharedRef<class FDeprecatedPropertiesLaunchExtension> Owner;
};


class FDeprecatedPropertiesLaunchExtension : public ProjectLauncher::FLaunchExtension
{
public:
	virtual TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs ) override;
	virtual const TCHAR* GetInternalName() const override;
	virtual FText GetDisplayName() const override;
	virtual bool IsCreatedByDefault( ILauncherProfileRef InProfile, TSharedRef<ProjectLauncher::FModel> InModel ) const override;
	virtual void GetExtensionsMenuEntry( FExtensionsMenuEntry& MenuEntry ) const override;
	virtual void MakeCustomExtensionSubmenu(FMenuBuilder& MenuBuilder, ILauncherProfileRef InProfile, TSharedRef<ProjectLauncher::FModel> InModel) override;
	
	bool HasDeprecatedProperties(ILauncherProfileRef InProfile, ILauncherProfileRef InDefaultProfile) const;
};
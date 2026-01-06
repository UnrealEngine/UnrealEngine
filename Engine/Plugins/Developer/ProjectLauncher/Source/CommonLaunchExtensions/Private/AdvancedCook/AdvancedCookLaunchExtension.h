// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extension/LaunchExtension.h"


class SCustomLaunchMapListView;
class SCustomLaunchCultureListView;


class FAdvancedCookLaunchExtensionInstance : public ProjectLauncher::FLaunchExtensionInstance
{
public:
	FAdvancedCookLaunchExtensionInstance( FArgs& InArgs );
	virtual ~FAdvancedCookLaunchExtensionInstance() = default;

	virtual void CustomizeTree( ProjectLauncher::FLaunchProfileTreeData& ProfileTreeData ) override;
	virtual bool CanBeRemoved() const override;

protected:
	TSharedRef<class FAdvancedCookLaunchExtension> Owner;


	TArray<FString> CachedMapsToCook;
	enum class EMapOption : uint8
	{
		Startup,
		Selected,
	};
	EMapOption MapOption = EMapOption::Startup;

	void SetMapsToCook(TArray<FString> MapsToCook);
	TArray<FString> GetMapsToCook() const;
	EMapOption GetMapOption() const;
	void SetMapOption( EMapOption MapOption );
	float GetMapListHeight() const;
	void SetMapListHeight( float NewHeight );
	TSharedRef<SWidget> CreateMapListWidget();

	float MapListHeight = 300.0f;
	TSharedPtr<SCustomLaunchMapListView> MapListView;


	TArray<FString> CachedCulturesToCook;
	enum class ECultureOption : uint8
	{
		Default,
		Custom,
	};
	ECultureOption CultureOption = ECultureOption::Default;

	void SetCulturesToCook(TArray<FString> CulturesToCook);
	TArray<FString> GetCulturesToCook() const;
	ECultureOption GetCultureOption() const;
	void SetCultureOption( ECultureOption CultureOption );
	float GetCultureListHeight() const;
	void SetCultureListHeight( float NewHeight );
	TSharedRef<SWidget> CreateCultureListWidget();

	float CultureListHeight = 150.0f;
	TSharedPtr<SCustomLaunchCultureListView> CultureListView;


	virtual void OnProjectChanged() override;
};


class FAdvancedCookLaunchExtension : public ProjectLauncher::FLaunchExtension
{
public:
	virtual TSharedPtr<ProjectLauncher::FLaunchExtensionInstance> CreateInstanceForProfile( ProjectLauncher::FLaunchExtensionInstance::FArgs& InArgs ) override;
	virtual const TCHAR* GetInternalName() const override;
	virtual FText GetDisplayName() const override;
	virtual bool IsCreatedByDefault( ILauncherProfileRef InProfile, TSharedRef<ProjectLauncher::FModel> InModel ) const override;

	bool HasAdvancedCookOptions(ILauncherProfileRef InProfile) const;
};
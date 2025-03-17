// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "PropertyHandle.h"
#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"
#include "IPropertyUtilities.h"
#include "ILauncherProfileManager.h"
#include "Classes/LauncherProfileSettings.h"

class SCustomLaunchMapListView;
class SCustomLaunchDeviceListView;
namespace CustomLaunchUI
{
	enum class EContentScheme : uint8;
}


class FBaseLauncherProfileDetails : public IDetailCustomization
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

protected:
	void NotifyPropertyChanged(FProperty* Property, UObject* OwnerObject) const;
	void NotifyPropertyChanged(FName PropertyName, UObject* OwnerObject) const;
	ILauncherProfileManagerRef GetProfileManager() const;

	TSharedPtr<IPropertyUtilities> PropertyUtilities;
};



class FLauncherBasicLaunchProfileSettingsDetails : public FBaseLauncherProfileDetails
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShareable(new FLauncherBasicLaunchProfileSettingsDetails);
	}

protected:
	class ULauncherBasicLaunchProfileSettings* GetProfileSettings() const;

	FString GetProjectPath() const;
	void SetProjectName(FString ProjectPath);
	bool HasProject() const;

	void SetBuildTarget(FString BuildTarget);
	FString GetBuildTarget() const;

	CustomLaunchUI::EContentScheme GetContentScheme() const;
	void SetContentScheme(CustomLaunchUI::EContentScheme ContentScheme);
	bool IsContentSchemeAvailable(CustomLaunchUI::EContentScheme) const;

	FText GetCommandLine() const;
	void SetCommandLine( const FText& NewText, ETextCommit::Type InTextCommit );


	void SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs);
	TArray<FString> GetDeployDeviceIDs() const;


};



class FLauncherCustomProfileSettingsDetails : public FBaseLauncherProfileDetails
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShareable(new FLauncherCustomProfileSettingsDetails);
	}

protected:
	class ULauncherCustomProfileSettings* GetProfileSettings() const;

	FString GetProjectPath() const;
	void SetProjectName(FString ProjectPath);
	bool HasProject() const;

	FString GetBuildTarget() const;
	void SetBuildTarget(FString BuildTarget);
	TArray<EBuildTargetType> GetSupportedBuildTargetTypes() const;

	CustomLaunchUI::EContentScheme GetContentScheme() const;
	void SetContentScheme(CustomLaunchUI::EContentScheme ContentScheme);
	bool IsContentSchemeAvailable(CustomLaunchUI::EContentScheme) const;

	FText GetCommandLine() const;
	void SetCommandLine( const FText& NewText, ETextCommit::Type InTextCommit );


	void SetSelectedPlatforms( TArray<FString> SelectedPlatforms );
	TArray<FString> GetSelectedPlatforms() const;

	FText GetAdditionalCookerOptions() const;
	void SetAdditionalCookerOptions( const FText& NewText, ETextCommit::Type InTextCommit );

	void SetMapsToCook(TArray<FString> MapsToCook);
	TArray<FString> GetMapsToCook() const;
	ULauncherCustomProfileSettings::EMapOption GetMapOption() const;
	void SetMapOption( ULauncherCustomProfileSettings::EMapOption MapOption );
	float GetMapListHeight() const;
	void SetMapListHeight( float NewHeight );
	TSharedRef<SWidget> CreateMapListViewOptionsWidget();
	TSharedPtr<SCustomLaunchMapListView> MapListView;
	float MapListHeight = 300.0f;


	void SetDeployDeviceIDs(TArray<FString> DeployDeviceIDs);
	TArray<FString> GetDeployDeviceIDs() const;
	ULauncherCustomProfileSettings::EDeployDeviceOption GetDeployDeviceOption() const;
	void SetDeployDeviceOption( ULauncherCustomProfileSettings::EDeployDeviceOption DeployDeviceOption );
	float GetDeployDeviceListHeight() const;
	void SetDeployDeviceListHeight( float NewHeight );
	void OnDeviceRemoved(FString DeviceID);
	TSharedRef<SWidget> CreateDeployDeviceSelectorOptionsWidget();
	TSharedPtr<SCustomLaunchDeviceListView> DeployDeviceListView;
	float DeployDeviceListHeight = 150.0f;

	EVisibility GetZenPakStreamingPropertyVisibility() const;

};

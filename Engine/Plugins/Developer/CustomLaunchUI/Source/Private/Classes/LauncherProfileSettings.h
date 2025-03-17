// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "ILauncherProfile.h"
#include "Model/CustomLaunchUIModel.h"
#include "LauncherProfileSettings.generated.h"


UENUM()
enum class ELaunchProfileBuildConfiguration : uint8
{
	Debug,
	Development,
	Shipping,
	Test
};

UCLASS(Abstract)
class UBaseLauncherProfileSettings : public UObject
{
	GENERATED_BODY()

public:
	virtual void SetProfile( TSharedPtr<CustomLaunchUI::FModel> InModel, ILauncherProfilePtr InProfile );
	void RefreshProfile();

protected:
	ILauncherProfilePtr Profile;
	TSharedPtr<CustomLaunchUI::FModel> Model;
};



UCLASS()
class ULauncherBasicLaunchProfileSettings : public UBaseLauncherProfileSettings
{
public:

	GENERATED_UCLASS_BODY()

	UPROPERTY(EditAnywhere, Category = "General Settings", DisplayName="Project")
	FString ProjectPath;
	bool bHasProjectSpecified;

	UPROPERTY(EditAnywhere, Category = "General Settings")
	FString Target;
	bool bHasTargetSpecified;

	UPROPERTY(EditAnywhere, Category = "General Settings")
	ELaunchProfileBuildConfiguration Configuration = ELaunchProfileBuildConfiguration::Development;

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(DisplayName="Content Scheme"))
	uint8 ContentScheme = (uint8)CustomLaunchUI::EContentScheme::ZenStreaming;

	UPROPERTY(EditAnywhere, Category = "General Settings")
	FString CommandLine;

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(DisplayName="Target Device"))
	FString DeployDeviceID;

	virtual void SetProfile( TSharedPtr<CustomLaunchUI::FModel> InModel, ILauncherProfilePtr InProfile ) override;

private:
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;

};


UCLASS()
class ULauncherCustomProfileSettings : public UBaseLauncherProfileSettings
{
public:

	GENERATED_UCLASS_BODY()

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(DisplayName="Project"))
	FString ProjectPath;
	bool bHasProjectSpecified;

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(EditCondition="NeedsProject()"))
	FString Target;
	bool bHasTargetSpecified;

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(DisplayName="Platform"))
	TArray<FString> Platforms;

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(EditCondition=bBuildCode))
	ELaunchProfileBuildConfiguration Configuration = ELaunchProfileBuildConfiguration::Development;

	UPROPERTY(EditAnywhere, Category = "General Settings", Meta=(DisplayName="Content Scheme"))
	uint8 ContentScheme = (uint8)CustomLaunchUI::EContentScheme::ZenStreaming;



	UPROPERTY(EditAnywhere, Category = "Content Scheme Properties", Meta=(EditConditionHides, EditCondition="ForPak()"))
	bool bCompressPakFiles;

	UPROPERTY(EditAnywhere, Category = "Content Scheme Properties", Meta=(EditConditionHides, EditCondition="ForPak()"))
	bool bUseIoStore;

	UPROPERTY(EditAnywhere, Category = "Content Scheme Properties", Meta=(EditConditionHides, EditCondition="ForPak()"))
	bool bGenerateChunks;

	UPROPERTY(EditAnywhere, Category = "Content Scheme Properties", Meta=(EditConditionHides, EditCondition="ForCooked()"))
	bool bImportBestMatchZenSnapshot;

	UPROPERTY(EditAnywhere, Category = "Content Scheme Properties")
	FDirectoryPath ZenPakStreamingPath;  // nb. EditCondition with EditConditionHides does not seem to work with FDirectoryPath. this field is hidden in LauncherProfileSettingsDetails.cpp instead

	UPROPERTY(EditAnywhere, Category = "Content Scheme Properties", Meta=(EditConditionHides, EditCondition="ForCooked()"))
	bool bIncrementalCook;


	UPROPERTY(EditAnywhere, Category = "Directory", Meta=(EditCondition="ForCooked()")/*, AdvancedDisplay*/)
	FDirectoryPath CustomStageDirectory;

	UPROPERTY(EditAnywhere, Category = "Directory", Meta=(EditCondition="ForCooked()"))
	bool bAchiveBuild;

	UPROPERTY(EditAnywhere, Category = "Directory", Meta=(EditCondition="bAchiveBuild && ForCooked()"))
	FDirectoryPath ArchiveDirectory;


	UPROPERTY(EditAnywhere, Category = "Maps", Meta=(EditCondition="ForCooked()"))
	TArray<FString> MapsToCook;
	TArray<FString> CachedMapsToCook;
	enum class EMapOption : uint8
	{
		Startup,
		Selected,
	};
	EMapOption MapOption;

	UPROPERTY(EditAnywhere, Category = "Maps", Meta=(EditCondition="ForCooked()")/*, AdvancedDisplay*/)
	FString AdditionalCookerOptions;



	UPROPERTY(EditAnywhere, Category = "Code")
	bool bBuildCode;

	UPROPERTY(EditAnywhere, Category = "Code", Meta=(EditCondition=bBuildCode,DisplayName="Build if pre-build target exists"))
	bool bBuildAlways;

	UPROPERTY(EditAnywhere, Category = "Code", Meta=(EditCondition=bBuildCode,DisplayName="Build UAT")/*, AdvancedDisplay*/)
	bool bBuildUAT;



	UPROPERTY(EditAnywhere, Category = "Deploy and Run")
	bool bDeployToDevice;

	UPROPERTY(EditAnywhere, Category = "Deploy and Run", Meta=(EditCondition=bDeployToDevice)) // fixme: "only linux & android" ?
	bool bOnlyDeployModifiedContent;

	UPROPERTY(EditAnywhere, Category = "Deploy and Run", Meta=(EditCondition=bDeployToDevice, DisplayName="Target Device"))
	TArray<FString> DeployDeviceIDs;
	TArray<FString> CachedDeployDeviceIDs;
	enum class EDeployDeviceOption : uint8
	{
		Default,
		Selected,
	};
	EDeployDeviceOption DeployDeviceOption;

	UPROPERTY(EditAnywhere, Category = "Deploy and Run")
	bool bRun;

	UPROPERTY(EditAnywhere, Category = "Deploy and Run", Meta=(EditCondition=bRun, GetOptions="GetAvailableMaps")) // fixme: map combo / better UI
	FString InitialMap;

	UPROPERTY(EditAnywhere, Category = "Deploy and Run", Meta=(EditCondition=bRun))
	FString CommandLine;



	void SetProfile( TSharedPtr<CustomLaunchUI::FModel> InModel, ILauncherProfilePtr InProfile ) override;

private:
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;


	UFUNCTION()
	bool ForPak();

	UFUNCTION()
	bool ForZenWS();

	UFUNCTION()
	bool ForCooked();

	UFUNCTION()
	bool NeedsProject();

	UFUNCTION()
	TArray<FString> GetAvailableMaps() const;

};

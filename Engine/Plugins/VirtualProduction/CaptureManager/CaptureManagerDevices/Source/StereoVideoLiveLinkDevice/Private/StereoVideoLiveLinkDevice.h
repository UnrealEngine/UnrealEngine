// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"
#include "LiveLinkDeviceCapability_Connection.h"

#include "Misc/Optional.h"

#include "Async/TaskProgress.h"

#include "BaseIngestLiveLinkDevice.h"

#include "StereoVideoLiveLinkDevice.generated.h"


UCLASS(BlueprintType)
class UStereoVideoLiveLinkDeviceSettings : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stereo Video Device")
	FString DisplayName = TEXT("Stereo Video Device");

	/* Path to a directory containing the take(s) data */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stereo Video Device")
	FDirectoryPath TakeDirectory;

	/** 
	 * Format of the file name that the device expects
	 *		Available tokens:
	 *			* {SlateName}
	 *			* {TakeNumber}
	 *			* {Name}
	 *			* {Any}
	 *		Available delimiters: '_', '-', '.', '\'
	 * 
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stereo Video Device")
	FString VideoFileNameFormat = TEXT("{Any}");

	/**
	 * Format of the file name that the device expects
	 *		Available tokens:
	 *			* {SlateName}
	 *			* {TakeNumber}
	 *			* {Name}
	 *			* {Any}
	 *		Available delimiters: '_', '-', '.', '\'
	 *
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stereo Video Device")
	FString AudioFileNameFormat = TEXT("{Any}");
};


UCLASS(BlueprintType, DisplayName = "Stereo Video Device")
class STEREOVIDEOLIVELINKDEVICE_API UStereoVideoLiveLinkDevice final : public UBaseIngestLiveLinkDevice
	, public ILiveLinkDeviceCapability_Connection
{
	GENERATED_BODY()

public:
	UStereoVideoLiveLinkDevice() = default;
	~UStereoVideoLiveLinkDevice() = default;

	UFUNCTION(BlueprintCallable, Category = "GenericArchiveDeviceSettings")
	const UStereoVideoLiveLinkDeviceSettings* GetSettings() const;

	//~ Begin ULiveLinkDevice interface
	virtual TSubclassOf<ULiveLinkDeviceSettings> GetSettingsClass() const override;
	virtual FText GetDisplayName() const override;
	virtual EDeviceHealth GetDeviceHealth() const override;
	virtual FText GetHealthText() const override;

	virtual void OnSettingChanged(const FPropertyChangedEvent& InPropertyChangedEvent) override;
	//~ End ULiveLinkDevice interface

private:

	enum class ETakeComponentType
	{
		VIDEO,
		IMAGE_SEQUENCE,
		AUDIO
	};

	struct FTakeWithComponents
	{
		struct Component
		{
			FString Name;
			ETakeComponentType Type;
			FString Path;
		};

		FString TakePath;

		FString SlateName;
		int32 TakeNumber;

		TArray<Component> Components;

		int32 CountComponents(ETakeComponentType Type);
	};
	
	using FTakesWithComponents = TArray<struct FTakeWithComponents>;

	virtual FString GetFullTakePath(UE::CaptureManager::FTakeId InTakeId) const override;

	//~ Begin ULiveLinkDeviceCapability_Ingest interface
	virtual void RunIngestTake(int32 InTakeId, const UIngestCapability_Options* InIngestOptions) override;
	virtual void UpdateTakeList_Implementation() override;
	//~ End ULiveLinkDeviceCapability_Ingest interface

	//~ Begin ILiveLinkDeviceCapability_Connection interface
	virtual ELiveLinkDeviceConnectionStatus GetConnectionStatus_Implementation() const override;
	virtual FString GetHardwareId_Implementation() const override;
	virtual bool SetHardwareId_Implementation(const FString& HardwareID) override;
	virtual bool Connect_Implementation() override;
	virtual bool Disconnect_Implementation() override;
	//~ End ILiveLinkDeviceCapability_Connection interface

	bool IsVideoFile(const FString& InFileNameWithExtension);
	bool IsFrameInSequenceFile(const FString& InFileNameWithExtension);
	bool IsAudioFile(const FString& InFileNameWithExtension);

	TOptional<FTakeWithComponents> ExtractTakeComponentsUsingTokens(FString ComponentPath, FString StoragePath, FString Format, ETakeComponentType ComponentType);
	TOptional<FTakeWithComponents> ExtractTakeComponentsFromDirectoryStructure(FString ComponentPath, FString StoragePath, ETakeComponentType ComponentType);
	void GroupFoundComponents(TMap<FString, UStereoVideoLiveLinkDevice::FTakeWithComponents>& TakesWithComponentsCandidates, FTakeWithComponents TakeWithComponents);
	void ExtractTakeComponents(FString ComponentPath, FString StoragePath, ETakeComponentType ComponentType, FString Format, FString UnknownComponentName, TMap<FString, UStereoVideoLiveLinkDevice::FTakeWithComponents>& OutTakesWithComponentsCandidates);
	TMap<FString, FTakeWithComponents> DiscoverTakes(FString StoragePath);
	TOptional<FTakeMetadata> CreateTakeMetadata(const FTakeWithComponents & InTakesWithComponents) const;

	TMap<int32, FString> FullTakePaths;
};

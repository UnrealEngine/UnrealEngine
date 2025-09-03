// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangeFactoryBase.h"
#include "InterchangeAudioPayloadData.h"
#include "InterchangeAudioSoundWaveFactory.generated.h"

#define UE_API INTERCHANGEIMPORT_API

class UAudioComponent;
class USoundWave;
class FWaveModInfo;

UCLASS(BlueprintType)
class UE_API UInterchangeAudioSoundWaveFactory : public UInterchangeFactoryBase
{
	GENERATED_BODY()

public:
	/** UInterchangeFactoryBase interface */
	virtual UClass* GetFactoryClass() const override;
	virtual EInterchangeFactoryAssetType GetFactoryAssetType() override { return EInterchangeFactoryAssetType::Sounds; }
	virtual FImportAssetResult BeginImportAsset_GameThread(const FImportAssetObjectParams& Arguments) override;
	virtual FImportAssetResult ImportAsset_Async(const FImportAssetObjectParams& Arguments) override;
	virtual FImportAssetResult EndImportAsset_GameThread(const FImportAssetObjectParams& Arguments) override;

	virtual void SetupObject_GameThread(const FSetupObjectParams& Arguments) override;
	virtual void FinalizeObject_GameThread(const FSetupObjectParams& Arguments) override;

	// To allow reimporting
	virtual bool GetSourceFilenames(const UObject* Object, TArray<FString>& OutSourceFilenames) const override;
	virtual bool SetSourceFilename(const UObject* Object, const FString& SourceFilename, int32 SourceIndex) const override;
	virtual void BackupSourceData(const UObject* Object) const override;
	virtual void ReinstateSourceData(const UObject* Object) const override;
	virtual void ClearBackupSourceData(const UObject* Object) const override;

private:
	void SetUpSoundWaveFromPayload(const FImportAssetObjectParams& Arguments, USoundWave*& SoundWaveAsset, const UE::Interchange::FInterchangeAudioPayloadData& AudioPayloadData, FImportAssetResult& ImportAssetResult);
	bool SetUpMultichannelSoundWave(const FImportAssetObjectParams& Arguments, USoundWave*& SoundWaveAsset, const UE::Interchange::FInterchangeAudioPayloadData& AudioPayloadData, FImportAssetResult& ImportAssetResult);
	
	void StopComponentsUsingImportedSound(USoundWave* SoundWaveAsset);
	
	void LogError(const FImportAssetObjectParams& Arguments, FImportAssetResult& ImportAssetResult, const FText& ErrorText);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> ComponentsToRestart;
};

#undef UE_API
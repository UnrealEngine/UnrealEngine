// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commandlets/FixSoundWaveTimecodeInfoCommandlet.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "FileHelpers.h"
#include "Sound/SoundWave.h"

DEFINE_LOG_CATEGORY_STATIC(LogFixSoundWaveTimecodeInfoCommandlet, Log, All);

UFixSoundWaveTimecodeInfoCommandlet::UFixSoundWaveTimecodeInfoCommandlet()
{
	LogToConsole = true;
	IsClient = false;
	IsEditor = true;
	IsServer = false;
}

int32 UFixSoundWaveTimecodeInfoCommandlet::Main(const FString& Params)
{
	UE_LOG(LogFixSoundWaveTimecodeInfoCommandlet, Display, TEXT("Fixing soundwave timecodeInfo. Note: Params are ignored."));

	// Return 0 on success
	int32 ReturnCode = 0;

#if WITH_EDITORONLY_DATA
	// Load the asset registry module
	FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));

	IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

	// Update Registry Module
	AssetRegistry.SearchAllAssets(true);

	TArray<FAssetData> SoundWaveAssetDatas;
	AssetRegistry.GetAssetsByClass(USoundWave::StaticClass()->GetClassPathName(), SoundWaveAssetDatas);

	for (const FAssetData& SoundWaveAssetData : SoundWaveAssetDatas)
	{
		if (TObjectPtr<USoundWave> SoundWave = Cast<USoundWave>(SoundWaveAssetData.GetAsset()))
		{
			if (SoundWave->FixTimeCodeInfo())
			{
				check(SoundWave->GetTimecodeInfo().IsSet());
				UE_LOG(LogFixSoundWaveTimecodeInfoCommandlet, Display, TEXT("Fixed: %s's TimecodeInfo. TimecodeInfo::Description: %s"), 
					*SoundWave->GetName(), *SoundWave->GetTimecodeInfo()->Description);
				
				if (UPackage* SoundWavePackage = SoundWave->GetPackage())
				{
					TArray<UPackage*> PackagesToSave;
					PackagesToSave.Add(SoundWavePackage);

					const FString PackageFileName = FPackageName::LongPackageNameToFilename(SoundWavePackage->GetName(), FPackageName::GetAssetPackageExtension());
					const bool bSuccess = UEditorLoadingAndSavingUtils::SavePackages(PackagesToSave, false);

					if (bSuccess)
					{
						UE_LOG(LogFixSoundWaveTimecodeInfoCommandlet, Display, TEXT("Fixed SoundWave: %s saved."), *SoundWave->GetName());
					}
					else
					{
						UE_LOG(LogFixSoundWaveTimecodeInfoCommandlet, Warning, TEXT("Fixed SoundWave: %s failed to save."), *SoundWave->GetName());

						ReturnCode = 1;
					}
				}
			}
			else
			{
				UE_LOG(LogFixSoundWaveTimecodeInfoCommandlet, Verbose, TEXT("%s's TimecodeInfo is valid and no fix was needed."), *SoundWave->GetName());
			}
		}
	}
#endif //WITH_EDITORONLY_DATA
	return ReturnCode;
}
// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "TaggedAssetBrowserConfiguration.generated.h"

class UTaggedAssetBrowserFilterBase;
class UTaggedAssetBrowserFilterRoot;

USTRUCT()
struct FTaggedAssetBrowserConfigurationDataBase
{
	GENERATED_BODY()
};

USTRUCT()
struct FTaggedAssetBrowserConfigurationData_Standalone : public FTaggedAssetBrowserConfigurationDataBase
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category="Configuration")
	bool bDisplayAllSection = true;
	
	/** The list of available hierarchy elements to add in the filter hierarchy for standalone configuration assets. */
	UPROPERTY(EditAnywhere, Category="Configuration", meta=(ShowDisplayNames))
	TArray<TSubclassOf<UTaggedAssetBrowserFilterBase>> StandaloneFilterClasses;
    
	/** The list of available hierarchy elements to add in the filter hierarchy and section filters for extension assets, as defined by a standalone asset. */
	UPROPERTY(EditAnywhere, Category="Configuration", meta=(ShowDisplayNames))
	TArray<TSubclassOf<UTaggedAssetBrowserFilterBase>> ExtensionFilterClasses;
};

USTRUCT()
struct FTaggedAssetBrowserConfigurationData_Extension : public FTaggedAssetBrowserConfigurationDataBase
{
	GENERATED_BODY()
};

/**
 * 
 */
UCLASS()
class USERASSETTAGSEDITOR_API UTaggedAssetBrowserConfiguration : public UObject
{
	GENERATED_BODY()
public:

	UTaggedAssetBrowserConfiguration();

	/** Used for saving filter state and various menus. Should be unique. Is also used for extension identification. */
	UPROPERTY(EditAnywhere, Category="Configuration", AssetRegistrySearchable)
	FName ProfileName;
	
	/** If this asset is used as extension, the matching standalone configuration asset will dictate what elements you can add.
	 *  The ProfileName has to match the standalone asset. */
	UPROPERTY(EditAnywhere, Category="Configuration", AssetRegistrySearchable)
	bool bIsExtension = false;
	
	UPROPERTY(EditAnywhere, Category="Configuration", meta=(EditCondition="bIsExtension==false", EditConditionHides))
	FTaggedAssetBrowserConfigurationData_Standalone StandaloneData;
	
	UPROPERTY(EditAnywhere, Category="Configuration", meta=(EditCondition="bIsExtension==true", EditConditionHides))
	FTaggedAssetBrowserConfigurationData_Extension ExtensionData;
	
	UPROPERTY()
	TObjectPtr<UTaggedAssetBrowserFilterRoot> FilterRoot;

protected:
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
};


// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Roles/LiveLinkBasicRole.h"

#include "MetaHumanLiveLinkSourceTypes.generated.h"



/**
 * Role associated to MetaHuman Live Link source data.
 */

UCLASS(BlueprintType, meta = (DisplayName = "MetaHuman Role"))
class METAHUMANLIVELINKSOURCE_API UMetaHumanLiveLinkSourceRole : public ULiveLinkBasicRole
{
	GENERATED_BODY()

public:

	//~ Begin ULiveLinkRole interface
	virtual UScriptStruct* GetStaticDataStruct() const override;
	virtual UScriptStruct* GetFrameDataStruct() const override;
	virtual UScriptStruct* GetBlueprintDataStruct() const override;

	virtual bool InitializeBlueprintData(const FLiveLinkSubjectFrameData& InSourceData, FLiveLinkBlueprintDataStruct& OutBlueprintData) const override;

	virtual FText GetDisplayName() const override;
	virtual bool IsStaticDataValid(const FLiveLinkStaticDataStruct& InStaticData, bool& bOutShouldLogWarning) const override;
	virtual bool IsFrameDataValid(const FLiveLinkStaticDataStruct& InStaticData, const FLiveLinkFrameDataStruct& InFrameData, bool& bOutShouldLogWarning) const override;
	//~ End ULiveLinkRole interface
};

/*
 * Static data for MetaHuman Live Link source. Contains data that should not change every frame.
 */

USTRUCT(BlueprintType)
struct METAHUMANLIVELINKSOURCE_API FMetaHumanLiveLinkSourceStaticData : public FLiveLinkBaseStaticData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 Version = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 VideoWidth = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 VideoHeight = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 AudioSampleRate = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 AudioNumChannels = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	float AudioDelay = 0;
};

/*
 * Frame data for MetaHuman Live Link source. Contains data that changes every frame.
 */

USTRUCT(BlueprintType)
struct METAHUMANLIVELINKSOURCE_API FMetaHumanLiveLinkSourceFrameData : public FLiveLinkBaseFrameData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 Version = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	TArray<uint8> VideoSampleData;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	TArray<uint8> AudioSampleData;
};

/*
 * Facility structure to handle MetaHuman Live Link source frame data in blueprint
 */

USTRUCT(BlueprintType)
struct METAHUMANLIVELINKSOURCE_API FMetaHumanLiveLinkSourceBlueprintData : public FLiveLinkBaseBlueprintData
{
	GENERATED_BODY()

	// Static data that should not change every frame
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman")
	FMetaHumanLiveLinkSourceStaticData StaticData;

	// Dynamic data that can change every frame
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman")
	FMetaHumanLiveLinkSourceFrameData FrameData;
};
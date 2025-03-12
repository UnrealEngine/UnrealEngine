// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Roles/LiveLinkBasicRole.h"

#include "MetaHumanLiveLinkSourceTypes.generated.h"



/**
 * Role associated to MetaHuman Live Link source data.
 * A custom role helps us target pre-processors at MetaHuman Live Link generated animation
 * even if that animation could be represented by the usual basic or animation roles.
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
 * Essentially empty but could be used in future.
 */

USTRUCT(BlueprintType)
struct METAHUMANLIVELINKSOURCE_API FMetaHumanLiveLinkSourceStaticData : public FLiveLinkBaseStaticData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 Version = 0;
};

/*
 * Frame data for MetaHuman Live Link source. Contains data that changes every frame.
 * Essentially empty but could be used in future.
 */

USTRUCT(BlueprintType)
struct METAHUMANLIVELINKSOURCE_API FMetaHumanLiveLinkSourceFrameData : public FLiveLinkBaseFrameData
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MetaHuman Live Link Source")
	int32 Version = 0;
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
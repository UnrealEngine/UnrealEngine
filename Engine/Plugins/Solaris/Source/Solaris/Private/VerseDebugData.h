// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/Object.h"
#include "VerseDebugData.generated.h"

class FSolarisPackageDebugData;
class FSolarisClientDebugData;

/*
 * Container object for the debug database
 */
UCLASS(MinimalAPI, notplaceable, hidedropdown, noteditinlinenew)
class UVerseDebugData : public UObject
{
	GENERATED_BODY()

public:
	TSharedPtr<FSolarisPackageDebugData> DebugData;
	TSharedPtr<FSolarisClientDebugData> ClientDebugData;

protected:
	//~ Begin UObject interface
	AUTORTFM_DISABLE virtual void PostLoad() override;
	virtual void Serialize(FArchive& Ar) override;

private:
	SOLARIS_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
	//~ End UObject interface
};

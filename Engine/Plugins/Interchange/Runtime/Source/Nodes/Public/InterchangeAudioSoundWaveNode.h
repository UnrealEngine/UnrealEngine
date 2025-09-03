// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/InterchangeBaseNode.h"

#include "InterchangeAudioSoundWaveNode.generated.h"

#define UE_API INTERCHANGENODES_API

class UInterchangeBaseNodeContainer;

namespace UE::Interchange
{
	struct FSoundWaveNodeStaticData : FBaseNodeStaticData
	{
		static UE_API const FAttributeKey& PayloadSourceFileKey();
	};
}

UCLASS(BlueprintType)
class UE_API UInterchangeAudioSoundWaveNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:
	static UInterchangeAudioSoundWaveNode* Create(UInterchangeBaseNodeContainer& NodeContainer, const FString& NodeName);

	virtual FString GetTypeName() const override
	{
		return TEXT("SoundWaveNode");
	}

	static FString MakeNodeUid(const FStringView NodeName)
	{
		return TEXT("SoundWaves") + FString(HierarchySeparator) + NodeName;
	}

	const TOptional<FString> GetPayloadKey() const;

	void SetPayloadKey(const FString& PayloadKey);
	
};

#undef UE_API
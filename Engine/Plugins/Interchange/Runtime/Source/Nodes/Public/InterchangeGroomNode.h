// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/InterchangeBaseNode.h"

#include "InterchangeGroomNode.generated.h"

#define UE_API INTERCHANGENODES_API

namespace UE::Interchange
{
	struct FGroomNodeStaticData : public FBaseNodeStaticData
	{
		static UE_API const FAttributeKey& PayloadKey();
		static UE_API const FAttributeKey& PayloadTypeKey();
	};
}

UENUM(BlueprintType)
enum class EInterchangeGroomPayLoadType : uint8
{
	STATIC		UMETA(DisplayName = "Groom Asset"),
	ANIMATED	UMETA(DisplayName = "Groom Cache")
};

USTRUCT(BlueprintType)
struct FInterchangeGroomPayloadKey
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Groom")
	FString UniqueId = "";

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Groom")
	EInterchangeGroomPayLoadType Type = EInterchangeGroomPayLoadType::STATIC;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Interchange | Groom Cache")
	int32 FrameNumber = 0;

	FInterchangeGroomPayloadKey() {}

	FInterchangeGroomPayloadKey(const FString& InUniqueId, const EInterchangeGroomPayLoadType& InType)
		: UniqueId(InUniqueId)
		, Type(InType)
	{
	}

	FInterchangeGroomPayloadKey(const FString& InUniqueId, int32 InFrameNumber)
		: UniqueId(InUniqueId)
		, Type(EInterchangeGroomPayLoadType::ANIMATED)
		, FrameNumber(InFrameNumber)
	{
	}

	bool operator==(const FInterchangeGroomPayloadKey& Other) const
	{
		return UniqueId.Equals(Other.UniqueId) && Type == Other.Type && FrameNumber == Other.FrameNumber;
	}

	friend uint32 GetTypeHash(const FInterchangeGroomPayloadKey& InterchangeGroomPayLoadKey)
	{
		return GetTypeHash(InterchangeGroomPayLoadKey.UniqueId + FString::FromInt(static_cast<int32>(InterchangeGroomPayLoadKey.Type)) + FString::FromInt(InterchangeGroomPayLoadKey.FrameNumber));
	}
};

UCLASS(MinimalAPI, BlueprintType)
class UInterchangeGroomNode : public UInterchangeBaseNode
{
	GENERATED_BODY()

public:
	UE_API virtual FString GetTypeName() const override;

	UE_API const TOptional<FInterchangeGroomPayloadKey> GetPayloadKey() const;

	UFUNCTION(BlueprintCallable, Category = "Interchange | Node | Groom")
	UE_API void SetPayloadKey(const FString& PayloadKey, EInterchangeGroomPayLoadType PayLoadType = EInterchangeGroomPayLoadType::STATIC);
};

#undef UE_API
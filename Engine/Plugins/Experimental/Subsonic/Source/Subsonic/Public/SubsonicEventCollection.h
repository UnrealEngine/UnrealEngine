// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "GameplayTagContainer.h"
#include "NativeGameplayTags.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicHandles.h"
#include "UObject/NameTypes.h"

#include "SubsonicEventCollection.generated.h"

#define UE_API SUBSONIC_API

namespace UE::Subsonic
{
	// Forward Declarations
	struct FActionHandle;

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_SubsonicEventCorePlay)
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_SubsonicEventCoreStop)
} // namespace UE::Subsonic


USTRUCT(MinimalAPI, BlueprintType, meta = (Abstract, Hidden))
struct FSubsonicEventActionBase
{
	GENERATED_BODY()

	virtual ~FSubsonicEventActionBase() = default;

	virtual void Execute(const UE::Subsonic::FActionHandle& InHandle) const { }
};

USTRUCT(MinimalAPI, BlueprintType)
struct FSubsonicEvent
{
	GENERATED_BODY()

	virtual ~FSubsonicEvent() = default;

	void Execute(const UE::Subsonic::FEventHandle& InHandle) const;

	UPROPERTY(EditAnywhere, Category = "Subsonic")
	TArray<TInstancedStruct<FSubsonicEventActionBase>> Actions;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FSubsonicEventCollectionDefinition
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Subsonic")
	TMap<FGameplayTag, FSubsonicEvent> Events;
};


UCLASS(MinimalAPI, BlueprintType)
class USubsonicEventCollection final : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
	FSubsonicEventCollectionDefinition CollectionData;

	UE::Subsonic::FCollectionHandle GetHandle(const FSubsonicEventCollectionExecutor& Executor) const;

	virtual void PostLoad() override;
	virtual void BeginDestroy() override;
};

USTRUCT(MinimalAPI, BlueprintType)
struct FSubsonicEventCollectionExecutor final
{
	GENERATED_BODY()

private:
	static uint32 MaxExecutorId;

public:
	FSubsonicEventCollectionExecutor() = default;
	FSubsonicEventCollectionExecutor(const USubsonicEventCollection* InCollection, Audio::FDeviceId InDeviceId);

	Audio::FDeviceId GetDeviceId() const;
	const USubsonicEventCollection* GetCollection() const;
	const USubsonicEventCollection& GetCollectionChecked() const;
	uint32 GetExecutorId() const;
	bool IsValid() const;

private:
	UPROPERTY(BlueprintReadOnly, Category = "Subsonic", meta = (AllowPrivateAccess))
	TObjectPtr<const USubsonicEventCollection> Collection;

	Audio::FDeviceId DeviceId = INDEX_NONE;
	uint32 ExecutorId = INDEX_NONE;
};
#undef UE_API // SUBSONIC_API

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/StaticMeshComponent.h"

#include "MediaStreamComponent.generated.h"

class IMediaStreamPlayer;
class UMediaStream;

UCLASS(BlueprintType, MinimalAPI)
class UMediaStreamComponent : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	UMediaStreamComponent();

	//~ Begin UObject
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	virtual void PostNetReceive() override;
	//~ End UObject

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Media Stream")
	TObjectPtr<UMediaStream> MediaStream;

	UPROPERTY(BlueprintReadOnly, Transient, DuplicateTransient, TextExportTransient, Category = "Media Stream")
	TObjectPtr<UMaterialInstanceDynamic> MaterialInstance;

	UFUNCTION()
	void OnPlayerChanged(UMediaStream* InMediaStream, TScriptInterface<IMediaStreamPlayer> InPlayer);

	void InitPlayer();
};

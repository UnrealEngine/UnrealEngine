// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/ActorComponent.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseTagAssetInterface.h"

#include "VerseTagMarkupComponent.generated.h"

#define UE_API VERSETAGS_API

UCLASS(MinimalAPI, meta = (BlueprintSpawnableComponent))
class UVerseTagMarkupComponent: public UActorComponent, public IVerseTagAssetInterface
{
	GENERATED_BODY()

public:

	UE_API UVerseTagMarkupComponent();

	//UEntityComponent
	UE_API virtual void InitializeComponent() override;
	UE_API virtual void UninitializeComponent() override;
	// End UEntityComponent

	//IVerseTagAssetInterface
	UE_API virtual void GetTagTypeInfos(FVerseTagTypeInfoContainer& TagTypeInfos) const override;
	UE_API virtual bool HasMatchingTag(FVerseTagTypeInfo TagTypeInfo) const override;
	UE_API virtual bool HasAllMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const;
	UE_API virtual bool HasAnyMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const override;
	// End ITagAssetInterface

	UE_API void Register();
	UE_API void Unregister();

#if WITH_EDITOR
	UE_API bool IsInPIEorSIE();
	UE_API virtual void PreEditChange(FProperty* PropertyThatWillChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR
	//~ End UObject Interface.

protected:

	UPROPERTY(EditAnywhere, DisplayName = "Tags", Category = Tags, meta = (ShowOnlyInnerProperties))
	FVerseTagTypeInfoContainer InternalTags;
};

#undef UE_API

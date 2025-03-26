// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkSource.h"

#include "MetaHumanNetworkLiveLinkSourceFactory.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMetaHumanNetworkLiveLinkSourceFactory, Log, All);

UCLASS()
class UMetaHumanNetworkLiveLinkSourceFactory : public ULiveLinkSourceFactory
{
public:
	GENERATED_BODY()
	
	// ~ULiveLinkSourceFactory

	virtual FText GetSourceDisplayName() const override;
	virtual FText GetSourceTooltip() const override;
	virtual EMenuType GetMenuType() const override { return EMenuType::MenuEntry; }
	virtual TSharedPtr<ILiveLinkSource> CreateSource(const FString& InConnectionString) const override;

	// ~ULiveLinkSourceFactory
};

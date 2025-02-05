// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkSource.h"

#include "VideoExample2Factory.generated.h"



// Extends VideoExample1 with the ability to specify a parameter when creating the Live Link source.
// This is standard code for any Live Link source - its not realtime animation specific.

UCLASS()
class UVideoExample2Factory : public ULiveLinkSourceFactory
{
public:
	GENERATED_BODY()

	// ~ULiveLinkSourceFactory

	virtual FText GetSourceDisplayName() const override;
	virtual FText GetSourceTooltip() const override;
	virtual EMenuType GetMenuType() const override;
	virtual TSharedPtr<SWidget> BuildCreationPanel(FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const override;
	virtual TSharedPtr<ILiveLinkSource> CreateSource(const FString& InConnectionString) const override;

	// ~ULiveLinkSourceFactory
};

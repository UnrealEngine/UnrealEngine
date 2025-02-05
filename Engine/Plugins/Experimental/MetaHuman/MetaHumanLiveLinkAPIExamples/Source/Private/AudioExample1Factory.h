// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ILiveLinkSource.h"

#include "AudioExample1Factory.generated.h"



// The Live Link source factory class. This is responsible for creating the Live Link source.
// This is standard code for any Live Link source - its not realtime animation specific.

UCLASS()
class UAudioExample1Factory : public ULiveLinkSourceFactory
{
public:
	GENERATED_BODY()

	// ~ULiveLinkSourceFactory

	virtual FText GetSourceDisplayName() const override;
	virtual FText GetSourceTooltip() const override;
	virtual EMenuType GetMenuType() const override;
	virtual TSharedPtr<ILiveLinkSource> CreateSource(const FString& InConnectionString) const override;

	// ~ULiveLinkSourceFactory
};

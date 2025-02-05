// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSource.h"



// Nothing new to see in this source class

class FVideoExample5Source : public FMetaHumanLocalLiveLinkSource
{
public:

	FVideoExample5Source(const FString& InImagePathFormat);

	virtual FText GetSourceType() const override;

protected:

	virtual void OnSourceCreated(bool bIsPreset) override;

	virtual TSharedPtr<FMetaHumanLocalLiveLinkSubject> CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings) override;

private:

	FString ImagePathFormat;
};

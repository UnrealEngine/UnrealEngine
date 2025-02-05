// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSource.h"



// VideoExample4Source adds multiple subjects upon creation
// and subjects have a custom setting.

class FVideoExample4Source : public FMetaHumanLocalLiveLinkSource
{
public:

	virtual FText GetSourceType() const override;

protected:

	virtual void OnSourceCreated(bool bIsPreset) override;

	virtual TSharedPtr<FMetaHumanLocalLiveLinkSubject> CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings) override;
};

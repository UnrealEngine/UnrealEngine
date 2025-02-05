// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSource.h"



// Extends VideoExample1 with the ability to specify a parameter to its constructor.
// This parameter is passed to the subject and specifies a file path to an image sequence.

class FVideoExample2Source : public FMetaHumanLocalLiveLinkSource
{
public:

	FVideoExample2Source(const FString& InImageSequencePathFormat);

	virtual FText GetSourceType() const override;

protected:

	virtual void OnSourceCreated(bool bIsPreset) override;

	virtual TSharedPtr<FMetaHumanLocalLiveLinkSubject> CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings) override;

private:

	FString ImageSequencePathFormat;
};

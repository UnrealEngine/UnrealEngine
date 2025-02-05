// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSource.h"



// Extends AudioExample1 with the ability to specify a parameter to its constructor.
// This parameter is passed to the subject and specifies a WAV file to process.

class FAudioExample2Source : public FMetaHumanLocalLiveLinkSource
{
public:

	FAudioExample2Source(const FString& InWAVFilename);

	virtual FText GetSourceType() const override;

protected:

	virtual void OnSourceCreated(bool bIsPreset) override;

	virtual TSharedPtr<FMetaHumanLocalLiveLinkSubject> CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings) override;

private:

	FString WAVFilename;
};

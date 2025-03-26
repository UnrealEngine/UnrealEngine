// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSource.h"



// The Live Link Source class. This inherits from FMetaHumanLocalLiveLinkSource
// which is the base class for all realtime animation that is locally processed
// ie video/audio is processed by the Live Link source itself to produce the
// animation data. The non-locally processed case is where the realtime animation
// processing occurs off-machine, such as on a mobile device, and just the
// resulting animation is passed into UE through a Live Link source.

class FVideoExample1Source : public FMetaHumanLocalLiveLinkSource
{
public:

	virtual FText GetSourceType() const override;

protected:

	virtual void OnSourceCreated(bool bIsPreset) override;

	virtual TSharedPtr<FMetaHumanLocalLiveLinkSubject> CreateSubject(const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings) override;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSourceCustomization.h"



class FMetaHumanAudioLiveLinkSourceCustomization : public FMetaHumanLocalLiveLinkSourceCustomization
{
public:

	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;

private:

	TSharedPtr<class SMetaHumanMediaSourceWidget> MediaSource;
	TSharedPtr<class SEditableTextBox> SubjectName;
};

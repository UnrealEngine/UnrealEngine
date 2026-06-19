// Copyright Epic Games, Inc. All Rights Reserved.

#include "IAudioEditorProvider.h"

namespace
{
	IAudioEditorProvider* GAudioEditorProvider = nullptr;
}

void SetAudioEditorProvider(IAudioEditorProvider* InProvider)
{
	GAudioEditorProvider = InProvider;
}

IAudioEditorProvider* GetAudioEditorProvider()
{
	return GAudioEditorProvider;
}

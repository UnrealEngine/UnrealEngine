// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

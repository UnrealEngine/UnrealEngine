// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVREditorProvider.h"

namespace
{
	IVREditorProvider* GVREditorProvider = nullptr;
}

void SetVREditorProvider(IVREditorProvider* InProvider)
{
	GVREditorProvider = InProvider;
}

IVREditorProvider* GetVREditorProvider()
{
	return GVREditorProvider;
}

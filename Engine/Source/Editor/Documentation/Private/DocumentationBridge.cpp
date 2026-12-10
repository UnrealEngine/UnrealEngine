// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IDocumentationBridge.h"

namespace
{
	IDocumentationBridge* GDocumentationBridge = nullptr;
}

void IDocumentationBridge::Set(IDocumentationBridge* InBridge)
{
	GDocumentationBridge = InBridge;
}

IDocumentationBridge* IDocumentationBridge::Get()
{
	return GDocumentationBridge;
}

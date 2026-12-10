// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ILandscapeStaticLightingProvider.h"

namespace
{
	ILandscapeStaticLightingProvider* GLandscapeStaticLightingProvider = nullptr;
}

void ILandscapeStaticLightingProvider::Set(ILandscapeStaticLightingProvider* InProvider)
{
	GLandscapeStaticLightingProvider = InProvider;
}

ILandscapeStaticLightingProvider* ILandscapeStaticLightingProvider::Get()
{
	return GLandscapeStaticLightingProvider;
}

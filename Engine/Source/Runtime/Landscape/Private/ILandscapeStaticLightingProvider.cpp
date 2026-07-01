// Copyright Epic Games, Inc. All Rights Reserved.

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

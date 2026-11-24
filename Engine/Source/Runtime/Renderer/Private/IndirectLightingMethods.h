// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

enum class EDiffuseIndirectMethod
{
	Disabled,
	Lumen,
	LumenPT,
	Plugin,
};

enum class EAmbientOcclusionMethod
{
	Disabled,
	SSAO,
};

enum class EReflectionsMethod
{
	Disabled,
	SSR,
	Lumen,
	LumenPT,
};

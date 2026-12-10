// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

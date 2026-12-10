// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Opt in per target by adding UE_WITH_NESS=1 and WITH_OFFSET_TABLE=1 to GlobalDefinitions. For local testing,
// uncomment the line below and set the WITH_OFFSET_TABLE default to 1 in UObject/PackageOffsetTable.h.
// #define UE_WITH_NESS 1

#ifndef UE_WITH_NESS
#	define UE_WITH_NESS 0
#endif

#include "UObject/PackageOffsetTable.h"

#if UE_WITH_NESS && !WITH_OFFSET_TABLE
#	error "UE_WITH_NESS requires WITH_OFFSET_TABLE 1"
#endif

#if UE_WITH_NESS

#include "CoreMinimal.h"

class FArchive;
class FLinkerSave;
class UObject;
class UField;

struct FSerializeOverrideContext
{
	enum class EType
	{
		WRITE,
		SAVED,
		OBJECT,
		PROPERTIES,
	};

	EType					Type;
	union
	{
		const UObject*		Object;
		FLinkerSave*		LinkerSave;
	};
	FArchive*				Archive;
};

extern COREUOBJECT_API bool (*GSerializeOverride)(const FSerializeOverrideContext&);

#define UE_SERIALIZE_INTERNAL(What, ...) \
	if (GSerializeOverride \
		&& GSerializeOverride(FSerializeOverrideContext{ \
			.Type=FSerializeOverrideContext::EType::What, \
			__VA_ARGS__}) \
		); else

struct FTypeHookContext
{
	enum class EType
	{
		Registered,
		Unregistered,
	};

	EType					Type;
	const UField*			Field;
};

extern COREUOBJECT_API void (*GTypeHook)(const FTypeHookContext&);

#define UE_TYPE_HOOK_INTERNAL(What, InField) \
	if (GTypeHook) \
	{ \
		GTypeHook(FTypeHookContext{ \
			.Type=FTypeHookContext::EType::What, \
			.Field=(InField)}); \
	}

#else

#define UE_SERIALIZE_INTERNAL(...)
#define UE_TYPE_HOOK_INTERNAL(...)

#endif

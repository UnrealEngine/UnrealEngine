// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if 0

#include "CoreMinimal.h"

class FArchive;
class FLinkerSave;
class UObject;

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

#define USE_SERIALIZE_HOOKS

#else

#define UE_SERIALIZE_INTERNAL(...)

#endif

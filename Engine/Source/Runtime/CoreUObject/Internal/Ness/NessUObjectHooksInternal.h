// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Opt in per target by adding UE_WITH_NESS=1 to GlobalDefinitions or uncomment following line for testing
// #define UE_WITH_NESS 1

#ifndef UE_WITH_NESS
#	define UE_WITH_NESS 0
#endif

#if UE_WITH_NESS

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

#else

#define UE_SERIALIZE_INTERNAL(...)

#endif

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::Private
{
	// Verse UObject binding: Verse deriving from and calling reflected UE and Blueprint types, with Blueprints referencing
	// Verse classes back. Mirrors the verse.UObjectBinding console variable; a project opts in with that alone, and
	// turning it on sets the other console variables the feature needs.
	UE_INTERNAL extern COREUOBJECT_API bool GIsVerseUObjectBindingActive;
}

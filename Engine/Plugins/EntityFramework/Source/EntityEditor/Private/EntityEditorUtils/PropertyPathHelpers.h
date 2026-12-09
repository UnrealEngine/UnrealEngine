// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "UObject/UnrealType.h"

class FPropertyPath;

namespace PropertyPathHelpers
{
	/**
	 * Given a PropertyPath, build an FEditPropertyChain
	 * Note that the conversion is lossy - FEditPropertyChain cannot handle indexing into containers
	 */
	void BuildEditPropertyChain(const FPropertyPath& Path, FEditPropertyChain* OutPropertyChain);

	/**
	 * Given a PropertyPath, build an FPropertyChangedEvent
	 * Note: It is callee's responsibility to ensure that the provided OutMap's lifetime meets or exceeds
	 * the FPropertyChangedEvent and that the Map is stored in a stable address.
	 * FPropertyChangedEvent holds a naked reference to it.
	 */
	FPropertyChangedEvent BuildPropertyChangedEvent(const FPropertyPath& Path, TMap<FPropertyChangeEventContainerKey, int32>* OutMap);

	// Trims the top part of the given property path to make it relative to the provided class
	TSharedRef<FPropertyPath> TrimPropertyPathRelativeTo(TSharedRef<FPropertyPath>& PropertyPath, UClass* Class);;
}

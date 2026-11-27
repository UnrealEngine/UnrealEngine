// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/GuardValueAccessors.h"
#include "UObject/UObjectGlobals.h"

namespace UE
{
	/**
	 * Clears UE::IsSavingPackage() while in scope, so that finds of objects that are already loaded are allowed during a
	 * package save. Use it only when the result is never written into the saving package. Never hold it across a load,
	 * and note that it does not allow finds while garbage collection holds the object hash lock.
	 */
	struct FIsSavingPackageIgnoreScope : TGuardValueAccessors<bool>
	{
		[[nodiscard]] FIsSavingPackageIgnoreScope()
			: TGuardValueAccessors<bool>([]() { return UE::IsSavingPackage(); }, UE::SetIsSavingPackage, false)
		{
		}
	};
}

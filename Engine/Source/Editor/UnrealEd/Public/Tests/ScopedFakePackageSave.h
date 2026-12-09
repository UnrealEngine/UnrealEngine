// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Automation
{
	/**
	 * Fakes a package save for automation tests: sets UE::IsSavingPackage() while in scope, as FScopedSavingFlag does during
	 * a real save, and marks SavingPackage, if any, with PKG_IsSaving. Nothing is written. Use it to check that code called
	 * during a save, such as a tool call serviced from SavePackage's slow-task progress, does not find or load objects.
	 */
	struct FScopedFakePackageSave
	{
		explicit FScopedFakePackageSave(UPackage* InSavingPackage = nullptr)
			: bWasSaving(UE::IsSavingPackage())
			, SavingPackage(InSavingPackage)
			, bPackageWasSaving(InSavingPackage && InSavingPackage->HasAnyPackageFlags(PKG_IsSaving))
		{
			UE::SetIsSavingPackage(true);
			if (SavingPackage)
			{
				SavingPackage->SetPackageFlags(PKG_IsSaving);
			}
		}

		~FScopedFakePackageSave()
		{
			// A scope nested in another for the same package leaves the outer scope's flag in place.
			if (SavingPackage && !bPackageWasSaving)
			{
				SavingPackage->ClearPackageFlags(PKG_IsSaving);
			}
			UE::SetIsSavingPackage(bWasSaving);
		}

		FScopedFakePackageSave(const FScopedFakePackageSave&) = delete;
		FScopedFakePackageSave& operator=(const FScopedFakePackageSave&) = delete;

	private:
		bool bWasSaving;
		UPackage* SavingPackage;
		bool bPackageWasSaving;
	};
}

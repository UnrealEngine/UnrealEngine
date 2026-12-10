// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"

class UPackage;

/** Invoked by the Add Content Dialog to save packages imported by a feature pack. Bound by UnrealEd. */
DECLARE_DELEGATE_OneParam(FOnSaveImportedPackages, const TArray<UPackage*>&);

/** Accessor for the global save delegate used to invert the AddContentDialog -> UnrealEd dependency. */
ADDCONTENTDIALOG_API FOnSaveImportedPackages& GetAddContentDialogSaveDelegate();

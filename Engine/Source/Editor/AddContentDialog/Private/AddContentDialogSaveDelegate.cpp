// Copyright Epic Games, Inc. All Rights Reserved.

#include "AddContentDialogSaveDelegate.h"

FOnSaveImportedPackages& GetAddContentDialogSaveDelegate()
{
	static FOnSaveImportedPackages SaveImportedPackagesDelegate;
	return SaveImportedPackagesDelegate;
}

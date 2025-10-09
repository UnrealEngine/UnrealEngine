// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commandlets/BaseIteratePackagesCommandlet.h"
#include "MaterialValidationCommandlet.generated.h"

/** Commandlet to validate and update the UMaterialValidationGroup assets. */
UCLASS()
class UMaterialValidationCommandlet : public UBaseIteratePackagesCommandlet
{
	GENERATED_UCLASS_BODY()

	//~ Begin UBaseIteratePackagesCommandlet Interface
	virtual void InitializePackageNames(const TArray<FString>& Tokens, TArray<FString>& MapPathNames, bool& bExplicitPackages) override;
	virtual bool ShouldSkipPackage(const FString& Filename) override;
	virtual void PerformAdditionalOperations(class UObject* Object, bool& bSavePackage) override;
	//~ End UBaseIteratePackagesCommandlet Interface

private:
	/** true to remove any materials that are not found on disk. Disabled with RemoveMissing=0 on commandline. */
	bool bRemoveMissingMaterials = true;
	/** true to add any new materials found in the material directories. Disabled with AddFromDirectories=0 on commandline. */
	bool bAddMaterialsFromDirectories = true;
	/** true to search for non-approved material instances and dump them to the output. Enabled with DumpNonApproved=1 on commandline. */
	bool bDumpNonApprovedMaterialInstances = false;
	/** true to search for all material instances and add them to the approved list. Disabled with UpdateApproved=0 on commandline. */
	bool bUpdateApprovedMaterialsInstances = true;
};

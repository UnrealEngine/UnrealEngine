// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "DNA3Asset.h"
#include "DNA3CoordinateSystem.h"

#include "DNA3ImportOptions.generated.h"

// The settings of the import of one UDNA3Asset: a script passes them through UAssetImportTask::Options, an
// interactive import shows them in the dialog and makes one instance per asset and composition ticked there.
UCLASS(MinimalAPI, BlueprintType)
class UDNA3ImportOptions : public UObject
{
	GENERATED_BODY()

public:
	// The DNA3 asset to import by its id, or the one holding the Composition; -1 imports a file holding one asset.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DNA3")
	int64 AssetId = INDEX_NONE;

	// The fragments of the asset to import by id, every fragment where empty; set from a script by property name.
	UPROPERTY(EditAnywhere, Category = "DNA3")
	TArray<uint32> FragmentIds;

	// The composition to import, every fragment the file holds of each DNA3 asset it names, never beside Fragment Ids.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DNA3")
	FDNA3PersistentId Composition;

	// The coordinate system the asset is stored in: the one of the meshes it will drive.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DNA3")
	FDNA3CoordinateSystem CoordinateSystem;
};

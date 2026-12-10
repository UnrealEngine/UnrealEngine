// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EditorFramework/AssetImportData.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"

#include "DNA3CoordinateSystem.h"

#include "DNA3AssetImportData.generated.h"

namespace UE::DNA3Module
{
	// The registry tags of ConvertedFrom and DNA3ToolsRevision, by which a conversion is found done without loading
	// the asset; empty for a .dna3 file's import.
	inline const TCHAR* const ConvertedFromTagName = TEXT("ConvertedFrom");
	inline const TCHAR* const DNA3ToolsRevisionTagName = TEXT("DNA3ToolsRevision");
}

// What an import took of its source and how it stored the image: what a reimport asks again and the registry
// tags show. Editor-only: nothing of it is cooked.
UCLASS(MinimalAPI)
class UDNA3AssetImportData : public UAssetImportData
{
	GENERATED_BODY()

public:
	// The database of the asset taken (the composing one under a composition), which a reimport keys on.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	uint32 DatabaseId = 0;
	// The asset taken; kept where the stored image is refused.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	uint32 AssetId = 0;
	// The name the first fragment declares; empty in an asset whose import did not record it, until it is imported again.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString DatabaseName;
	// The name the first fragment declares; empty where unrecorded, as DatabaseName.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString AssetName;
	// The declared LOD-axis length, the largest over the taken asset's fragments; 0 where unrecorded.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	uint32 NumLODs = 0;
	// The fragments the stored image holds, of every asset it holds; 0 where unrecorded.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	uint32 NumFragments = 0;
	// The fragments asked for; empty for every one, and under a composition, whose assets are taken whole.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	TArray<uint32> FragmentIds;
	// The system the import stored the image in.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FDNA3CoordinateSystem CoordinateSystem;
	// The DNA3 revision of the build that stored the image.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString DNA3Revision;
	// The object a converted image was made from; null for a file, converted or not.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FSoftObjectPath ConvertedFrom;
	// The DNA3Tools revision that converted a legacy DNA into the image; empty for a .dna3 file.
	UPROPERTY(VisibleAnywhere, Category = "Import")
	FString DNA3ToolsRevision;
};

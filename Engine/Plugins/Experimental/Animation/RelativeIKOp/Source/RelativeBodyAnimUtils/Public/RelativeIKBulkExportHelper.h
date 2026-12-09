// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Kismet/BlueprintFunctionLibrary.h"
#include "UObject/ObjectMacros.h"

#include "RelativeIKBulkExportHelper.generated.h"

#define UE_API RELATIVEBODYANIMUTILS_API

class UIKRetargeter;
class UAnimSequence;

/**
 * BPFL helper for running bulk anim retarget for export
 */
UCLASS(MinimalAPI, Transient, meta=(ScriptName="RelativeBodyBulkExportHelper"))
class URelativeIKBulkExportHelper : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintCallable, Category = "Export Tools")
	static UE_API void BulkRetargetSequences(
		UIKRetargeter* RetargetAsset,
		UPARAM(ref) const TArray<UAnimSequence*>& RetargetSequenceList,
		const FString& OutPath,
		USkeletalMesh* SourceMesh = nullptr,
		USkeletalMesh* TargetMesh = nullptr);
};

#undef UE_API

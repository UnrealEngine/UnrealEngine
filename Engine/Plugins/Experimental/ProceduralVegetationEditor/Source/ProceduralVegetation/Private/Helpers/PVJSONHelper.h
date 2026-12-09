// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FPVPlantProfile;
struct FManagedArrayCollection;
class FJsonObject;

namespace PV::JSON
{
	void FillAttributes(FManagedArrayCollection& Collection, const FName Group, const TSharedPtr<FJsonObject>& AttributesObject);

	bool HasJsonFieldPath(const TSharedPtr<FJsonObject>& JsonObject, const FString& Path);

	bool LoadGrowthDataJsonToCollection(FManagedArrayCollection& Collection, const FString& FilePath, FString& OutErrorMessage);

	bool LoadProfileData(FString FilePath, TArray<FPVPlantProfile>& OutProfileData, FString& OutErrorMessage);
}

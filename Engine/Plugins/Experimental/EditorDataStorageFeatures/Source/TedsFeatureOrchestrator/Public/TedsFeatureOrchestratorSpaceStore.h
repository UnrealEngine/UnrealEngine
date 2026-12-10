// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "TedsFeatureOrchestratorSpaces.h"
#include "UObject/NameTypes.h"

#define UE_API TEDSFEATUREORCHESTRATOR_API

/**
 * File-backed space store: one JSON file per space, under
 * - User: <user settings dir>/Editor/FeatureSpaces/<key>/
 * - ProjectLocal: <project>/Saved/Editor/FeatureSpaces/<key>/
 * - ProjectShared: <project>/Config/Editor/FeatureSpaces/<key>/, through source control
 */
namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/** Directory holding the key's spaces at Location. Empty for BuiltIn. */
UE_API FString GetSpaceStoreDirectory(FName Key, EFeatureSpaceLocation Location);

/** File holding the space at Location. Empty for BuiltIn. */
UE_API FString GetSpaceStoreFilename(FName Key, FName SpaceId, EFeatureSpaceLocation Location);

/** The store for Key, shared by every caller. Null for NAME_None. */
UE_API TSharedPtr<IFeatureSpaceStore> GetFileSpaceStore(FName Key);

}

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

// Custom serialization version for changes to variant manager objects
struct FInterchangeCustomVersion
{
	enum Type
	{
		// Roughly corresponds to 5.2
		BeforeCustomVersionWasAdded = 0,

		SerializedInterchangeObjectStoring,

		MultipleAllocationsPerAttributeInStorage,

		// The change that implemented the previous version had to be backed out to fix a serialization issue
		MultipleAllocationsPerAttributeInStorageFixed,

		// Replaced 'DoNotSearch' Material's search location enum value with a boolean property
		AdditionOfReuseExistingMaterialsBool,

		// Moved mesh conversion setting from UInterchangeGenericCommonSkeletalMeshesAndAnimationsProperties to UInterchangeGenericCommonMeshesProperties
		SkeletalAndStaticMeshOptionsCleanUp,

		// Added PivotTransform field to FInterchangeLODMeshData; FAttributeAllocationInfo caches custom version on load to disambiguate old/new layout
		LODMeshDataHasPivotTransform,

		// Added ContributingNodeUid field to FInterchangeLODMeshData, so a factory combining several instances of one shared mesh node can tell their contributions apart
		LODMeshDataHasContributingNodeUid,

		// FAttributeAllocationInfo persists the version its payload was written with, instead of re-deriving it from the archive on every save
		AllocationInfoSerializesStoredCustomVersion,

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	// The GUID for this custom version number
	INTERCHANGECORE_API const static FGuid GUID;

private:
	FInterchangeCustomVersion() {}
};
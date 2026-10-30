// Copyright Epic Games, Inc. All Rights Reserved.

#include "MirroringTestUtils.h"

#include "AnimOps/UAFMirrorAnimOp.h"

// The mirror anim op caches data indexed by skeleton bone, which a skeleton hierarchy change moves. The change regenerates
// the skeleton GUIDs, so the cache compares them.

TEST_CASE("UAFMirroring.MirrorAnimOpCache.StaleAfterSkeletonGuidChange", "[UAF][UAFMirroring][unit][MustPass]")
{
	using namespace UE::UAF::MirroringTests;

	USkeletalMesh* SkeletalMesh = CreateSkeletalMesh({ RootBoneName, LeftBoneName, RightBoneName });
	UMirrorDataTable* MirrorDataTable = CreateMirrorDataTable(LeftBoneName, RightBoneName);
	const FGuid SkeletonGuid = FGuid::NewGuid();
	const FGuid VirtualBoneGuid = FGuid::NewGuid();

	UE::UAF::FUAFMirrorAnimOpCache Cache;
	CHECK_FALSE(Cache.IsUpToDate(SkeletalMesh, MirrorDataTable, SkeletonGuid, VirtualBoneGuid));

	Cache.CachedSkeletalMesh = SkeletalMesh;
	Cache.CachedMirrorTable = MirrorDataTable;
	Cache.CachedSkeletonGuid = SkeletonGuid;
	Cache.CachedVirtualBoneGuid = VirtualBoneGuid;
	CHECK(Cache.IsUpToDate(SkeletalMesh, MirrorDataTable, SkeletonGuid, VirtualBoneGuid));

	// A skeleton hierarchy change regenerates the skeleton GUID, and a virtual bone change regenerates the virtual bone GUID
	CHECK_FALSE(Cache.IsUpToDate(SkeletalMesh, MirrorDataTable, FGuid::NewGuid(), VirtualBoneGuid));
	CHECK_FALSE(Cache.IsUpToDate(SkeletalMesh, MirrorDataTable, SkeletonGuid, FGuid::NewGuid()));

	Cache.Clear();
	CHECK_FALSE(Cache.IsUpToDate(SkeletalMesh, MirrorDataTable, SkeletonGuid, VirtualBoneGuid));
}

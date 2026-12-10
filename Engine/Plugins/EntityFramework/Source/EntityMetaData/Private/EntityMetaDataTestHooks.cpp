// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The state of the entity metadata test hooks of the EntityMetaData module (EntityMetaDataTestHooksPrivate.h): the work counters, the
 * entities a compose touched while a test records them, the hook called while a class is read, and the calls the product code makes into them.
 * Compiled only with the automation tests, so that the product files hold no test state.
 */

#include "EntityMetaDataTestHooksPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::EntityMetaData
{

/** See StartCapturingComposedEntities. Game thread only, as composing. */
static bool GRecordComposedEntities = false;
static TArray<FSoftObjectPath> GComposedEntities;

/** See SetDuringClassRead. Game thread only, as the class metadata. */
static TFunction<void(const FTopLevelAssetPath& ClassPath)> GDuringClassRead;

Tests::Hooks::FWorkCounts& Tests::Hooks::GetWorkCounts()
{
	static FWorkCounts Counts;
	return Counts;
}

void Tests::Hooks::StartCapturingComposedEntities()
{
	check(IsInGameThread());
	GComposedEntities.Reset();
	GRecordComposedEntities = true;
}

TArray<FSoftObjectPath> Tests::Hooks::TakeCapturedComposedEntities()
{
	check(IsInGameThread());
	GRecordComposedEntities = false;
	return MoveTemp(GComposedEntities);
}

void Tests::Hooks::CaptureComposedEntity(const FSoftObjectPath& InEntityPath)
{
	if (GRecordComposedEntities)
	{
		GComposedEntities.Add(InEntityPath);
	}
}

void Tests::Hooks::SetDuringClassRead(TFunction<void(const FTopLevelAssetPath& ClassPath)> InHook)
{
	GDuringClassRead = MoveTemp(InHook);
}

void Tests::Hooks::CallDuringClassRead(const FTopLevelAssetPath& InClassPath)
{
	if (GDuringClassRead)
	{
		GDuringClassRead(InClassPath);
	}
}

} // namespace UE::EntityMetaData

#endif // WITH_DEV_AUTOMATION_TESTS

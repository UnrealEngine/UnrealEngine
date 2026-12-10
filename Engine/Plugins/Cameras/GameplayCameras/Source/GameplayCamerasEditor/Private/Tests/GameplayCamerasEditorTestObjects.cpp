// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/GameplayCamerasEditorTestObjects.h"

#include "Serialization/Archive.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayCamerasEditorTestObjects)

void UK2Node_SerializeTrackerTest::Serialize(FArchive& Ar)
{
	// Same condition as UK2Node::Serialize uses to run FixupPinStringDataReferences.
	if (Ar.IsSaving() && Ar.IsObjectReferenceCollector())
	{
		bSerializedByReferenceCollector = true;
		bSerializedByReferenceCollectorWhileSavingPackage |= UE::IsSavingPackage();
	}

	Super::Serialize(Ar);
}

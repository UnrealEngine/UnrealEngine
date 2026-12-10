// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataTestPayloadComponent.h"

#include "UObject/ObjectSaveContext.h"
#include "UObject/ObjectSaveOverride.h"
#include "UObject/Package.h"

#include "ComponentTestSuite.entity_metadata_test_payload_component.gen.ipp"

namespace verse
{
	ENTITY_METADATA_TEST_PAYLOAD_COMPONENT_IMPL()
}

void verse::entity_metadata_test_payload_component::CollectSaveOverrides(FObjectCollectSaveOverridesContext InSaveContext)
{
	Super::CollectSaveOverrides(InSaveContext);
	if (PayloadMode.Get() == 4 && IsTemplate() && !InSaveContext.IsCooking())
	{
		FObjectSaveOverride SaveOverride;
		SaveOverride.bForceTransient = true;
		InSaveContext.AddSaveOverride(this, SaveOverride);
	}
}


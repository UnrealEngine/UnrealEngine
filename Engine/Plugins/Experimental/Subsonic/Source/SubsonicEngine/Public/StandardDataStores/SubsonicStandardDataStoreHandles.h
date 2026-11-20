// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SubsonicDataStoreHandle.h"

#include "SubsonicStandardDataStoreHandles.generated.h"

// The handle types of the standard data stores (see SubsonicDataStoreHandle.h). They live apart from their data stores so an
// action header can address an object without including the data store, which includes action headers itself.
namespace UE::Subsonic
{
	// A generator source of USubsonicGeneratorSourceDataStore.
	USTRUCT(MinimalAPI, DisplayName = "Generator Source", meta = (Hidden, DefaultName = "Source"))
	struct FGeneratorSourceHandle : public Core::FDataStoreHandle
	{
		GENERATED_BODY()
	};

	// An audio component of USubsonicAudioComponentDataStore, which MetaSound Template actions also play on.
	USTRUCT(MinimalAPI, DisplayName = "Audio Component", meta = (Hidden, DefaultName = "Component"))
	struct FAudioComponentHandle : public Core::FDataStoreHandle
	{
		GENERATED_BODY()
	};

	// An instanced mix of USubsonicControlBusMixDataStore.
	USTRUCT(MinimalAPI, DisplayName = "Control Bus Mix", meta = (Hidden, DefaultName = "Mix"))
	struct FControlBusMixHandle : public Core::FDataStoreHandle
	{
		GENERATED_BODY()
	};
} // namespace UE::Subsonic

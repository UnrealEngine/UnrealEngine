// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "SubsonicDataStoreHandle.h"

#include "SubsonicStandardDataStoreHandles.generated.h"

// The handle types of the standard data stores (see SubsonicDataStoreHandle.h). They live apart from their data stores so an
// action header can address an object without including the data store, which includes action headers itself.
namespace UE::Subsonic
{
	// A generator source of USubsonicGeneratorSourceDataStore.
	USTRUCT(MinimalAPI, DisplayName = "Source", meta = (Hidden, DefaultName = "Source", PluralName = "Sources"))
	struct FGeneratorSourceHandle : public Core::FDataStoreHandle
	{
		GENERATED_BODY()
	};

	// A sound of USubsonicActiveSoundDataStore, which MetaSound Template actions also play on.
	USTRUCT(MinimalAPI, DisplayName = "Sound", meta = (Hidden, DefaultName = "Sound", PluralName = "Sounds"))
	struct FActiveSoundHandle : public Core::FDataStoreHandle
	{
		GENERATED_BODY()
	};

	// An instanced mix of USubsonicControlBusMixDataStore.
	USTRUCT(MinimalAPI, DisplayName = "Control Bus Mix", meta = (Hidden, DefaultName = "Mix", PluralName = "Control Bus Mixes"))
	struct FControlBusMixHandle : public Core::FDataStoreHandle
	{
		GENERATED_BODY()
	};
} // namespace UE::Subsonic

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Perception/AISenseConfig_Sight.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SightDetectorConfig.generated.h"

namespace verse
{
	class component;
}

/** Sight config whose cone comes from a sight_detector_component, written as the sense takes the config. */
UCLASS(MinimalAPI)
class USightDetectorConfig : public UAISenseConfig_Sight
{
	GENERATED_BODY()

public:
	/** Binds this config to the detector it reads its cone from. */
	void Initialize(verse::component* InDetector);

	/** Writes the detector's current cone onto this config. */
	void SyncFromDetector();

	/** Whether the detector's cone shape differs from what this config currently holds. */
	bool DiffersFromDetector() const;

private:
	/** The sight config fields this config derives from the detector. */
	struct FDetectorCone
	{
		float PeripheralVisionAngleDegrees = 0.f;
		float LosePeripheralVisionAngleDegrees = 0.f;
		float SightRadius = 0.f;
		float LoseSightRadius = 0.f;
		float NearClippingRadius = 0.f;
	};

	/** Maps the detector's cone onto sight config fields. @return False if the detector has died. */
	bool ReadDetectorCone(FDetectorCone& OutCone) const;

	/** The detector this config reads. Weak; the registry decides how long the detector lives. */
	TWeakObjectPtr<verse::component> Detector;
};

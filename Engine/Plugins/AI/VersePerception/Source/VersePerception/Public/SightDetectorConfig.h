// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Perception/AISenseConfig_Sight.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SightDetectorConfig.generated.h"

namespace verse
{
	class component;
}

namespace UE::VersePerception
{
	/** A sight_detector_component's cone in the units and clamps the sight sense applies. */
	struct FSightDetectorCone
	{
		/** HalfAngle, clamped to 0..180. */
		float PeripheralVisionAngleDegrees = 0.f;

		/** HalfAngle plus HysteresisAngle. */
		float LosePeripheralVisionAngleDegrees = 0.f;

		/** Range, clamped at zero. */
		float SightRadius = 0.f;

		/** Range plus HysteresisRange. */
		float LoseSightRadius = 0.f;

		/** NearClipRadius, clamped at zero. */
		float NearClippingRadius = 0.f;
	};

	/** Reads Detector's cone in the units and clamps the sight sense applies. @return False if Detector is not a sight_detector_component. */
	VERSEPERCEPTION_API bool ReadSightDetectorCone(const verse::component* Detector, FSightDetectorCone& OutCone);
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
	/** The detector this config reads. Weak; the registry decides how long the detector lives. */
	TWeakObjectPtr<verse::component> Detector;
};

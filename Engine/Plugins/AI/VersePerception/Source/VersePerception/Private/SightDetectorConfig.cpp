// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SightDetectorConfig.h"

#include "Component.h"
#include "SightPerceptionComponents.h"

void USightDetectorConfig::Initialize(verse::component* InDetector)
{
	Detector = InDetector;

	//Team filters should be handled in verse now, not native so sense everything.
	DetectionByAffiliation = FAISenseAffiliationFilter(/*Enemies*/ true, /*Neutrals*/ true, /*Friendlies*/ true);

	// A positive value skips the cone and the occlusion trace for an already-seen emitter.
	AutoSuccessRangeFromLastSeenLocation = FAISystem::InvalidRange;

	// Added to the authored Range, and moves the cone's apex behind the detector.
	PointOfViewBackwardOffset = 0.f;

	SyncFromDetector();
}

bool UE::VersePerception::ReadSightDetectorCone(const verse::component* Detector, FSightDetectorCone& OutCone)
{
	const verse::sight_detector_component* DetectorComp = Cast<verse::sight_detector_component>(Detector);
	if (!DetectorComp)
	{
		return false;
	}

	// sight_detector_component documents HalfAngle as clamped to 0..pi, and nothing enforces it on write.
	const double HalfAngleRadians = FMath::Clamp(DetectorComp->HalfAngle.Get(), 0.0, UE_DOUBLE_PI);
	const float HalfAngleDegrees = FMath::RadiansToDegrees(static_cast<float>(HalfAngleRadians));
	// Clamped at zero: the lose threshold sits outside the acquire threshold.
	const double HysteresisAngleRadians = FMath::Max(DetectorComp->HysteresisAngle.Get(), 0.0);
	const float HysteresisAngleDegrees = FMath::RadiansToDegrees(static_cast<float>(HysteresisAngleRadians));

	OutCone.PeripheralVisionAngleDegrees = HalfAngleDegrees;
	OutCone.LosePeripheralVisionAngleDegrees = HalfAngleDegrees + HysteresisAngleDegrees;
	// Clamped at zero; both radii are squared before use.
	OutCone.SightRadius = static_cast<float>(FMath::Max(DetectorComp->Range.Get(), 0.0));
	OutCone.LoseSightRadius = OutCone.SightRadius + static_cast<float>(FMath::Max(DetectorComp->HysteresisRange.Get(), 0.0));
	OutCone.NearClippingRadius = static_cast<float>(FMath::Max(DetectorComp->NearClipRadius.Get(), 0.0));
	return true;
}

void USightDetectorConfig::SyncFromDetector()
{
	UE::VersePerception::FSightDetectorCone Cone;
	if (!UE::VersePerception::ReadSightDetectorCone(Detector.Get(), Cone))
	{
		// A dead detector keeps the cone it last had. Its listener is on its way out either way.
		return;
	}

	PeripheralVisionAngleDegrees = Cone.PeripheralVisionAngleDegrees;
	LosePeripheralVisionAngleDegrees = Cone.LosePeripheralVisionAngleDegrees;
	SightRadius = Cone.SightRadius;
	LoseSightRadius = Cone.LoseSightRadius;
	NearClippingRadius = Cone.NearClippingRadius;
}

bool USightDetectorConfig::DiffersFromDetector() const
{
	UE::VersePerception::FSightDetectorCone Cone;
	if (!UE::VersePerception::ReadSightDetectorCone(Detector.Get(), Cone))
	{
		return false;
	}

	// Exact: the listener is re-digested only when the shape actually changes.
	return PeripheralVisionAngleDegrees != Cone.PeripheralVisionAngleDegrees
		|| LosePeripheralVisionAngleDegrees != Cone.LosePeripheralVisionAngleDegrees
		|| SightRadius != Cone.SightRadius
		|| LoseSightRadius != Cone.LoseSightRadius
		|| NearClippingRadius != Cone.NearClippingRadius;
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Features/IModularFeature.h"

class SWidget;
struct FCollisionObjectQueryParams;
struct FCollisionResponseParams;
struct FHitResult;

/** Enum to describe type of the query */
namespace ECAQueryType
{
	enum Type
	{
		Raycast,
		GeomSweep,
		GeomOverlap
	};
}

/** Enum to describe shape of the query */
namespace ECAQueryShape
{
	enum Type
	{
		Sphere,
		Box,
		Capsule,
		Convex
	};
}

/** Enum to describe the mode of query performed */
namespace ECAQueryMode
{
	enum Type
	{
		Test,
		Single,
		Multi
	};
}

class ICollisionAnalyzer : public IModularFeature
{
public:
	/** Modular feature name under which the collision analyzer implementation is registered. */
	static ENGINE_API const FName FeatureName;

	/** Virtual destructor */
	virtual ~ICollisionAnalyzer() = default;

	/** */
	virtual void CaptureQuery(
		const FVector& Start,
		const FVector& End,
		const FQuat& Rot,
		ECAQueryType::Type QueryType,
		ECAQueryShape::Type QueryShape,
		ECAQueryMode::Type QueryMode,
		const FVector& Dims,
		ECollisionChannel TraceChannel,
		const struct FCollisionQueryParams& Params,
		const FCollisionResponseParams&	ResponseParams,
		const FCollisionObjectQueryParams&	ObjectParams,
		const TArray<FHitResult>& Results,
		const TArray<FHitResult>& TouchAllResults,
		double CPUTime) = 0;

	/** Returns a new Collision Analyzer widget. */
	virtual TSharedPtr<SWidget> SummonUI() = 0;

	/** */
	virtual void TickAnalyzer(UWorld* InWorld) = 0;

	/** */
	virtual bool IsRecording() = 0;
};

/**
 * Returns the registered collision analyzer, loading the CollisionAnalyzer module on demand.
 * Replaces the former FCollisionAnalyzerModule::Get(); decouples Engine from the CollisionAnalyzer module.
 */
ENGINE_API ICollisionAnalyzer* GetCollisionAnalyzer();

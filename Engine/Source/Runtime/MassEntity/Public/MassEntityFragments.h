// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityElementTypes.h"

#include "MassEntityFragments.generated.h"

USTRUCT()
struct FTransformFragment : public FMassFragment
{
	GENERATED_BODY()

	FTransformFragment() = default;
	FTransformFragment(const FTransform& InTransform)
		: Transform(InTransform)
	{
	}

	const FTransform& GetTransform() const
	{
		return Transform;
	}

	void SetTransform(const FTransform& InTransform)
	{
		Transform = InTransform;
	}

	FTransform& GetMutableTransform()
	{
		return Transform;
	}

protected:
	UPROPERTY(Transient)
	FTransform Transform;
};


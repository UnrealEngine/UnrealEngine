// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SceneComponent.h"
#include "Components/SplineComponent.h"
#include "GameFramework/Actor.h"
#include "SplineNavModifierComponent.h"
#include "NavigationSplineModifierTestActor.generated.h"

/** Native-component fixture for the spline nav modifier reference tests. */
UCLASS(Transient, NotPlaceable)
class ANavigationSplineModifierTestActor final : public AActor
{
	GENERATED_BODY()

public:
	ANavigationSplineModifierTestActor()
	{
		RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

		Spline = CreateDefaultSubobject<USplineComponent>(TEXT("Spline"));
		Spline->SetupAttachment(RootComponent);

		USplineComponent* ArraySpline = CreateDefaultSubobject<USplineComponent>(TEXT("ArraySpline"));
		ArraySpline->SetupAttachment(RootComponent);
		ArraySplines.Add(ArraySpline);

		Modifier = CreateDefaultSubobject<USplineNavModifierComponent>(TEXT("Modifier"));

		LockedModifier = CreateDefaultSubobject<USplineNavModifierComponent>(TEXT("LockedModifier"));
		LockedModifier->bEditableWhenInherited = false;
	}

	/** Named by its variable: the picker lists it and the reference it builds resolves. */
	UPROPERTY(VisibleAnywhere, Category = "Test")
	TObjectPtr<USplineComponent> Spline;

	/** Held only by an array: the picker lists it, but the reference it builds names the array, which does not resolve. */
	UPROPERTY(VisibleAnywhere, Category = "Test")
	TArray<TObjectPtr<USplineComponent>> ArraySplines;

	UPROPERTY(VisibleAnywhere, Category = "Test")
	TObjectPtr<USplineNavModifierComponent> Modifier;

	/** Its archetype is not editable when inherited, so its Nav Modifier Spline row is disabled on instances. */
	UPROPERTY(VisibleAnywhere, Category = "Test")
	TObjectPtr<USplineNavModifierComponent> LockedModifier;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/PrimitiveComponent.h"
#include "AvaTickerComponent.generated.h"

#define UE_API AVALANCHE_API

USTRUCT()
struct FAvaTickerElement
{
	GENERATED_BODY()

	FAvaTickerElement() = default;

	UE_API explicit FAvaTickerElement(AActor* InActor);

	UE_API bool operator==(const FAvaTickerElement& InOther) const;

	/** Sets the game and editor visibility of the element */
	void SetVisibility(bool bInVisible);

	/** Retrieves the world space location of the element */
	FVector GetElementLocation() const;

	/** Moves the given element to the given world space location */
	void SetLocation(const FVector& InLocation);

	/** Moves the given element by the given displacement vector */
	void Displace(const FVector& InDisplacement);

	/** Destroys the element */
	void Destroy();

	/** Gets the bounds for the element */
	void GetBounds(FVector& OutOrigin, FVector& OutExtents) const;

	/** Actor mapped to this ticker element */
	UPROPERTY()
	TObjectPtr<AActor> Actor;
};

UCLASS(MinimalAPI, Blueprintable, DisplayName="Motion Design Ticker Component")
class UAvaTickerComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UE_API UAvaTickerComponent();

	/** Adds the given actor to the queue */
	UFUNCTION(BlueprintCallable, Category="Ticker")
	UE_API void QueueActor(AActor* InActor);

	UFUNCTION(BlueprintPure, Category="Ticker")
	FVector GetStartLocation() const
	{
		return StartLocation;
	}

	UFUNCTION(BlueprintCallable, Category="Ticker")
	UE_API void SetStartLocation(const FVector& InStartLocation);

	UFUNCTION(BlueprintPure, Category="Ticker")
	double GetDestroyDistance() const
	{
		return DestroyDistance;
	}

	UFUNCTION(BlueprintCallable, Category="Ticker")
	UE_API void SetDestroyDistance(double InDestroyDistance);

	UFUNCTION(BlueprintPure, Category="Ticker")
	FVector GetVelocity() const
	{
		return Velocity;
	}

	UFUNCTION(BlueprintCallable, Category="Ticker")
	UE_API void SetVelocity(const FVector& InVelocity);

	UFUNCTION(BlueprintPure, Category="Ticker")
	double GetPadding() const
	{
		return Padding;
	}

	UFUNCTION(BlueprintCallable, Category="Ticker")
	UE_API void SetPadding(double InPadding);

	//~ Begin UPrimitiveComponent
	UE_API virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	//~ End UPrimitiveComponent

	//~ Begin USceneComponent
	UE_API virtual FBoxSphereBounds CalcBounds(const FTransform& InLocalToWorld) const override;
	//~ End USceneComponent

	//~ Begin UActorComponent
	UE_API virtual void TickComponent(float InDeltaTime, ELevelTick InTickType, FActorComponentTickFunction* InThisTickFunction) override;
	//~ End UActorComponent

protected:
	/** Retrieves the start location transformed to World Space */
	FVector GetWorldStartLocation() const;

	/** Retrieves the destroy displacement transformed to World Space */
	FVector GetWorldDestroyDisplacement() const;

	/** Retrieves the velocity transformed to World Space */
	FVector GetWorldVelocity() const;

	/** Removes the first element from the queue and activates it if the last active element isn't on the way */
	void TryDequeueElement();

	/** Updates the active elements to move with the given velocity */
	void UpdateActiveElements(float InDeltaTime);

	/** Elements being moved by this ticker */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient)
	TArray<FAvaTickerElement> ActiveElements;

	/** Elements currently hidden, awaiting to become available */
	UPROPERTY(Transient, DuplicateTransient, TextExportTransient)
	TArray<FAvaTickerElement> QueuedElements;

	/** The start location (in local space) where active elements start at */
	UPROPERTY(EditAnywhere, Category="Ticker", meta=(AllowPrivateAccess="true"))
	FVector StartLocation = FVector(0, 500, 0);

	/** The distance the last part of the active element must cross before it gets destroyed */
	UPROPERTY(EditAnywhere, Category="Ticker", meta=(AllowPrivateAccess="true"))
	double DestroyDistance = 1000.0;

	/** The velocity (in local space) to move the active elements at */
	UPROPERTY(EditAnywhere, Category="Ticker", meta=(AllowPrivateAccess="true"))
	FVector Velocity = FVector(0, -200, 0);

	/** Padding between the active ticker elements */
	UPROPERTY(EditAnywhere, Category="Ticker", meta=(AllowPrivateAccess="true"))
	double Padding = 30.0;
};

#undef UE_API

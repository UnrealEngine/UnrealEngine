// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"

#include "SimProxyTestCharacter.generated.h"

/** Movement of the sim-proxy test character: the server places it by hand, and a proxy can leave its capsule where replicated movement put it. */
UCLASS()
class UCadenceSimProxyTestMovement : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	UCadenceSimProxyTestMovement();

	/** Whether a proxy's capsule only moves when replicated movement arrives, as a proxy that is not fully simulated; false simulates it forward every tick. */
	static bool bLeaveCapsuleToUpdates;

	/** Server: puts the character at a pose with a velocity and stamps the move, so it replicates as a movement update the proxies smooth. */
	void ServerPlace(const FVector& Location, const FRotator& Rotation, const FVector& InVelocity);

	/** Server: crouches the character or stands it up where it is and stamps the move as ServerPlace does; its base stays in place, or with bKeepBase false its centre. */
	void ServerSetCrouched(bool bCrouched, bool bKeepBase);

	virtual void SimulateMovement(float DeltaTime) override;
	virtual bool CanCrouchInCurrentState() const override;
};

/** A character whose proxies smooth linearly between movement updates, which nothing possesses: every client's copy is a simulated proxy. */
UCLASS()
class ACadenceSimProxyTestCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	explicit ACadenceSimProxyTestCharacter(const FObjectInitializer& ObjectInitializer);
};

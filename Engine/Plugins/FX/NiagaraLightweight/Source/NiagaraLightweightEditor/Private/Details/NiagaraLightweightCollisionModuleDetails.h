// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IDetailCustomization.h"
#include "Input/Reply.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Modules/NiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision.h"
#include "UObject/WeakObjectPtr.h"

class FNiagaraLightweightCollisionModuleDetails : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	FReply OnGenerateBoxClicked();

private:
	FVector3f							BoxOrigin = FVector3f::ZeroVector;
	FVector3f							BoxExtent = FVector3f(500.0f);
	FRotator3f							BoxRotation = FRotator3f::ZeroRotator;
	ENiagaraLightweightCollisionSide	BoxSide = ENiagaraLightweightCollisionSide::Inside;

	TWeakObjectPtr<UNiagaraStatelessModule_SolveVelocitiesAndForcesWithCollision> WeakModule;
};

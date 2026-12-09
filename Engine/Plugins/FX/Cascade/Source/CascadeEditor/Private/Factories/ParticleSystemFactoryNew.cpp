// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Factories/ParticleSystemFactoryNew.h"

#include "HAL/IConsoleManager.h"
#include "Particles/ParticleSystem.h"

namespace ParticleSystemFactoryNewPrivate
{
	static bool GAllowCreateNew = true;
	static FAutoConsoleVariableRef CVarAllowCreateNew(
		TEXT("fx.Cascade.AllowCreateNew"),
		GAllowCreateNew,
		TEXT("When false, Cascade particle systems cannot be created from the editor's new-asset menus."),
		ECVF_Default);
}

UParticleSystemFactoryNew::UParticleSystemFactoryNew(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SupportedClass = UParticleSystem::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

bool UParticleSystemFactoryNew::CanCreateNew() const
{
	return ParticleSystemFactoryNewPrivate::GAllowCreateNew && Super::CanCreateNew();
}

UObject* UParticleSystemFactoryNew::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UObject>(InParent, Class, Name, Flags);
}

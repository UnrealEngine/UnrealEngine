// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindForceComponent.h"

#include "DynamicWindSubsystem.h"
#include "Engine/World.h"

UDynamicWindForceComponent::UDynamicWindForceComponent()
{
	PrimaryComponentTick.bCanEverTick          = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;

	bWantsOnUpdateTransform = true;

	// Wind forces don't participate in collision; they're a spatial query primitive only.
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetCollisionResponseToAllChannels(ECR_Ignore);

	// Default visualization color so the wireframe sphere reads as "wind force" in the editor.
	ShapeColor = FColor(80, 200, 230);
	SphereRadius = 800.0f;
}

void UDynamicWindForceComponent::SetStrength(float InStrength)
{
	const float Clamped = FMath::Max(InStrength, 0.0f);
	if (FMath::IsNearlyEqual(Strength, Clamped))
	{
		return;
	}
	Strength = Clamped;
	PushUpdate();
}

void UDynamicWindForceComponent::SetFalloffPower(float InFalloffPower)
{
	const float Clamped = FMath::Clamp(InFalloffPower, 0.5f, 4.0f);
	if (FMath::IsNearlyEqual(FalloffPower, Clamped))
	{
		return;
	}
	FalloffPower = Clamped;
	PushUpdate();
}

void UDynamicWindForceComponent::OnRegister()
{
	Super::OnRegister();

	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return;
	}

	RegisterWithSubsystem();
	SetComponentTickEnabled(ShouldTick());
}

void UDynamicWindForceComponent::OnUnregister()
{
	UnregisterFromSubsystem();
	Super::OnUnregister();
}

void UDynamicWindForceComponent::OnUpdateTransform(EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
{
	Super::OnUpdateTransform(UpdateTransformFlags, Teleport);
	PushUpdate();
}

void UDynamicWindForceComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (!Handle.IsValid())
	{
		return;
	}

	if (StrengthVarianceAmount <= 0.0f || StrengthVarianceFrequency <= 0.0f)
	{
		return;
	}

	const FVector WorldPos = GetComponentLocation();
	const float WorldTime  = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	const float Phase = WorldTime * StrengthVarianceFrequency
	                  + WorldPos.X * 0.013f + WorldPos.Y * 0.029f + WorldPos.Z * 0.041f;
	const float Wave  = FMath::Cos(UE_PI * Phase) * FMath::Cos(3.0f * UE_PI * Phase)
	                  * FMath::Cos(5.0f * UE_PI * Phase) * FMath::Cos(7.0f * UE_PI * Phase);

	FDynamicWindForceParameters Snapshot;
	Snapshot.Origin        = WorldPos;
	Snapshot.Radius        = GetScaledSphereRadius();
	Snapshot.Strength      = FMath::Max(Strength * (1.0f + Wave * StrengthVarianceAmount), 0.0f);
	Snapshot.FalloffPower  = FalloffPower;

	if (UWorld* World = GetWorld())
	{
		if (UDynamicWindSubsystem* Subsystem = World->GetSubsystem<UDynamicWindSubsystem>())
		{
			Subsystem->UpdateForce(Handle, Snapshot);
		}
	}
}

#if WITH_EDITOR
void UDynamicWindForceComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	SetComponentTickEnabled(ShouldTick());
	PushUpdate();
}
#endif

bool UDynamicWindForceComponent::ShouldTick() const
{
	return StrengthVarianceAmount > 0.0f && StrengthVarianceFrequency > 0.0f;
}

FDynamicWindForceParameters UDynamicWindForceComponent::BuildParameters() const
{
	FDynamicWindForceParameters Params;
	Params.Origin       = GetComponentLocation();
	Params.Radius       = GetScaledSphereRadius();
	Params.Strength     = Strength;
	Params.FalloffPower = FalloffPower;
	return Params;
}

void UDynamicWindForceComponent::RegisterWithSubsystem()
{
	if (Handle.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UDynamicWindSubsystem* Subsystem = World->GetSubsystem<UDynamicWindSubsystem>();
	if (!Subsystem)
	{
		return;
	}

	Handle = Subsystem->RegisterForce(BuildParameters());
}

void UDynamicWindForceComponent::UnregisterFromSubsystem()
{
	if (!Handle.IsValid())
	{
		return;
	}

	if (UWorld* World = GetWorld())
	{
		if (UDynamicWindSubsystem* Subsystem = World->GetSubsystem<UDynamicWindSubsystem>())
		{
			Subsystem->ReleaseForce(Handle);
		}
	}

	Handle = {};
}

void UDynamicWindForceComponent::PushUpdate()
{
	if (!Handle.IsValid())
	{
		return;
	}

	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UDynamicWindSubsystem* Subsystem = World->GetSubsystem<UDynamicWindSubsystem>();
	if (!Subsystem)
	{
		return;
	}

	Subsystem->UpdateForce(Handle, BuildParameters());
}

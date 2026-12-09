// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGVolume.h"
#include "PCGComponent.h"
#include "PCGComponentBase.h"
#include "PCGGraph.h"
#include "Helpers/PCGHelpers.h"

#include "Components/BrushComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGVolume)

APCGVolume::APCGVolume(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PCGComponentBase = CreateDefaultSubobject<UPCGComponentBase, UPCGComponent>("PCG Component");
	PCGComponent = Cast<UPCGComponent>(PCGComponentBase.Get());

	if (PCGHelpers::IsNewObjectAndNotDefault(this, /*bCheckHierarchy=*/true))
	{
		if (UBrushComponent* MyBrushComponent = GetBrushComponent())
		{
			MyBrushComponent->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
			MyBrushComponent->SetGenerateOverlapEvents(false);
		}
	}
}

#if WITH_EDITOR
bool APCGVolume::GetReferencedContentObjects(TArray<UObject*>& Objects) const
{
	Super::GetReferencedContentObjects(Objects);
	
	const UPCGComponentBase* ThisPCGComponentBase = GetPCGComponentBase();

	if (ThisPCGComponentBase)
	{
		if (UPCGGraph* PCGGraph = ThisPCGComponentBase->GetGraph())
		{
			Objects.Add(PCGGraph);
		}
	}
	return true;
}
#endif // WITH_EDITOR

UPCGComponentBase* APCGVolume::GetPCGComponentBase() const
{
	return PCGComponent ? PCGComponent.Get() : PCGComponentBase.Get();
}

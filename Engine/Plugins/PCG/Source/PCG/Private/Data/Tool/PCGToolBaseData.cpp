// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Data/Tool/PCGToolBaseData.h"

#include "PCGComponentBase.h"
#include "PCGContext.h"
#include "Helpers/PCGDynamicTrackingHelpers.h"

#include "GameFramework/Actor.h"

#if WITH_EDITOR
#include "InteractiveTool.h"
#endif

bool FPCGInteractiveToolWorkingData::IsInitialized() const
{
	return WorkingDataIdentifier.IsValid() && !WorkingDataIdentifier.IsNone();
}

bool FPCGInteractiveToolWorkingData::IsValid() const
{
	return true;
}

void FPCGInteractiveToolWorkingData::InitializeRuntimeElementData(FPCGContext* InContext) const
{
}

#if WITH_EDITOR
void FPCGInteractiveToolWorkingData::Initialize(const FPCGInteractiveToolWorkingDataContext& Context)
{
	ensureMsgf(Context.OwningPCGComponent.IsValid() && Context.OwningActor.IsValid(), TEXT("Owning PCG Component or Owning Actor invalid! This should never happen so an assumption was hurt."));
	ensureMsgf(Context.WorkingDataIdentifier.Label.IsNone() == false && Context.WorkingDataIdentifier.Label.IsValid(), TEXT("WorkingDataIdentifier needs to be set when initializing tool data."));
	WorkingDataIdentifier = Context.WorkingDataIdentifier.Label;
	
	InitializeInternal(Context);
}

void FPCGInteractiveToolWorkingData::InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context)
{
}

void FPCGInteractiveToolWorkingData::OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context)
{
}

void FPCGInteractiveToolWorkingData::OnToolApply(const FPCGInteractiveToolWorkingDataContext& Context)
{
	GeneratedResources.Finalize();
	OnToolShutdown(Context);
}

void FPCGInteractiveToolWorkingData::OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context)
{
	GeneratedResources.Cleanup();
	OnToolShutdown(Context);
}

void FPCGInteractiveToolWorkingDataGeneratedResources::Finalize()
{
	for (TWeakObjectPtr<UActorComponent> GeneratedComponent : GeneratedComponents)
	{
		if (GeneratedComponent.IsValid())
		{
			GeneratedComponent->ClearFlags(RF_Transient);
		}
	}

	GeneratedComponents.Empty();
}

void FPCGInteractiveToolWorkingDataGeneratedResources::Cleanup()
{
	for (TWeakObjectPtr<UActorComponent> GeneratedComponent : GeneratedComponents)
	{
		if (GeneratedComponent.IsValid())
		{
			if (UPCGComponentBase* PCGComponent = Cast<UPCGComponentBase>(GeneratedComponent))
			{
				IPCGGraphExecutionState::FCleanupParams CleanupParams;
				CleanupParams.bReleaseManagedResources = true;
				PCGComponent->GetExecutionState().Cleanup(CleanupParams);
			}

			GeneratedComponent->DestroyComponent();
		}
	}

	GeneratedComponents.Empty();
}

#endif // WITH_EDITOR

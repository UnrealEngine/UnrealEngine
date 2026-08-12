// Copyright Epic Games, Inc. All Rights Reserved.

#include "DownlinkBandwidthMeasurementToolSubsystem.h"
#include "BandwidthMeasurementTool.h"
#include "Misc/App.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DownlinkBandwidthMeasurementToolSubsystem)

DEFINE_LOG_CATEGORY(LogDownlinkBandwidthMeasurementTool);

bool UDownlinkBandwidthMeasurementToolSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (!FApp::CanEverRender() || IsRunningDedicatedServer())
	{
		return false;
	}

	// Only create an instance if there is no game-side override implementation
	TArray<UClass*> ChildClasses;
	GetDerivedClasses(GetClass(), ChildClasses, false);
	if (ChildClasses.Num() > 0)
	{
		return false;
	}

	return Super::ShouldCreateSubsystem(Outer);
}

void UDownlinkBandwidthMeasurementToolSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	//No call to Super needed

	UGameInstance* GameInstance = GetGameInstance();
	if (!ensureMsgf(GameInstance, TEXT("GameInstance not valid for UDownlinkBandwidthMeasurementToolSubsystem")))
	{
		return;
	}
	
	// For cases where there is no game-side override of this class, we allow Downloading by default.
	// Licensees should override this Initialize function and not call the super so they can control configuration manually
	FBandwidthMeasurementTool& BandwidthMeasurementTool = FBandwidthMeasurementTool::Get();
	BandwidthMeasurementTool.SetDownloadingAllowed(true);
	BandwidthMeasurementTool.PerformInitialConfiguration();
	
	UE_LOGF(LogDownlinkBandwidthMeasurementTool, Log, "UDownlinkBandwidthMeasurementToolSubsystem Initialized");
}

void UDownlinkBandwidthMeasurementToolSubsystem::Deinitialize()
{
	//No call to Super needed
}

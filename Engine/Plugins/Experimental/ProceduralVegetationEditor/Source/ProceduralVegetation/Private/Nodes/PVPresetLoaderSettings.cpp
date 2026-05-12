// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPresetLoaderSettings.h"
#include "PCGContext.h"
#include "PVCommon.h"

#define LOCTEXT_NAMESPACE "PVPresetLoaderSettings"

UPVPresetLoaderSettings::UPVPresetLoaderSettings()
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		bExposeToLibrary = false;
	}
#endif
}

#if WITH_EDITOR
FText UPVPresetLoaderSettings::GetCategoryOverride() const
{
	return PV::Categories::Development;
}

FText UPVPresetLoaderSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("NodeTitle", "[DEPRECATED] Procedural Vegetation Preset Loader");
}

FText UPVPresetLoaderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("NodeTooltip", "DEPRECATED: This node no longer produces output. Use the Grower node to create new growth data, or reference existing subgraph assets directly.");
}
#endif

TArray<FPCGPinProperties> UPVPresetLoaderSettings::InputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

TArray<FPCGPinProperties> UPVPresetLoaderSettings::OutputPinProperties() const
{
	return TArray<FPCGPinProperties>();
}

FPCGElementPtr UPVPresetLoaderSettings::CreateElement() const
{
	return MakeShared<FPVPresetLoaderElement>();
}

bool FPVPresetLoaderElement::ExecuteInternal(FPCGContext* InContext) const
{
	return true;
}

#undef LOCTEXT_NAMESPACE

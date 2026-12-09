// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionEditRegionHighlight.h"

#include "Components/PrimitiveComponent.h"
#include "MeshPartitionIsolationShading.h"
#include "MeshPartitionModelingSettings.h"

namespace UE::MeshPartition
{
FEditRegionHighlight::FEditRegionHighlight() = default;

FEditRegionHighlight::~FEditRegionHighlight()
{
	End();
}

void FEditRegionHighlight::Begin(const UObject& InOwner)
{
	if (!SettingChangedHandle.IsValid())
	{
		UMeshPartitionModelingSettings* const Settings = UMeshPartitionModelingSettings::Get();

		BoundSettings = Settings;
		SettingChangedHandle = Settings->OnHighlightEditingRegionChanged().AddWeakLambda(&InOwner, [this](const bool)
		{
			Update();
		});
	}

	Update();
}

void FEditRegionHighlight::End()
{
	if (UMeshPartitionModelingSettings* const Settings = BoundSettings.Get())
	{
		Settings->OnHighlightEditingRegionChanged().Remove(SettingChangedHandle);
	}

	BoundSettings.Reset();
	SettingChangedHandle.Reset();

	// Destroying the shading removes the gray-out and restores the preview component.
	IsolationShading.Reset();
}

void FEditRegionHighlight::SetPreviewComponent(UPrimitiveComponent* const InPreviewComponent)
{
	PreviewComponent = InPreviewComponent;

	// Tools may configure their preview after the session started.
	if (SettingChangedHandle.IsValid())
	{
		Update();
	}
}

void FEditRegionHighlight::Update()
{
	UPrimitiveComponent* const Component = PreviewComponent.Get();

	if ((Component == nullptr) || !UMeshPartitionModelingSettings::Get()->GetHighlightEditingRegion())
	{
		// Kept rather than destroyed, so toggling back on doesn't reload the material.
		if (IsolationShading)
		{
			IsolationShading->Reset();
		}

		return;
	}

	if (!IsolationShading)
	{
		IsolationShading = MakeUnique<FIsolationShading>();
	}

	IsolationShading->Update(Component->GetWorld(), MakeArrayView(&Component, 1));
}
} // namespace UE::MeshPartition

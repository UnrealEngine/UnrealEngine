// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Drawing/BrushRingOverlayIndicator.h"

#include "Components/MeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ToolSetupUtil.h"

using namespace UE::Geometry;

FBrushRingOverlayIndicator::~FBrushRingOverlayIndicator()
{
	// Owning tools are expected to call Shutdown() from their own Shutdown. This destructor can run
	// during GC purge of the owning tool UObject, where mutating other UObjects / render state is
	// unsafe, so it must not call Shutdown() itself - the members just drop their references.
	ensureMsgf(!RingOverlayMID.IsValid() && !ActiveComponent.IsValid(),
		TEXT("FBrushRingOverlayIndicator destroyed without Shutdown() having been called"));
}

bool FBrushRingOverlayIndicator::SetActive(UMeshComponent* Component, UInteractiveToolManager* ToolManager, float RingPixelWidth)
{
	if (Component == nullptr)
	{
		SetInactive();
		return false;
	}

	if (!RingOverlayMID.IsValid())
	{
		if (bMaterialLoadFailed)
		{
			return false;
		}

		RingOverlayMID = TStrongObjectPtr<UMaterialInstanceDynamic>(ToolSetupUtil::GetDefaultBrushRingOverlayMaterial(ToolManager));

		if (!RingOverlayMID.IsValid())
		{
			// material asset unavailable; caller should fall back to a flat indicator. Latch the
			// failure so per-frame callers do not retry the synchronous load every tick.
			bMaterialLoadFailed = true;
			return false;
		}

		RingOverlayMID->SetScalarParameterValue(TEXT("RingPixelWidth"), RingPixelWidth);
	}

	// note: save/restore reads the raw OverlayMaterial field, not GetOverlayMaterial() - the getter
	// falls back to the mesh asset's default overlay material when the field is null, and restoring
	// that would turn "inherit from asset" into a baked-in per-component override
	if (ActiveComponent.Get() != Component)
	{
		SetInactive();
		UMaterialInterface* const CurrentOverlay = Component->OverlayMaterial;
		// If a competing save/restore mechanism left our ring material installed (possible when the
		// two mechanisms' activations are not nested), do not record it as the material to restore:
		// that would make SetInactive() a no-op and leave the ring installed permanently.
		PreviousOverlayMaterial = (CurrentOverlay == RingOverlayMID.Get()) ? nullptr : CurrentOverlay;
		Component->SetOverlayMaterial(RingOverlayMID.Get());
		ActiveComponent = Component;
	}
	else if (Component->OverlayMaterial != RingOverlayMID.Get())
	{
		// Something else replaced our overlay material since the last call; re-claim the overlay slot.
		// PreviousOverlayMaterial intentionally keeps the pre-activation overlay (not the replacement),
		// so SetInactive returns the component to its original state.
		Component->SetOverlayMaterial(RingOverlayMID.Get());
	}
	return true;
}

void FBrushRingOverlayIndicator::SetInactive()
{
	if (UMeshComponent* Component = ActiveComponent.Get())
	{
		// restore the previous overlay material, unless someone else has already replaced ours.
		// If the previous material was GC'd while we held the slot (nothing else referenced it),
		// Get() returns null and this intentionally just clears the overlay.
		if (Component->OverlayMaterial == RingOverlayMID.Get())
		{
			Component->SetOverlayMaterial(PreviousOverlayMaterial.Get());
		}
	}
	ActiveComponent = nullptr;
	PreviousOverlayMaterial = nullptr;
}

bool FBrushRingOverlayIndicator::IsActive() const
{
	// check the overlay slot too: something else may have displaced our material since the last
	// SetActive (the slot is re-claimed on the next SetActive call)
	const UMeshComponent* Component = ActiveComponent.Get();
	if (Component)
	{
		return Component->OverlayMaterial == RingOverlayMID.Get();
	}
	return false;
}

void FBrushRingOverlayIndicator::UpdateBrush(const FVector3d& CenterWorld, const FVector3d& AxisWorld,
	double RadiusWorld, double FalloffFraction, bool bCylinderRegion, double CapDistanceWorld)
{
	if (!RingOverlayMID.IsValid())
	{
		return;
	}

	// negative = uncapped; the material clips at dot(P - BrushCenter, BrushAxis) == -CapDistance, so a
	// large value pushes the cap plane out of range
	constexpr float UncappedCapDistance = 1.0e8f;
	const float CapDistance = (CapDistanceWorld >= 0.0) ? (float)CapDistanceWorld : UncappedCapDistance;

	RingOverlayMID->SetDoubleVectorParameterValue(TEXT("BrushCenter"), FVector4(CenterWorld, 0.0));
	RingOverlayMID->SetVectorParameterValue(TEXT("BrushAxis"), FLinearColor((float)AxisWorld.X, (float)AxisWorld.Y, (float)AxisWorld.Z, 0.0f));
	RingOverlayMID->SetScalarParameterValue(TEXT("BrushRadius"), (float)RadiusWorld);
	RingOverlayMID->SetScalarParameterValue(TEXT("FalloffFraction"), (float)FalloffFraction);
	RingOverlayMID->SetScalarParameterValue(TEXT("RegionType"), bCylinderRegion ? 1.0f : 0.0f);
	RingOverlayMID->SetScalarParameterValue(TEXT("CapDistance"), CapDistance);
}

void FBrushRingOverlayIndicator::SetLineColor(const FLinearColor& Color)
{
	if (RingOverlayMID.IsValid())
	{
		FLinearColor RingColor = Color;
		RingColor.A = 1.0f;
		RingOverlayMID->SetVectorParameterValue(TEXT("LineColor"), RingColor);
	}
}

void FBrushRingOverlayIndicator::Shutdown()
{
	SetInactive();
	RingOverlayMID.Reset();
}

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "Selection/DynamicMeshSelectables.h"
#include "Selection/GeometrySelectionVisualizer.h"
#include "Selections/GeometrySelection.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

#include "DynamicMeshSelectionVisualizerV2.generated.h"

struct FDynamicMeshChangeInfo;

namespace UE::Geometry
{
	class FDynamicMeshSelectionSceneViewExtension;
}

UCLASS(Transient)
class UDynamicMeshSelectionVisualizerV2 : public UObject, public IGeometrySelectionVisualizer
{
	GENERATED_BODY()

public:
	virtual void SetEnabled(bool bEnabledIn) override;
	virtual void SetInActiveTransformation(bool bInActiveTransformationIn) override;
	virtual void MarkDirty(UE::Geometry::EGeometrySelectionVisualizerDirtyFlags Flags) override;
	virtual void SetStyle(const UE::Geometry::FGeometrySelectionVisualizerStyle& Style) override;

	void Initialize(UWorld* World);
	void Shutdown();

	void HandleSelectablesChanged(
		const FDynamicMeshChangeInfo& ChangeInfo, UE::Geometry::FDynamicMeshSelectables& Selectables);

	bool IsSelectionDirty() const;
	bool IsHoverDirty() const;

	void SetLocalToWorld(const FTransform& LocalToWorld);
	void SetSelection(
		const UE::Geometry::FGeometrySelection& Selection, UE::Geometry::FDynamicMeshSelectables& Selectables);
	void SetHover(
		const UE::Geometry::FGeometrySelection& HoverPreview, const UE::Geometry::FGeometrySelection& CurrentSelection,
		UE::Geometry::FDynamicMeshSelectables& Selectables);

private:
	bool IsPresented() const
	{
		return bEnabled && bInActiveTransformation == false;
	}

	void SetSelectable(
		const UE::Geometry::FDynamicMeshSelectables::FSelectionMode& Mode,
		UE::Geometry::FDynamicMeshSelectables& Selectables);

	TSharedPtr<UE::Geometry::FDynamicMeshSelectionSceneViewExtension, ESPMode::ThreadSafe> ViewExtension;
	TOptional<UE::Geometry::FDynamicMeshSelectables::FSelectionMode> CurrentSelectionMode;

	UE::Geometry::EGeometrySelectionVisualizerDirtyFlags DirtyFlags =
		UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::None;

	bool bEnabled = false;
	bool bInActiveTransformation = false;
};

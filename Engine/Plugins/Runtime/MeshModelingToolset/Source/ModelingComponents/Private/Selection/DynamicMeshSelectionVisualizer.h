// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StaticArray.h"
#include "Selection/GeometrySelectionVisualizer.h"
#include "Selections/GeometrySelection.h"
#include "UDynamicMesh.h"
#include "UObject/Object.h"

#include "DynamicMeshSelectionVisualizer.generated.h"

class UMaterialInstanceDynamic;
class UPreviewGeometry;

USTRUCT()
struct FDynamicMeshElementSelectionParams
{
	GENERATED_BODY()
	TStaticArray<FString, 3> Identifiers {};
	float DepthBias = 0.0f;
	float LineThickness = 0.0f;
	float PointSize = 0.0f;
	FColor Color = FColor(0,0,0);
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SelectionFillColor = nullptr;
};

/**
 * UDynamicMeshSelectionVisualizer draws a selection using a UPreviewGeometry.
 *
 * This is the visualizer FBaseDynamicMeshSelector creates, and only that Selector calls the setters
 * below. It is deliberately private to ModelingComponents; external code goes through
 * UGeometrySelectionManager and IGeometrySelector.
 */
UCLASS(Transient)
class UDynamicMeshSelectionVisualizer : public UObject, public IGeometrySelectionVisualizer
{
	GENERATED_BODY()

public:

	//
	// IGeometrySelectionVisualizer API implementation
	//

	virtual void Initialize(UWorld* World) override;
	virtual void Shutdown() override;
	virtual void SetEnabled(bool bEnabled) override;
	virtual void SetInActiveTransformation(bool bInActiveTransformation) override;
	virtual void MarkDirty(UE::Geometry::EGeometrySelectionVisualizerDirtyFlags Flags) override;
	virtual void SetStyle(const UE::Geometry::FGeometrySelectionVisualizerStyle& Style) override;

	//
	// Selection Visualization, driven by FBaseDynamicMeshSelector
	//

	/**
	 * @return what this visualizer wants rebuilt. None while nothing is presented, as the geometry
	 * realized for it would not be shown.
	 */
	UE::Geometry::EGeometrySelectionVisualizerDirtyFlags GetDirtyFlags() const;

	void SetTargetMesh(UDynamicMesh* TargetMesh);

	/** All elements the user could select. */
	void SetSelectable(const UE::Geometry::FGeometrySelectionElements& Elements);

	/** The committed selection. */
	void SetSelection(const UE::Geometry::FGeometrySelectionElements& Elements);

	/** The soft-selection falloff region. */
	void SetSoftSelection(const UE::Geometry::FGeometrySelectionElements& Elements);

	/** The hover preview, split by whether the hovered elements are already selected. */
	void SetHover(
		const UE::Geometry::FGeometrySelectionElements& OverSelected,
		const UE::Geometry::FGeometrySelectionElements& OverUnselected);

private:

	UPROPERTY()
	TObjectPtr<UPreviewGeometry> PreviewGeometry = nullptr;

	TWeakObjectPtr<UDynamicMesh> TargetMesh;
	FDelegateHandle TargetMesh_OnMeshChangedHandle;

	/**
	 * The sets hold positions baked into world space, so any change to the target geometry
	 * invalidates all of them, deformation included.
	 */
	void HandleMeshChanged(UDynamicMesh* Mesh, FDynamicMeshChangeInfo ChangeInfo);

	bool bEnabled = false;
	bool bInActiveTransformation = false;
	UE::Geometry::EGeometrySelectionVisualizerDirtyFlags DirtyFlags = UE::Geometry::EGeometrySelectionVisualizerDirtyFlags::None;

	/** The sets are presented while enabled and no transformation is moving the geometry under them. */
	bool IsPresented() const { return bEnabled && bInActiveTransformation == false; }
	void UpdatePresentedState();

	inline static TStaticArray<FString, 3> UnselectedSetIds = { "Unselected_Vertices", "Unselected_Lines", "Unselected_Triangles"};
	inline static TStaticArray<FString, 3> HoverOverSelectedSetIds = {  "HoverSelected_Vertices", "HoverSelected_Lines", "HoverSelected_Triangles"};
	inline static TStaticArray<FString, 3> HoverOverUnselectedSetIds = { "HoverUnselected_Vertices", "HoverUnselected_Lines", "HoverUnselected_Triangles" };
	inline static TStaticArray<FString, 3> SelectedSetIds = {"Selected_Vertices", "Selected_Lines", "Selected_Triangles"};
	inline static TStaticArray<FString, 3> SoftSelectedSetIds = {"SoftSelected_Vertices", "SoftSelected_Lines", "SoftSelected_Triangles"};

	UPROPERTY()
	FDynamicMeshElementSelectionParams UnselectedParams {UnselectedSetIds, 5.f, 2.f, 8.f};
	UPROPERTY()
	FDynamicMeshElementSelectionParams HoverOverSelectedParams {HoverOverSelectedSetIds, 10.f, 6.f, 10.f};
	UPROPERTY()
	FDynamicMeshElementSelectionParams HoverOverUnselectedParams {HoverOverUnselectedSetIds, 10.f, 6.f, 10.f};
	UPROPERTY()
	FDynamicMeshElementSelectionParams SelectedParams {SelectedSetIds, 6.f, 6.f, 10.f};
	UPROPERTY()
	FDynamicMeshElementSelectionParams SoftSelectedParams {SoftSelectedSetIds, 5.5f, 2.f, 10.f};

	/**
	 * Calls the CreateOrUpdate function for Triangle, Line, and Point sets to build sets for PreviewGeometry
	 * @param SelectionParams struct containing information (color, depth bias, line thickness, identifier) for the type of selection we are currently
	 * building a set for (as Selected, Selectable, HoverSelected, HoverUnselected all have different visual information needed to contruct their sets)
	 */
	void CreateOrUpdateAllSets(const UE::Geometry::FGeometrySelectionElements& Elements, const FDynamicMeshElementSelectionParams& SelectionParams) const;

	/**
	 * Removes Triangle, Line, and Point sets with the given SetIdentifier prefix
	 * Full Identifier strings are in the format: SetIdentifier_Triangles, SetIdentifier_Lines, and SetIdentifier_Points
	 */
	void RemoveSets(const TArrayView<const FString>& SetIdentifiers) const;

	void RemoveAllSets() const;
};

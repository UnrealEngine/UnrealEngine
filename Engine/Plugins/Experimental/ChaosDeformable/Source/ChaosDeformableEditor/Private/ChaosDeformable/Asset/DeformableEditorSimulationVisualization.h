// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "Containers/BitArray.h"
#include "Templates/SharedPointer.h"

class FMenuBuilder;
class UDeformableComponent;
class FPrimitiveDrawInterface;
class FCanvas;
class FSceneView;
class STextComboBox;
class FDataflowSimulationViewportClient;

namespace Chaos { class FDebugDrawHandle; }

namespace ESelectInfo
{
enum Type : int;
}

namespace UE::Chaos::Deformable
{

class FDeformableEditorSimulationVisualization
{
public:
	FDeformableEditorSimulationVisualization();
	   
	void ExtendViewportShowMenu(FMenuBuilder& MenuBuilder, const TSharedRef<FDataflowSimulationViewportClient>& ViewportClient);

	void DebugDrawSimulation(const UDeformableComponent* DeformableComponent, FPrimitiveDrawInterface* PDI);
	void DebugDrawSimulationTexts(const UDeformableComponent* DeformableComponent, FCanvas* Canvas, const FSceneView* SceneView);
	// Draws the per-muscle activation list in the top-right of the viewport when that option is enabled.
	void DrawMuscleActivationStatistics(const UDeformableComponent* DeformableComponent, FCanvas* Canvas);
	FText GetDisplayString(const UDeformableComponent* DeformableComponent) const;
	void RefreshMenusForDeformableComponent(const UDeformableComponent* DeformableComponent);

	// WeightMaps 
	const FString* GetCurrentlySelectedWeightMap() const { return WeightMapSelection.CurrentlySelectedName.Get(); }
	void ExtendViewportShowMenuWeightMapSelector(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuNameSelector(MenuBuilder, WeightMapSelection);
	}
	// Morph Targets
	const FString* GetCurrentlySelectedMorphTarget() const { return MorphTargetSelection.CurrentlySelectedName.Get(); }
	void ExtendViewportShowMenuMorphTargetSelector(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuNameSelector(MenuBuilder, MorphTargetSelection);
	}
	// Vertex Sets (Filter Set)
	const FString* GetCurrentlySelectedVertexSet() const { return VertexSetSelection.CurrentlySelectedName.Get(); }
	void ExtendViewportShowMenuVertexSetSelector(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuNameSelector(MenuBuilder, VertexSetSelection);
	}
	// Accessory Meshes
	const FString* GetCurrentlySelectedAccessoryMesh() const { return AccessoryMeshSelection.CurrentlySelectedName.Get(); }
	void ExtendViewportShowMenuAccessoryMeshSelector(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuNameSelector(MenuBuilder, AccessoryMeshSelection);
	}
	void ExtendViewportShowMenuAccessoryMeshNormalsLength(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuSpinBox(MenuBuilder, DebugDrawSettings.AccessoryMeshNormalLength, 0.f, FLT_MAX, 0.f, 40.f);
	}
	// Reference space velocities
	void ExtendViewportShowMenuWindVelocityLength(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuSpinBox(MenuBuilder, DebugDrawSettings.WindVelocityLengthScale, 0.f, FLT_MAX, 0.f, 40.f);
	}
	void ExtendViewportShowMenuVelocityScaleLength(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuSpinBox(MenuBuilder, DebugDrawSettings.VelocityScaleLength, 0.f, FLT_MAX, 0.f, 40.f);
	}
	// Normals
	void ExtendViewportShowMenuPointNormalsLength(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuSpinBox(MenuBuilder, DebugDrawSettings.PointNormalLength, 0.f, FLT_MAX, 0.f, 40.f);
	}
	void ExtendViewportShowMenuAnimatedNormalsLength(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuSpinBox(MenuBuilder, DebugDrawSettings.AnimatedNormalLength, 0.f, FLT_MAX, 0.f, 40.f);
	}
	void ExtendViewportShowMenuAerodynamicsLengthScale(FMenuBuilder& MenuBuilder)
	{
		ExtendViewportShowMenuSpinBox(MenuBuilder, DebugDrawSettings.AerodynamicsLengthScale, 0.f, FLT_MAX, 0.f, 40.f);
	}
	float GetPointNormalLength() const { return DebugDrawSettings.PointNormalLength; }
	float GetAnimatedNormalLength() const { return DebugDrawSettings.AnimatedNormalLength; }
	float GetAerodynamicsLengthScale() const { return DebugDrawSettings.AerodynamicsLengthScale; }
	// Single Vertex Selection
	void ExtendViewportShowMenuSingleVertexSelection(FMenuBuilder& MenuBuilder);

private:
	struct FNameSelectionData
	{
		TSharedPtr<STextComboBox> Selector;
		TArray<TSharedPtr<FString>> Names;
		TSharedPtr<FString> CurrentlySelectedName;
	};


	void ExtendViewportShowMenu(FMenuBuilder& MenuBuilder, const TFunction<UDeformableComponent*()>& GetDeformableComponentFunc);

	/** Return whether or not - given the current enabled options - the simulation should be disabled. */
	bool ShouldDisableSimulation() const;
	/** Return whether or not - given the current enabled options - the render sections should be hidden. */
	bool ShouldHideRenderSections() const;
	/** Show/hide all render sections for the specified mesh component. */
	void ShowRenderSections(UDeformableComponent* DeformableComponent, bool bAreRenderSectionsVisible) const;
	FUnifiedDeformableDebugDrawParams BuildDebugDrawParams() const;
	void DispatchDebugDraw(const UDeformableComponent* DeformableComponent, const ::Chaos::FDebugDrawHandle& Handle, bool bTextDraw);
	void ExtendViewportShowMenuSpinBox(FMenuBuilder& MenuBuilder, float& Value, const float MinValue, const float MaxValue, const float MinSliderValue, const float MaxSliderValue);
	void ExtendViewportShowMenuNameSelector(FMenuBuilder& MenuBuilder, FNameSelectionData& SelectionData);

private:
	/** Flags used to store the checked status for the visualization options. */
	TBitArray<> Flags;
	FNameSelectionData WeightMapSelection;
	FNameSelectionData MorphTargetSelection;
	FNameSelectionData VertexSetSelection;
	FNameSelectionData AccessoryMeshSelection;

	/** Lengths edited from the show menu, the per-frame selections are filled in by BuildDebugDrawParams. */
	FUnifiedDeformableDebugDrawParams DebugDrawSettings;
	int32 SingleVertexSoftBodyIndex = INDEX_NONE;
	int32 SingleVertexParticleIndex = INDEX_NONE;

};
} // namespace UE::Chaos::Deformable

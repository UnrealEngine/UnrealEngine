// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DeformableEditorSimulationVisualization.h"

#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDrawPDI.h"
#include "Dataflow/DataflowEditorToolkit.h"
#include "Dataflow/DataflowSimulationScene.h"
#include "Dataflow/DataflowSimulationViewportClient.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Types/SlateEnums.h"


#define LOCTEXT_NAMESPACE "DeformableEditorSimulationVisualization"

namespace UE::Chaos::Deformable
{
namespace Private
{
FText ConcatenateLine(const FText& InText, const FText& InNewLine)
{
	if (InText.IsEmpty())
	{
		return InNewLine;
	}
	return FText::Format(LOCTEXT("ViewportTextNewlineFormatter", "{0}\n{1}"), InText, InNewLine);
}

static FText GetSimulationStatisticsString(const FDeformableSimulationProxy& SimProxy)
{
	FText TextValue;
	// Simulation stats
	if (const int32 NumActiveDeformables = SimProxy.GetNumDeformables())
	{
		TextValue = ConcatenateLine(TextValue, FText::Format(LOCTEXT("NumActiveDeformables", "Active Deformables: {0}"), NumActiveDeformables));
		TextValue = ConcatenateLine(TextValue, FText::Format(LOCTEXT("NumKinematicParticles", "Kinematic Particles: {0}"), SimProxy.GetNumKinematicParticles()));
		TextValue = ConcatenateLine(TextValue, FText::Format(LOCTEXT("NumDynamicParticles", "Dynamic Particles: {0}"), SimProxy.GetNumDynamicParticles()));
		TextValue = ConcatenateLine(TextValue, FText::Format(LOCTEXT("NumIterations", "Iterations: {0}"), SimProxy.GetNumIterations()));
		TextValue = ConcatenateLine(TextValue, FText::Format(LOCTEXT("NumSubsteps", "Substeps: {0}"), SimProxy.GetNumSubsteps()));
	}
	if (const float SimulationTime = SimProxy.GetSimulationTime())
	{
		FNumberFormattingOptions NumberFormatOptions;
		NumberFormatOptions.AlwaysSign = false;
		NumberFormatOptions.UseGrouping = false;
		NumberFormatOptions.RoundingMode = ERoundingMode::HalfFromZero;
		NumberFormatOptions.MinimumIntegralDigits = 1;
		NumberFormatOptions.MaximumIntegralDigits = 6;
		NumberFormatOptions.MinimumFractionalDigits = 2;
		NumberFormatOptions.MaximumFractionalDigits = 2;
		TextValue = ConcatenateLine(TextValue, FText::Format(LOCTEXT("SimulationTime", "Simulation Time: {0}ms"), FText::AsNumber(SimulationTime, &NumberFormatOptions)));
	}
	if (SimProxy.IsTeleported())
	{
		TextValue = ConcatenateLine(TextValue, LOCTEXT("IsTeleported", "Simulation Teleport Activated"));
	}
	return TextValue;
}

DECLARE_DELEGATE_RetVal_TwoParams(FText, FLocalDebugDisplayString, const FDeformableEditorSimulationVisualization&, const FDeformableSimulationProxy& );

DECLARE_DELEGATE_TwoParams(FAdditionalMenus, FDeformableEditorSimulationVisualization&, FMenuBuilder&);

struct FVisualizationOption
{
	// Actual option entries
	static const FVisualizationOption OptionData[];
	static const uint32 Count;

	// Debug draw enum type, dispatched via Solver->DebugDraw()
	EDeformableDebugDraw DebugDrawType;

	FLocalDebugDisplayString LocalDebugDisplayString;

	// Extra menu building function
	FAdditionalMenus AdditionalMenus;

	FText DisplayName;         // Text for menu entries.
	FText ToolTip;             // Text for menu tooltips.
	bool bDisablesSimulation;  // Whether or not this option requires the simulation to be disabled.
	bool bHidesRenderSections;  // Hides the render section to avoid zfighting with the debug geometry.
	bool bIsTextDraw = false;  // True for options that draw text (dispatched via Canvas path, not PDI).
	bool bDefaultFlagValue = false;

	// Primary constructor: enum-based dispatch
	FVisualizationOption(EDeformableDebugDraw InDebugDrawType, const FText& InDisplayName, const FText& InToolTip, bool bInDisablesSimulation = false, bool bInHidesRenderSections = false, bool bInIsTextDraw = false, bool bInDefaultFlagValue = false, const FAdditionalMenus& InAdditionalMenus = FAdditionalMenus())
		: DebugDrawType(InDebugDrawType)
		, AdditionalMenus(InAdditionalMenus)
		, DisplayName(InDisplayName)
		, ToolTip(InToolTip)
		, bDisablesSimulation(bInDisablesSimulation)
		, bHidesRenderSections(bInHidesRenderSections)
		, bIsTextDraw(bInIsTextDraw)
		, bDefaultFlagValue(bInDefaultFlagValue)
	{}

	// Display string only constructor (no draw, overlay text only)
	FVisualizationOption(const FLocalDebugDisplayString& InLocalDebugDisplayString, const FText& InDisplayName, const FText& InToolTip, bool bInDisablesSimulation = false, bool bInHidesRenderSections = false, bool bInDefaultFlagValue = false)
		: DebugDrawType(EDeformableDebugDraw::None)
		, LocalDebugDisplayString(InLocalDebugDisplayString)
		, DisplayName(InDisplayName)
		, ToolTip(InToolTip)
		, bDisablesSimulation(bInDisablesSimulation)
		, bHidesRenderSections(bInHidesRenderSections)
		, bDefaultFlagValue(bInDefaultFlagValue)
	{}
};

static const uint32 SingleVertexOptionIndex = 1;
static const uint32 FilterSetOptionIndex = 2;

const FVisualizationOption FVisualizationOption::OptionData[] =
{
	// DO NOT ADD ABOVE THIS LINE WITHOUT UPDATING SingleVertexOptionIndex and FilterSetOptionIndex
	FVisualizationOption(
		FLocalDebugDisplayString::CreateLambda([](const FDeformableEditorSimulationVisualization&, const FDeformableSimulationProxy& Proxy)
		{
			return GetSimulationStatisticsString(Proxy);
		}),
		LOCTEXT("ChaosVisName_SimulationStatistics", "Simulation Statistics"),
		LOCTEXT("ChaosVisName_SimulationStatistics_Tooltip", "Displays simulation statistics"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bDefaultFlagValue=*/true),
	FVisualizationOption(EDeformableDebugDraw::None,
		LOCTEXT("ChaosVisName_SingleVertex", "Draw Single Vertex"),
		LOCTEXT("ChaosVisName_SingleVertex_Tooltip", "Draw will be filtered to a single vertex (Soft Body Index + Particle Index)"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuSingleVertexSelection(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::None,
		LOCTEXT("ChaosVisName_FilterSet", "Filter Set"),
		LOCTEXT("ChaosVisName_FilterSet_Tooltip", "Filter visualization to a named vertex set"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuVertexSetSelector(MenuBuilder);
		})),
	// DO NOT ADD ABOVE THIS LINE WITHOUT UPDATING SingleVertexOptionIndex and FilterSetOptionIndex
	FVisualizationOption(EDeformableDebugDraw::PhysMeshShaded,
		LOCTEXT("ChaosVisName_PhysMesh", "Physical Mesh (Flat Shaded)"),
		LOCTEXT("ChaosVisName_PhysMeshShaded_ToolTip", "Draws the current physical result as a doubled sided flat shaded mesh"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/true),
	FVisualizationOption(EDeformableDebugDraw::PhysMeshWired,
		LOCTEXT("ChaosVisName_PhysMeshWire", "Physical Mesh (Wireframe)"),
		LOCTEXT("ChaosVisName_PhysMeshWired_ToolTip", "Draws the current physical mesh result in wireframe")),
	FVisualizationOption(EDeformableDebugDraw::None,
		LOCTEXT("ChaosVisName_HideRenderMesh", "Hide Render Mesh"),
		LOCTEXT("ChaosVisName_HideRenderMesh_ToolTip", "Hide the render mesh."),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/true),
	FVisualizationOption(EDeformableDebugDraw::AnimMeshWired,
		LOCTEXT("ChaosVisName_AnimMeshWire", "Animated Mesh (Wireframe)"),
		LOCTEXT("ChaosVisName_AnimMeshWired_ToolTip", "Draws the current animated mesh input in wireframe")),
	FVisualizationOption(EDeformableDebugDraw::AccessoryMesh,
		LOCTEXT("ChaosVisName_DrawAccessoryMesh", "Accessory Mesh"),
		LOCTEXT("ChaosVisName_DrawAccessoryMesh_ToolTip", "Draw an accessory mesh."),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuAccessoryMeshSelector(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::AccessoryMeshNormals,
		LOCTEXT("ChaosVisName_DrawAccessoryMeshNormals", "Accessory Mesh Normals"),
		LOCTEXT("ChaosVisName_DrawAccessoryMeshNormals_ToolTip", "Draw an accessory mesh's normals."),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuAccessoryMeshNormalsLength(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::ParticleIndices,
		LOCTEXT("ChaosVisName_ParticleIndices", "Particle Indices"),
		LOCTEXT("ChaosVisName_ParticleIndices_ToolTip", "Draws the particle indices (local per deformable body) as instantiated by the solver"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/true),
	FVisualizationOption(EDeformableDebugDraw::ParticleMass,
		LOCTEXT("ChaosVisName_ParticleMass", "Particle Mass"),
		LOCTEXT("ChaosVisName_ParticleMass_ToolTip", "Draws particle mass as instantiated by the solver"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/true),
	FVisualizationOption(EDeformableDebugDraw::ElementIndices,
		LOCTEXT("ChaosVisName_ElementIndices", "Element Indices"),
		LOCTEXT("ChaosVisName_ElementIndices_ToolTip", "Draws the element's (triangle or other) indices as instantiated by the solver"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/true),
	FVisualizationOption(EDeformableDebugDraw::PointNormals,
		LOCTEXT("ChaosVisName_PointNormals", "Physical Mesh Normals"),
		LOCTEXT("ChaosVisName_PointNormals_ToolTip", "Draws the current point normals for the simulation mesh"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuPointNormalsLength(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::PointVelocities,
		LOCTEXT("ChaosVisName_PointVelocities", "Point Velocities"),
		LOCTEXT("ChaosVisName_PointVelocities_ToolTip", "Draws the current point velocities for the simulation mesh")),
	FVisualizationOption(EDeformableDebugDraw::AnimNormals,
		LOCTEXT("ChaosVisName_AnimNormals", "Animated Mesh Normals"),
		LOCTEXT("ChaosVisName_AnimNormals_ToolTip", "Draws the current point normals for the animated mesh"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuAnimatedNormalsLength(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::OpenEdges,
		LOCTEXT("ChaosVisName_OpenEdges", "Open Edges"),
		LOCTEXT("ChaosVisName_OpenEdges_ToolTip", "Draws boundary/open edges of the mesh")),
	FVisualizationOption(EDeformableDebugDraw::Gravity,
		LOCTEXT("ChaosVisName_Gravity", "Gravity"),
		LOCTEXT("ChaosVisName_Gravity_Tooltip", "Draws gravity vectors at dynamic particles")),
	FVisualizationOption(EDeformableDebugDraw::StaticSprings,
		LOCTEXT("ChaosVisName_StaticSpringConstraints", "Static Spring Constraints"),
		LOCTEXT("ChaosVisName_StaticSpringConstraints_ToolTip", "Draws static spring constraints")),
	FVisualizationOption(EDeformableDebugDraw::CollisionSprings,
		LOCTEXT("ChaosVisName_CollisionSpringConstraints", "Collision Spring Constraints"),
		LOCTEXT("ChaosVisName_CollisionSpringConstraints_ToolTip", "Draws collision spring constraints")),
	FVisualizationOption(EDeformableDebugDraw::AnimDrive,
		LOCTEXT("ChaosVisName_AnimDrive", "Anim Drive"),
		LOCTEXT("ChaosVisName_AnimDrive_Tooltip", "Draws the current skinned reference mesh for the simulation which anim drive will attempt to reach if enabled")),
	FVisualizationOption(EDeformableDebugDraw::EdgeConstraints,
		LOCTEXT("ChaosVisName_EdgeConstraint", "Edge Constraint"),
		LOCTEXT("ChaosVisName_EdgeConstraint_Tooltip", "Draws the edge spring constraints")),
	FVisualizationOption(EDeformableDebugDraw::BendingConstraints,
		LOCTEXT("ChaosVisName_BendingConstraint", "Bending Constraint"),
		LOCTEXT("ChaosVisName_BendingConstraint_Tooltip", "Draws the bending spring constraints")),
	FVisualizationOption(EDeformableDebugDraw::LongRangeConstraints,
		LOCTEXT("ChaosVisName_LongRangeConstraint", "Long Range Constraint"),
		LOCTEXT("ChaosVisName_LongRangeConstraint_Tooltip", "Draws the long range attachment constraint distances")),
	FVisualizationOption(EDeformableDebugDraw::Wind,
		LOCTEXT("ChaosVisName_WindAndPressureForces", "Wind Aerodynamic And Pressure Forces"),
		LOCTEXT("ChaosVisName_WindAndPressure_Tooltip", "Draws the Wind drag and lift and pressure forces"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuAerodynamicsLengthScale(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::WindVelocity,
		LOCTEXT("ChaosVisName_WindVelocity", "Wind Velocity"),
		LOCTEXT("ChaosVisName_WindVelocity_Tooltip", "Draws the wind velocity at the reference bone location"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuWindVelocityLength(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::Backstops,
		LOCTEXT("ChaosVisName_Backstop", "Backstops"),
		LOCTEXT("ChaosVisName_Backstop_ToolTip", "Draws the backstop radius and position for each simulation particle")),
	FVisualizationOption(EDeformableDebugDraw::BackstopDistances,
		LOCTEXT("ChaosVisName_BackstopDistance", "Backstop Distances"),
		LOCTEXT("ChaosVisName_BackstopDistance_ToolTip", "Draws the backstop distance offset for each simulation particle"),
		/*bDisablesSimulation =*/true),
	FVisualizationOption(EDeformableDebugDraw::LocalSpace,
		LOCTEXT("ChaosVisName_LocalSpace", "Local Space Reference Bone"),
		LOCTEXT("ChaosVisName_LocalSpace_Tooltip", "Draws the local space reference bone")),
	FVisualizationOption(EDeformableDebugDraw::LocalSpaceBoneNames,
		LOCTEXT("ChaosVisName_LocalSpaceBoneNames", "Local Space Reference Bone Names"),
		LOCTEXT("ChaosVisName_LocalSpaceBoneNames_Tooltip", "Draws the reference bone names"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/true),
	FVisualizationOption(EDeformableDebugDraw::FictitiousAngularForces,
		LOCTEXT("ChaosVisName_FictitiousAngularForces", "Fictitious Angular Forces"),
		LOCTEXT("ChaosVisName_FictitiousAngularForces_Tooltip", "Draws fictitious angular forces")),
	FVisualizationOption(EDeformableDebugDraw::VelocityScale,
		LOCTEXT("ChaosVisName_VelocityScale", "Velocity Scale"),
		LOCTEXT("ChaosVisName_VelocityScale_Tooltip", "Draws the reference bone velocities before (lighter) and after velocity scaling, and their components in the velocity scale space"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuVelocityScaleLength(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::MaxDistances,
		LOCTEXT("ChaosVisName_MaxDistance", "Max Distances"),
		LOCTEXT("ChaosVisName_MaxDistance_ToolTip", "Draws the current max distances for the sim particles as a line along its normal")),
	FVisualizationOption(EDeformableDebugDraw::MaxDistancesAsNumbers,
		LOCTEXT("ChaosVisName_MaxDistanceValue", "Max Distances As Numbers"),
		LOCTEXT("ChaosVisName_MaxDistanceValue_ToolTip", "Draws the current max distances as numbers"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/true),
	FVisualizationOption(EDeformableDebugDraw::TeleportReset,
		LOCTEXT("ChaosVisName_DrawTeleportReset", "Teleport/Reset"),
		LOCTEXT("ChaosVisName_DrawTeleportReset_Tooltip", "Draw teleport/reset status")),
	FVisualizationOption(EDeformableDebugDraw::WeightMap,
		LOCTEXT("ChaosVisName_DrawWeightMap", "Weight Map"),
		LOCTEXT("ChaosVisName_DrawWeightMap_ToolTip", "Draw the weight map for the simulation mesh"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/true, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuWeightMapSelector(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::InpaintWeightsMatched,
		LOCTEXT("ChaosVisName_DrawInpaintWeightsMatched", "Transfer Skin Weights Node: Matched Vertices"),
		LOCTEXT("ChaosVisName_DrawInpaintWeightsMatched_ToolTip", "Highlight vertices where weights were copied directly from the source mesh"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/true),
	FVisualizationOption(EDeformableDebugDraw::SelfCollisionLayers,
		LOCTEXT("ChaosVisName_SelfCollisionLayers", "Self Collision Layers"),
		LOCTEXT("ChaosVisName_SelfCollisionLayers_Tooltip", "Draws the self collision layers"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/true),
	FVisualizationOption(EDeformableDebugDraw::SelfIntersection,
		LOCTEXT("ChaosVisName_SelfIntersection", "Self Intersection"),
		LOCTEXT("ChaosVisName_SelfIntersection_Tooltip", "Draws the self intersection contour/region information")),
	FVisualizationOption(EDeformableDebugDraw::SelfCollision,
		LOCTEXT("ChaosVisName_SelfCollision", "Self Collision"),
		LOCTEXT("ChaosVisName_SelfCollision_Tooltip", "Draws the self collision constraint information")),
	FVisualizationOption(EDeformableDebugDraw::SelfCollisionThickness,
		LOCTEXT("ChaosVisName_SelfCollisionThickness", "Self Collision Thickness"),
		LOCTEXT("ChaosVisName_SelfCollisionThickness_Tooltip", "Draws the self collision thickness as wire spheres")),
	FVisualizationOption(EDeformableDebugDraw::SimMorphTarget,
		LOCTEXT("ChaosVisName_DrawSimMorphTarget", "Sim Morph Target"),
		LOCTEXT("ChaosVisName_DrawSimMorphTarget_ToolTip", "Draw a sim morph target. If none selected, the currently active morph target is displayed."),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/false, /*bDefaultFlagValue=*/false,
		FAdditionalMenus::CreateLambda([](FDeformableEditorSimulationVisualization& EditorVisualization, FMenuBuilder& MenuBuilder)
		{
			EditorVisualization.ExtendViewportShowMenuMorphTargetSelector(MenuBuilder);
		})),
	FVisualizationOption(EDeformableDebugDraw::ClothClothConstraints,
		LOCTEXT("ChaosVisName_DrawClothClothConstraints", "Cloth-Cloth Constraints"),
		LOCTEXT("ChaosVisName_DrawClothClothConstraints_Tooltip", "Draw cloth-cloth constraints")),
	FVisualizationOption(EDeformableDebugDraw::Collision,
		LOCTEXT("ChaosVisName_Collision", "Collisions"),
		LOCTEXT("ChaosVisName_Collision_ToolTip", "Draws the collision bodies the simulation is currently using")),
	FVisualizationOption(EDeformableDebugDraw::CollisionWireframe,
		LOCTEXT("ChaosVisName_CollisionWireframe", "Collisions (Force Wireframe)"),
		LOCTEXT("ChaosVisName_CollisionWireframe_ToolTip", "Draws the collision bodies in wireframe")),
	FVisualizationOption(EDeformableDebugDraw::ClothCollisionThickness,
		LOCTEXT("ChaosVisName_ClothCollisionThickness", "Cloth Collision Thickness"),
		LOCTEXT("ChaosVisName_ClothCollisionThickness_Tooltip", "Draws the cloth collision thickness as wire spheres")),
	FVisualizationOption(EDeformableDebugDraw::InnerCollisionThickness,
		LOCTEXT("ChaosVisName_InnerCollisionThickness", "Inner Collision Thickness"),
		LOCTEXT("ChaosVisName_InnerCollisionThickness_Tooltip", "Draws the inner collision thickness as wire spheres")),
	FVisualizationOption(EDeformableDebugDraw::KinematicColliderShaded,
		LOCTEXT("ChaosVisName_DrawKinematicColliderShaded", "Draw Kinematic Colliders (Shaded)"),
		LOCTEXT("ChaosVisName_DrawKinematicColliderShaded_Tooltip", "Draw kinematic cloth colliders with flat shading")),
	FVisualizationOption(EDeformableDebugDraw::KinematicColliderWired,
		LOCTEXT("ChaosVisName_DrawKinematicColliderWired", "Draw Kinematic Colliders (Wireframe)"),
		LOCTEXT("ChaosVisName_DrawKinematicColliderWired_Tooltip", "Draw kinematic cloth colliders in wireframe")),
	FVisualizationOption(EDeformableDebugDraw::ExtremeDeformation,
		LOCTEXT("ChaosVisName_ExtremlyDeformedEdges", "Extremely Deformed Edges"),
		LOCTEXT("ChaosVisName_ExtremlyDeformedEdges_Tooltip", "Draws edges that are extremely deformed compared to rest state")),
	FVisualizationOption(EDeformableDebugDraw::MuscleActivation,
		LOCTEXT("ChaosVisName_MuscleActivation", "Muscle Activation (Flat Shaded)"),
		LOCTEXT("ChaosVisName_MuscleActivation_Tooltip", "Shades the simulation mesh by muscle activation (blue relaxed to red contracted), live or from the cache"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/true),
	FVisualizationOption(EDeformableDebugDraw::MuscleActivationStatistics,
		LOCTEXT("ChaosVisName_MuscleActivationStatistics", "Muscle Activation Statistics"),
		LOCTEXT("ChaosVisName_MuscleActivationStatistics_Tooltip", "Lists each muscle's name and activation value in the top-right corner of the viewport"),
		/*bDisablesSimulation =*/false, /*bHidesRenderSections=*/false, /*bIsTextDraw=*/true),
};
const uint32 FVisualizationOption::Count = sizeof(OptionData) / sizeof(FVisualizationOption);



} // namespace Private

FDeformableEditorSimulationVisualization::FDeformableEditorSimulationVisualization()
	: Flags(false, Private::FVisualizationOption::Count)
{
	for (uint32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
	{
		Flags[OptionIndex] = Private::FVisualizationOption::OptionData[OptionIndex].bDefaultFlagValue;
	}
}


void FDeformableEditorSimulationVisualization::ExtendViewportShowMenu(FMenuBuilder& MenuBuilder, const TFunction<UDeformableComponent*()>& GetDeformableComponentFunc)
{
	MenuBuilder.BeginSection(TEXT("ChaosSimulation_Visualizations"), LOCTEXT("DeformableVisualizationSection", "Chaos Deformable Visualization"));
	{
		for (uint32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
		{
			// Handler for visualization entry being clicked
			const FExecuteAction ExecuteAction = FExecuteAction::CreateLambda([this, OptionIndex, GetDeformableComponentFunc]()
			{
				Flags[OptionIndex] = !Flags[OptionIndex];

				if (UDeformableComponent* const DeformableComponent = GetDeformableComponentFunc())
				{
					// If we need to toggle the disabled or visibility states, handle it
					// Disable simulation
					const bool bShouldDisableSimulation = ShouldDisableSimulation();
					if (DeformableComponent->IsSimulationEnabled() == bShouldDisableSimulation)
					{
						DeformableComponent->SetEnableSimulation(!bShouldDisableSimulation);
					}
					// Hide render sections
					if (Private::FVisualizationOption::OptionData[OptionIndex].bHidesRenderSections)
					{
						ShowRenderSections(DeformableComponent, !ShouldHideRenderSections());
					}
				}
			});

			// Checkstate function for visualization entries
			const FIsActionChecked IsActionChecked = FIsActionChecked::CreateLambda([this, OptionIndex]()
			{
				return Flags[OptionIndex];
			});

			const FUIAction Action(ExecuteAction, FCanExecuteAction(), IsActionChecked);

			// Add menu entry
			MenuBuilder.AddMenuEntry(Private::FVisualizationOption::OptionData[OptionIndex].DisplayName, Private::FVisualizationOption::OptionData[OptionIndex].ToolTip, FSlateIcon(), Action, NAME_None, EUserInterfaceActionType::ToggleButton);
			Private::FVisualizationOption::OptionData[OptionIndex].AdditionalMenus.ExecuteIfBound(*this, MenuBuilder);
		}
	}
	MenuBuilder.EndSection();
}


void FDeformableEditorSimulationVisualization::ExtendViewportShowMenu(FMenuBuilder& MenuBuilder, const TSharedRef<FDataflowSimulationViewportClient>& ViewportClient)
{
	TWeakPtr<FDataflowSimulationViewportClient> ViewportClientWeakPtr(ViewportClient);

	ExtendViewportShowMenu(MenuBuilder, [ViewportClientWeakPtr]() -> UDeformableComponent*
	{
		if (TSharedPtr<FDataflowSimulationViewportClient> ViewportClient = ViewportClientWeakPtr.Pin())
		{
			if (TSharedPtr<FDataflowEditorToolkit> Toolkit = ViewportClient->GetDataflowEditorToolkit().Pin())
			{
				if (const TSharedPtr<FDataflowSimulationScene>& SimulationScene = Toolkit->GetSimulationScene())
				{
					if (const TObjectPtr<AActor> PreviewActor = SimulationScene->GetPreviewActor())
					{
						return PreviewActor->GetComponentByClass<UDeformableComponent>();
					}
				}
			}
		}

		return nullptr;
	});
}


void FDeformableEditorSimulationVisualization::ExtendViewportShowMenuNameSelector(FMenuBuilder& MenuBuilder, FNameSelectionData& SelectionData)
{
	SelectionData.Selector =
		SNew(STextComboBox)
		.OptionsSource(&SelectionData.Names)
		.OnSelectionChanged(STextComboBox::FOnTextSelectionChanged::CreateLambda([&SelectionData](TSharedPtr<FString> Selection, ESelectInfo::Type SelectInfo)
			{
				SelectionData.CurrentlySelectedName = Selection;
			}));

	MenuBuilder.AddMenuEntry(FUIAction(), SelectionData.Selector.ToSharedRef(),
		NAME_None, LOCTEXT("WeightMapNameSelection", "Select weight map to draw."), EUserInterfaceActionType::None);
}

void FDeformableEditorSimulationVisualization::ExtendViewportShowMenuSingleVertexSelection(FMenuBuilder& MenuBuilder)
{
	TSharedRef<SWidget> SoftBodyBox =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("SoftBodyLabel", "Soft Body Index:"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SSpinBox<int32>)
			.Value(SingleVertexSoftBodyIndex)
			.OnValueChanged_Lambda([this](int32 NewValue) { SingleVertexSoftBodyIndex = NewValue; })
			.MinValue(INDEX_NONE)
			.MinSliderValue(INDEX_NONE)
		];

	MenuBuilder.AddMenuEntry(FUIAction(), SoftBodyBox,
		NAME_None, LOCTEXT("SoftBodyIndexTooltip", "Filter to specific soft body (-1 = all)"), EUserInterfaceActionType::None);

	TSharedRef<SWidget> ParticleBox =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(FMargin(0.f, 0.f, 8.f, 0.f))
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ParticleLabel", "Particle Index:"))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SSpinBox<int32>)
			.Value(SingleVertexParticleIndex)
			.OnValueChanged_Lambda([this](int32 NewValue) { SingleVertexParticleIndex = NewValue; })
			.MinValue(INDEX_NONE)
			.MinSliderValue(INDEX_NONE)
		];

	MenuBuilder.AddMenuEntry(FUIAction(), ParticleBox,
		NAME_None, LOCTEXT("ParticleIndexTooltip", "Filter to specific particle (-1 = all)"), EUserInterfaceActionType::None);
}

void FDeformableEditorSimulationVisualization::ExtendViewportShowMenuSpinBox(FMenuBuilder& MenuBuilder, float& Value, const float MinValue, const float MaxValue, const float MinSliderValue, const float MaxSliderValue)
{
	TSharedRef<SWidget> SpinBox =
		SNew(SSpinBox<float>)
		.Value(Value)
		.OnValueChanged_Lambda([&Value](float NewValue) { Value = NewValue; })
		.MinValue(MinValue)
		.MaxValue(MaxValue)
		.MinSliderValue(MinSliderValue)
		.MaxSliderValue(MaxSliderValue);

	MenuBuilder.AddMenuEntry(FUIAction(), SpinBox,
		NAME_None, LOCTEXT("SetNormalLength", "Set the normal display length."), EUserInterfaceActionType::None);
}

void FDeformableEditorSimulationVisualization::RefreshMenusForDeformableComponent(const UDeformableComponent* DeformableComponent)
{
	const FDeformableSimulationProxy* const SimProxy = DeformableComponent ? DeformableComponent->GetDeformableSimulationProxy() : nullptr;
	if (!SimProxy)
	{
		return;
	}
	::Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess GameThreadSolver = SimProxy->GameThreadAccess();
	if (!GameThreadSolver())
	{
		return;
	}
	const TArray<FString> WeightMaps = GameThreadSolver.GetAllWeightMapNames();
	const TArray<FString> MorphTargets = GameThreadSolver.GetAllMorphTargetNames();
	const TArray<FString> VertexSets = GameThreadSolver.GetAllVertexSetNames();
	const TArray<FString> AccessoryMeshes = GameThreadSolver.GetAllAccessoryMeshNames();

	auto RefreshMenuNames = [](const TArray<FString>& AllNames, FNameSelectionData& SelectionData)
		{
			bool bFoundCurrentlySelected = false;
			SelectionData.Names.Empty(AllNames.Num());
			for (const FString& Map : AllNames)
			{
				const int32 Index = SelectionData.Names.Emplace(MakeShared<FString>(Map));
				if (!bFoundCurrentlySelected && SelectionData.CurrentlySelectedName && Map == *SelectionData.CurrentlySelectedName)
				{
					SelectionData.CurrentlySelectedName = SelectionData.Names[Index];
					bFoundCurrentlySelected = true;
				}
			}
			if (!bFoundCurrentlySelected)
			{
				if (SelectionData.Names.IsEmpty())
				{
					SelectionData.CurrentlySelectedName.Reset();
				}
				else
				{
					SelectionData.CurrentlySelectedName = SelectionData.Names[0];
				}
			}
			if (SelectionData.Selector)
			{
				SelectionData.Selector->RefreshOptions();
				SelectionData.Selector->SetSelectedItem(SelectionData.CurrentlySelectedName);
			}
		};

	RefreshMenuNames(WeightMaps, WeightMapSelection);
	RefreshMenuNames(MorphTargets, MorphTargetSelection);
	RefreshMenuNames(VertexSets, VertexSetSelection);
	RefreshMenuNames(AccessoryMeshes, AccessoryMeshSelection);
}

FUnifiedDeformableDebugDrawParams FDeformableEditorSimulationVisualization::BuildDebugDrawParams() const
{
	FUnifiedDeformableDebugDrawParams Params = DebugDrawSettings;
	if (const FString* SelectedAccessoryMesh = GetCurrentlySelectedAccessoryMesh())
	{
		Params.AccessoryMeshName = FName(*SelectedAccessoryMesh);
	}
	if (const FString* SelectedWeightMap = GetCurrentlySelectedWeightMap())
	{
		Params.WeightMapName = FName(*SelectedWeightMap);
	}
	if (const FString* SelectedMorphTarget = GetCurrentlySelectedMorphTarget())
	{
		Params.MorphTargetName = FName(*SelectedMorphTarget);
	}
	if (Flags[Private::SingleVertexOptionIndex])
	{
		Params.Filter.SoftBodyIndex = SingleVertexSoftBodyIndex;
		Params.Filter.ParticleIndex = SingleVertexParticleIndex;
	}
	if (Flags[Private::FilterSetOptionIndex])
	{
		if (const FString* SelectedSet = GetCurrentlySelectedVertexSet())
		{
			Params.Filter.VertexSet = FName(*SelectedSet);
		}
	}
	return Params;
}

void FDeformableEditorSimulationVisualization::DebugDrawSimulation(const UDeformableComponent* DeformableComponent, FPrimitiveDrawInterface* PDI)
{
	::Chaos::FDeformableDebugDrawPDI Draw(PDI);
	::Chaos::FDebugDrawHandle Handle(Draw);
	DispatchDebugDraw(DeformableComponent, Handle, /*bTextDraw=*/false);
}

void FDeformableEditorSimulationVisualization::DebugDrawSimulationTexts(const UDeformableComponent* DeformableComponent, FCanvas* Canvas, const FSceneView* SceneView)
{
	::Chaos::FDeformableDebugDrawPDI Draw(nullptr, Canvas, SceneView);
	::Chaos::FDebugDrawHandle Handle(Draw);
	DispatchDebugDraw(DeformableComponent, Handle, /*bTextDraw=*/true);

	DrawMuscleActivationStatistics(DeformableComponent, Canvas);
}

void FDeformableEditorSimulationVisualization::DrawMuscleActivationStatistics(const UDeformableComponent* DeformableComponent, FCanvas* Canvas)
{
#if CHAOS_DEBUG_DRAW
	if (!Canvas)
	{
		return;
	}

	// Only draw when the "Muscle Activation Statistics" option is checked.
	bool bEnabled = false;
	for (int32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
	{
		if (Private::FVisualizationOption::OptionData[OptionIndex].DebugDrawType == EDeformableDebugDraw::MuscleActivationStatistics)
		{
			bEnabled = Flags[OptionIndex];
			break;
		}
	}
	if (!bEnabled)
	{
		return;
	}

	const FDeformableSimulationProxy* const SimProxy = DeformableComponent ? DeformableComponent->GetDeformableSimulationProxy() : nullptr;
	if (!SimProxy)
	{
		return;
	}
	::Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess GameThreadSolver = SimProxy->GameThreadAccess();
	if (!GameThreadSolver())
	{
		return;
	}

	TArray<FString> Names;
	TArray<float> Activations;
	GameThreadSolver.GetAllMuscleActivationStatistics(Names, Activations);

	// Build right-aligned lines anchored to the top-right corner, colored blue (relaxed) to red (contracted) to match the mesh shading.
	UFont* const Font = GEngine->GetSmallFont();
	const float DPIScale = Canvas->GetDPIScale();
	const float ViewWidth = (float)Canvas->GetRenderTarget()->GetSizeXY().X / DPIScale;
	constexpr float Margin = 10.f;
	constexpr float LineHeight = 14.f;
	float LineY = Margin;

	auto DrawRightAlignedLine = [Canvas, Font, ViewWidth, &LineY](const FString& Line, const FLinearColor& Color)
	{
		int32 TextWidth = 0;
		int32 TextHeight = 0;
		StringSize(Font, TextWidth, TextHeight, *Line);

		FCanvasTextItem TextItem(FVector2D(ViewWidth - (float)TextWidth - Margin, LineY), FText::FromString(Line), Font, Color);
		TextItem.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(TextItem);

		LineY += LineHeight;
	};

	if (Names.Num() == 0)
	{
		DrawRightAlignedLine(LOCTEXT("NoMuscles", "No muscles").ToString(), FLinearColor::White);
		return;
	}

	for (int32 MuscleIndex = 0; MuscleIndex < Names.Num(); ++MuscleIndex)
	{
		const float Activation = Activations.IsValidIndex(MuscleIndex) ? Activations[MuscleIndex] : 0.f;
		const float ClampedActivation = FMath::Clamp(Activation, 0.f, 1.f);
		DrawRightAlignedLine(FString::Printf(TEXT("%s: %.3f"), *Names[MuscleIndex], Activation), FLinearColor(ClampedActivation, 0.f, 1.f - ClampedActivation));
	}
#endif
}

void FDeformableEditorSimulationVisualization::DispatchDebugDraw(const UDeformableComponent* DeformableComponent, const ::Chaos::FDebugDrawHandle& Handle, bool bTextDraw)
{
	::Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const FDeformableSimulationProxy* const SimProxy = DeformableComponent ? DeformableComponent->GetDeformableSimulationProxy() : nullptr;
	if (!SimProxy)
	{
		return;
	}
	::Chaos::Softs::FUnifiedDeformableSolver::FGameThreadAccess GameThreadSolver = SimProxy->GameThreadAccess();
	if (!GameThreadSolver())
	{
		return;
	}

	const FUnifiedDeformableDebugDrawParams Params = BuildDebugDrawParams();

	TBitArray<> EnabledModes(false, TNumericLimits<std::underlying_type_t<EDeformableDebugDraw>>::Max() + 1);
	for (int32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
	{
		const Private::FVisualizationOption& Option = Private::FVisualizationOption::OptionData[OptionIndex];
		if (Flags[OptionIndex] && Option.bIsTextDraw == bTextDraw && Option.DebugDrawType != EDeformableDebugDraw::None)
		{
			EnabledModes[static_cast<int32>(Option.DebugDrawType)] = true;
		}
	}
	GameThreadSolver.DebugDraw(EnabledModes, Handle, Params);
}

FText FDeformableEditorSimulationVisualization::GetDisplayString(const UDeformableComponent* DeformableComponent) const
{
	const FDeformableSimulationProxy* const SimProxy = DeformableComponent ? DeformableComponent->GetDeformableSimulationProxy() : nullptr;
	if (!SimProxy)
	{
		return FText();
	}

	FText DisplayString;
	for (int32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
	{
		if (Private::FVisualizationOption::OptionData[OptionIndex].LocalDebugDisplayString.IsBound() && Flags[OptionIndex])
		{
			DisplayString = Private::ConcatenateLine(DisplayString, Private::FVisualizationOption::OptionData[OptionIndex].LocalDebugDisplayString.Execute(*this, *SimProxy));
		}
	}
	return DisplayString;
}

bool FDeformableEditorSimulationVisualization::ShouldDisableSimulation() const
{
	for (uint32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
	{
		if (Flags[OptionIndex])
		{
			const Private::FVisualizationOption& Data = Private::FVisualizationOption::OptionData[OptionIndex];

			if (Data.bDisablesSimulation)
			{
				return true;
			}
		}
	}
	return false;
}

bool FDeformableEditorSimulationVisualization::ShouldHideRenderSections() const
{
	for (uint32 OptionIndex = 0; OptionIndex < Private::FVisualizationOption::Count; ++OptionIndex)
	{
		if (Flags[OptionIndex])
		{
			const Private::FVisualizationOption& Data = Private::FVisualizationOption::OptionData[OptionIndex];

			if (Data.bHidesRenderSections)
			{
				return true;
			}
		}
	}
	return false;
}

void FDeformableEditorSimulationVisualization::ShowRenderSections(UDeformableComponent* DeformableComponent, bool bAreRenderSectionsVisible) const
{
	if (FSkeletalMeshRenderData* const SkeletalMeshRenderData = DeformableComponent->GetSkeletalMeshRenderData())
	{
		for (int32 LODIndex = 0; LODIndex < SkeletalMeshRenderData->LODRenderData.Num(); ++LODIndex)
		{
			FSkeletalMeshLODRenderData& SkeletalMeshLODRenderData = SkeletalMeshRenderData->LODRenderData[LODIndex];

			for (int32 SectionIndex = 0; SectionIndex < SkeletalMeshLODRenderData.RenderSections.Num(); ++SectionIndex)
			{
				FSkelMeshRenderSection& SkelMeshRenderSection = SkeletalMeshLODRenderData.RenderSections[SectionIndex];

				if (SkelMeshRenderSection.HasClothingData())
				{
					DeformableComponent->ShowMaterialSection(SkelMeshRenderSection.MaterialIndex, SectionIndex, bAreRenderSectionsVisible, LODIndex);
				}
			}
		}
	}
}
} // namespace UE::Chaos::Deformable

#undef LOCTEXT_NAMESPACE

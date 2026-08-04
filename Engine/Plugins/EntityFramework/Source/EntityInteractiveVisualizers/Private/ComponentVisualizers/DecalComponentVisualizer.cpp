// Copyright Epic Games, Inc. All Rights Reserved.

#include "ComponentVisualizers/DecalComponentVisualizer.h"

#include "Components/DecalComponent.h"
#include "DataStorage/Features.h"
#include "DecalEntityComponent.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "Math/Axis.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "ToolContextInterfaces.h"
#include "TransformEntityComponent.h"

namespace UE::InteractiveVisualizers::Entity
{

namespace DecalComponentVisualizerLocals
{
	// Match legacy FDecalEntityComponentVisualizer / FDecalComponentVisualizer values
	constexpr FColor DirectionArrowColor(80, 80, 200, 255);
	constexpr FColor DecalBoxColor(0, 157, 0, 255);
	constexpr float DirectionArrowLength = 50.0f;
	constexpr float DirectionArrowSize = 5.0f;
}

FDecalComponentVisualizer::FDecalComponentVisualizer(UE::Editor::DataStorage::RowHandle InRow)
	: Row(InRow)
{
}

verse::decal_component* FDecalComponentVisualizer::ResolveDecalComponent() const
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (DataStorage == nullptr || !DataStorage->IsRowAvailable(Row))
	{
		return nullptr;
	}

	if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
	{
		return Cast<verse::decal_component>(ObjectColumn->Object.Get());
	}
	return nullptr;
}

FTransform FDecalComponentVisualizer::GetWorldTransform(const verse::decal_component& Decal)
{
	// Resolve from the verse entity/transform (as the light visualizers do), but keep scale: the decal
	// projection box scales with the transform.
	if (const verse::entity* Entity = Decal.GetEntity())
	{
		if (const verse::transform_component* TransformComponent = UE::SceneGraphAPI::GetRelevantTransformComponent(Entity))
		{
			return TransformComponent->GetGlobalFTransform();
		}
	}
	return FTransform::Identity;
}

FVector FDecalComponentVisualizer::GetDecalSize(const verse::decal_component& Decal)
{
	if (const UDecalComponent* ProxyDecal = Decal.GetProxyDecalComponent())
	{
		return ProxyDecal->DecalSize;
	}
	return FVector::ZeroVector;
}

void FDecalComponentVisualizer::Render(IToolsContextRenderAPI* RenderAPI) const
{
	using namespace DecalComponentVisualizerLocals;

	const verse::decal_component* Decal = ResolveDecalComponent();
	if (Decal == nullptr || RenderAPI == nullptr)
	{
		return;
	}

	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	if (PDI == nullptr)
	{
		return;
	}

	const FTransform DecalToWorld = GetWorldTransform(*Decal);
	const FMatrix LocalToWorld = DecalToWorld.ToMatrixWithScale();

	// Emission-direction arrow.
	DrawDirectionalArrow(PDI, DecalToWorld.ToMatrixNoScale(), DirectionArrowColor,
		DirectionArrowLength, DirectionArrowSize, SDPG_World);

	// Decal projection box.
	DrawOrientedWireBox(PDI, LocalToWorld.GetOrigin(),
		LocalToWorld.GetScaledAxis(EAxis::X), LocalToWorld.GetScaledAxis(EAxis::Y), LocalToWorld.GetScaledAxis(EAxis::Z),
		GetDecalSize(*Decal), DecalBoxColor, SDPG_World);
}

FTransform FDecalComponentVisualizer::GetTargetLocalToWorld() const
{
	if (const verse::decal_component* Decal = ResolveDecalComponent())
	{
		return GetWorldTransform(*Decal);
	}

	return FTransform::Identity;
}

UE::Geometry::FAxisAlignedBox3d FDecalComponentVisualizer::GetTargetBounds() const
{
	// Local-space bounds of the projection box. Only consumed by transform/pivot code, which is inactive here
	// because this visualizer does not provide an ISelector.
	if (const verse::decal_component* Decal = ResolveDecalComponent())
	{
		const FVector3d Extent(GetDecalSize(*Decal));
		if (!Extent.IsZero())
		{
			return UE::Geometry::FAxisAlignedBox3d(-Extent, Extent);
		}
	}

	return UE::Geometry::FAxisAlignedBox3d::Empty();
}

} // UE::InteractiveVisualizers::Entity
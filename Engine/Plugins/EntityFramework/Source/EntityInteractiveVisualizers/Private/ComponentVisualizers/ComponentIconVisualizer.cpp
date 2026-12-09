// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/ComponentIconVisualizer.h"
#include "ShowFlags/PrimitiveShowFlags.h"
#include "ShowFlags/EditorShowFlags.h"

#include "Component.h"
#include "ComponentVisualizers/ComponentVisualizerFactory.h"
#include "ComponentVisualizers/DefaultComponentIcon.h"
#include "Components/BillboardComponent.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "GenericPlatform/ICursor.h"
#include "HitProxies.h"
#include "PrimitiveDrawInterface.h"
#include "SceneView.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ShowFlags.h"
#include "TextureResource.h"
#include "ToolContextInterfaces.h"
#include "TransformEntityComponent.h"
#include "UObject/StrongObjectPtr.h"
#include "VisualizerInterfaces.h"
#include "VisualizerRowUtils.h"

/** Selects the icon's entity, as clicking one of its meshes does. */
struct HEntityComponentIconHitProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	HEntityComponentIconHitProxy(const verse::component& InComponent, bool bInStandsForSharedTransform)
		: HHitProxy(HPP_World)
		, Component(&InComponent)
		, bStandsForSharedTransform(bInStandsForSharedTransform)
	{
	}

	virtual FTypedElementHandle GetElementHandle() const override
	{
		const verse::component* ResolvedComponent = Component.Get();
		const verse::transform_component* SharedTransform = bStandsForSharedTransform ? Cast<verse::transform_component>(ResolvedComponent) : nullptr;
		const verse::entity* Entity = nullptr;
		if (SharedTransform != nullptr)
		{
			Entity = UE::InteractiveVisualizers::Entity::FindVisibleEntitySharingTransform(*SharedTransform);
		}
		else if (ResolvedComponent != nullptr)
		{
			Entity = ResolvedComponent->GetEntity();
		}
		return Entity ? UE::EntityTypedElementSupport::GetEntitySelectionElement(Entity) : FTypedElementHandle();
	}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}

	TWeakObjectPtr<const verse::component> Component;
	bool bStandsForSharedTransform = false;
};

IMPLEMENT_HIT_PROXY(HEntityComponentIconHitProxy, HHitProxy);

static TCustomShowFlag<> GEntityIconsShowFlag(TEXT("EntityIcons"), /*DefaultEnabled*/ false, SFG_Normal,
	NSLOCTEXT("EntityInteractiveVisualizers", "EntityIconsShowFlag", "Entity Icons"));

namespace UE::InteractiveVisualizers::Entity
{

namespace ComponentIconVisualizerLocals
{
	constexpr float ScreenSize = 0.0025f;

	// Same view scaling as FSpriteSceneProxy.
	float GetViewScale(const FSceneView& View, const FVector& Position)
	{
		const FMatrix& ViewToClip = View.ViewMatrices.GetViewToClip();
		const bool bIsOrthographic = ViewToClip.M[3][3] == 1.0f;
		const float ZoomFactor = FMath::Min<float>(ViewToClip.M[0][0], ViewToClip.M[1][1]);
		if (bIsOrthographic || ZoomFactor == 0.0f)
		{
			return 1.0f;
		}

		const float Radius = View.WorldToScreen(Position).W * (ScreenSize / ZoomFactor);
		return FMath::Min(Radius, 1.0f);
	}

	// GetViewScale rebuilt from the camera, where hover has no FSceneView.
	float GetViewScale(const FViewCameraState& CameraState, const FVector& Position)
	{
		const float TanHalfFOV = FMath::Tan(FMath::DegreesToRadians(0.5f * CameraState.HorizontalFOVDegrees));
		const float ZoomFactor = TanHalfFOV > 0.0f ? FMath::Min(1.0f, CameraState.AspectRatio) / TanHalfFOV : 0.0f;
		if (CameraState.bIsOrthographic || ZoomFactor == 0.0f)
		{
			return 1.0f;
		}

		const float Depth = static_cast<float>(FVector::DotProduct(Position - CameraState.Position, CameraState.Forward()));
		return FMath::Min(Depth * (ScreenSize / ZoomFactor), 1.0f);
	}

	FTransform GetEntityTransformNoScale(const verse::component& Component)
	{
		const verse::entity* Entity = Component.GetEntity();
		if (Entity == nullptr)
		{
			return FTransform::Identity;
		}

		FTransform TransformNoScale = UE::SceneGraphAPI::GetGlobalFTransform(Entity);
		TransformNoScale.RemoveScaling();
		return TransformNoScale;
	}

	bool IsRowSelected(UE::Editor::DataStorage::RowHandle Row)
	{
		using namespace UE::Editor::DataStorage;

		const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		return DataStorage != nullptr && DataStorage->HasColumns<FEntityComponentVisualizerSelectedTag>(Row);
	}

	bool IsRowHiddenInEditor(UE::Editor::DataStorage::RowHandle Row)
	{
		using namespace UE::Editor::DataStorage;

		const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const FVisibleInEditorColumn* Visibility = DataStorage != nullptr ? DataStorage->GetColumn<FVisibleInEditorColumn>(Row) : nullptr;
		return Visibility != nullptr && !Visibility->bIsVisibleInEditor;
	}

	bool IsHoverEnabled()
	{
		return GetDefault<ULevelEditorViewportSettings>()->bEnableViewportHoverFeedback;
	}

	// Same selection and hover tints as FSpriteSceneProxy.
	FLinearColor MakeHighlightColor(const FLinearColor& HighlightColor)
	{
		FLinearColor Result = FLinearColor::White + (HighlightColor * GEngine->SelectionHighlightIntensityBillboards * 10.0f);
		Result.A = 1.0f;
		return Result;
	}
}

class FComponentIconVisualizer final : public IVisualizer, public ISelector
{
public:
	FComponentIconVisualizer(UE::Editor::DataStorage::RowHandle InRow, const FComponentIconVisualizerParams& Params)
		: Row(InRow)
		, Icon(Params.Icon)
		, Color(Params.Color)
		, SpriteScale(Params.SpriteScale)
		, bUseEntityIconsShowFlag(Params.bUseEntityIconsShowFlag)
		, SpriteCategoryIndex(GEngine->GetSpriteCategoryIndex(Params.SpriteCategory))
		, bStandsForSharedTransform(Params.bStandsForSharedTransform)
	{
		ensureMsgf(Icon.IsValid(), TEXT("Component icon visualizer made without an icon texture."));
	}

	//~ Begin IVisualizer Interface
	virtual void Render(IToolsContextRenderAPI* RenderAPI) const override;

	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) const override
	{
	}

	virtual FTransform GetTargetLocalToWorld() const override;
	virtual UE::Geometry::FAxisAlignedBox3d GetTargetBounds() const override;

	virtual ISelector* GetSelector() override
	{
		return this;
	}
	//~ End IVisualizer Interface

	//~ Begin ISelector Interface
	virtual void Clear() override
	{
	}

	virtual bool HitTest(const FInputDeviceRay& ClickPos, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		return false;
	}

	virtual bool HandleClick(const FInputDeviceRay& ClickPos, const IToolsContextQueriesAPI* QueriesAPI) override
	{
		return false;
	}

	virtual bool HandleDelete() override
	{
		return false;
	}

	virtual bool HasSelection() const override
	{
		return false;
	}

	virtual UE::Geometry::FFrame3d GetSelectionFrame() const override
	{
		return UE::Geometry::FFrame3d();
	}

	virtual UE::Geometry::FAxisAlignedBox3d GetSelectionBounds() const override
	{
		return UE::Geometry::FAxisAlignedBox3d::Empty();
	}

	virtual FInputRayHit HoverHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const override;

	virtual void OnHoverUpdate(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) override
	{
		bIsHovered = true;
	}

	virtual void OnHoverExit() override
	{
		bIsHovered = false;
	}

	// Clicks go through the hit proxy instead.
	virtual FInputRayHit DragHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		return FInputRayHit();
	}

	//~ End ISelector Interface

private:
	FVector2f GetHalfExtents(const FVector2f& TextureSize, float ViewScale) const;
	FVector2f GetIconSize() const;

	const UE::Editor::DataStorage::RowHandle Row;

	TStrongObjectPtr<UTexture2D> Icon;

	const FLinearColor Color;
	const float SpriteScale;
	const bool bUseEntityIconsShowFlag;
	const int32 SpriteCategoryIndex;
	const bool bStandsForSharedTransform;

	bool bIsHovered = false;

	// Per view key: only Render knows whether a view hides the icon, and hover must follow the hovered view.
	mutable TMap<uint32, bool> IsDrawnPerView;
};

// Same sizing as FSpriteSceneProxy.
FVector2f FComponentIconVisualizer::GetHalfExtents(const FVector2f& TextureSize, float ViewScale) const
{
	return TextureSize * (0.25f * SpriteScale * UBillboardComponent::EditorScale * ViewScale);
}

// Resource size, as FSpriteSceneProxy: includes the LOD bias.
FVector2f FComponentIconVisualizer::GetIconSize() const
{
	const FTexture* TextureResource = Icon.IsValid() ? Icon->GetResource() : nullptr;
	return TextureResource ? FVector2f(static_cast<float>(TextureResource->GetSizeX()), static_cast<float>(TextureResource->GetSizeY())) : FVector2f::ZeroVector;
}

void FComponentIconVisualizer::Render(IToolsContextRenderAPI* RenderAPI) const
{
	using namespace ComponentIconVisualizerLocals;

	if (RenderAPI == nullptr)
	{
		return;
	}

	bool& bIsDrawn = IsDrawnPerView.FindOrAdd(RenderAPI->GetCameraState().ViewKey.Get(0));
	bIsDrawn = false;

	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	const FSceneView* View = RenderAPI->GetSceneView();

	if (PDI == nullptr || View == nullptr || View->Family == nullptr)
	{
		return;
	}

	const FEngineShowFlags& ShowFlags = View->Family->EngineShowFlags;
	if (!ShowFlags.As<FPrimitiveShowFlags>().BillboardSprites || ShowFlags.As<FEditorShowFlags>().Game || (bUseEntityIconsShowFlag && !GEntityIconsShowFlag.IsEnabled(ShowFlags)))
	{
		return;
	}

	// Same test as FSpriteSceneProxy: only level viewports fill the per-category visibility.
	if (View->SpriteCategoryVisibility.IsValidIndex(SpriteCategoryIndex) && !View->SpriteCategoryVisibility[SpriteCategoryIndex])
	{
		return;
	}

	const FTexture* TextureResource = Icon.IsValid() ? Icon->GetResource() : nullptr;
	const verse::component* Component = UE::InteractiveVisualizers::ResolveObjectFromRow<verse::component>(Row);
	// A shared transform's icon is removed once none of its entities is visible.
	if (TextureResource == nullptr || Component == nullptr || (!bStandsForSharedTransform && IsRowHiddenInEditor(Row)))
	{
		return;
	}

	const FVector Position = GetEntityTransformNoScale(*Component).GetTranslation();
	const FVector2f TextureSize = GetIconSize();
	const FVector2f HalfExtents = GetHalfExtents(TextureSize, GetViewScale(*View, Position));
	if (HalfExtents.IsZero())
	{
		return;
	}

	FLinearColor DrawColor = Color;
	if (IsRowSelected(Row))
	{
		DrawColor = MakeHighlightColor(GEngine->GetSelectedMaterialColor());
	}
	else if (bIsHovered && IsHoverEnabled())
	{
		DrawColor = MakeHighlightColor(GEngine->GetHoveredMaterialColor());
	}

	PDI->SetHitProxy(new HEntityComponentIconHitProxy(*Component, bStandsForSharedTransform));
	PDI->DrawSprite(
		Position,
		HalfExtents.X,
		HalfExtents.Y,
		TextureResource,
		DrawColor,
		SDPG_World,
		0.0f,
		TextureSize.X,
		0.0f,
		TextureSize.Y);
	PDI->SetHitProxy(nullptr);

	bIsDrawn = true;
}

FInputRayHit FComponentIconVisualizer::HoverHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const
{
	using namespace ComponentIconVisualizerLocals;

	if (QueriesAPI == nullptr || !IsHoverEnabled())
	{
		return FInputRayHit();
	}

	FViewCameraState CameraState;
	QueriesAPI->GetCurrentViewState(CameraState);

	const bool* bIsDrawn = IsDrawnPerView.Find(CameraState.ViewKey.Get(0));
	if (bIsDrawn == nullptr || !*bIsDrawn)
	{
		return FInputRayHit();
	}

	const verse::component* Component = UE::InteractiveVisualizers::ResolveObjectFromRow<verse::component>(Row);
	if (Component == nullptr)
	{
		return FInputRayHit();
	}

	// The sprite is a quad facing the camera, so intersect the plane through the icon along the view axis.
	const FVector Position = GetEntityTransformNoScale(*Component).GetTranslation();
	const FVector Forward = CameraState.Forward();
	const double RayDotForward = FVector::DotProduct(Ray.WorldRay.Direction, Forward);
	if (FMath::IsNearlyZero(RayDotForward))
	{
		return FInputRayHit();
	}

	const double HitDistance = FVector::DotProduct(Position - Ray.WorldRay.Origin, Forward) / RayDotForward;
	if (HitDistance <= 0.0)
	{
		return FInputRayHit();
	}

	const FVector Offset = Ray.WorldRay.PointAt(HitDistance) - Position;
	const FVector2f HalfExtents = GetHalfExtents(GetIconSize(), GetViewScale(CameraState, Position));
	if (FMath::Abs(FVector::DotProduct(Offset, CameraState.Right())) > HalfExtents.X
		|| FMath::Abs(FVector::DotProduct(Offset, CameraState.Up())) > HalfExtents.Y)
	{
		return FInputRayHit();
	}

	return FInputRayHit(HitDistance);
}

FTransform FComponentIconVisualizer::GetTargetLocalToWorld() const
{
	if (const verse::component* Component = UE::InteractiveVisualizers::ResolveObjectFromRow<verse::component>(Row))
	{
		return ComponentIconVisualizerLocals::GetEntityTransformNoScale(*Component);
	}

	return FTransform::Identity;
}

UE::Geometry::FAxisAlignedBox3d FComponentIconVisualizer::GetTargetBounds() const
{
	const FVector2f HalfExtents = GetHalfExtents(GetIconSize(), 1.0f);
	const double HalfSize = FMath::Max(HalfExtents.X, HalfExtents.Y);
	return UE::Geometry::FAxisAlignedBox3d(FVector3d(-HalfSize), FVector3d(HalfSize));
}

TSharedRef<IVisualizer> MakeComponentIconVisualizer(UE::Editor::DataStorage::RowHandle Row, const FComponentIconVisualizerParams& Params)
{
	return MakeShared<FComponentIconVisualizer>(Row, Params);
}

} // namespace UE::InteractiveVisualizers::Entity

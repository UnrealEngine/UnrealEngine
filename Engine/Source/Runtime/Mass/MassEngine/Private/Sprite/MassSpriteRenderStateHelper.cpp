// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Sprite/MassSpriteRenderStateHelper.h"

#if WITH_EDITOR

#include "Components/BillboardComponent.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "MassEngineRenderPoseFragments.h"
#include "Mesh/MassEngineMeshRenderPoseUtils.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Sprite/MassEngineSpriteFragments.h"
#include "Sprite/MassSpriteRenderStateFragment.h"
#include "StateStream/Annotation/AnnotationComponents.h"
#include "StateStream/StateStreamSceneProxyUtils.h"
#include "StateStreamTypeId.h"

// The fragment header cannot include the Engine/Internal desc header, so it carries its own copy of the default.
static_assert(UE::MassEngine::Sprite::DefaultScreenSize == UE::Sprite::DefaultScreenSize, "FMassEditorSpriteFragment::ScreenSize must default like UBillboardComponent");

namespace UE::MassEngine::Sprite::Private
{
	// The bounds and visibility of a sprite that has not been placed in the scene yet, from the fragments its setup reads.
	static FMassRenderPrimitiveFragment BuildPrimitiveState(const FMassEditorSpriteFragment& SpriteFragment, const FTransform& Transform)
	{
		FMassRenderPrimitiveFragment PrimitiveState;
		PrimitiveState.bIsVisible = true;
		FMassSpriteRenderStateHelper::CalculateSpriteBounds(SpriteFragment, Transform, PrimitiveState.LocalBounds, PrimitiveState.WorldBounds);
		return PrimitiveState;
	}
}

//----------------------------------------------------------------------//
// FMassSpriteRenderStateHelper
//----------------------------------------------------------------------//
FMassSpriteRenderStateHelper::FMassSpriteRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager
	, const FMassEditorSpriteFragment& SpriteFragment, const FMassEditorSpriteVisualizationFragment* VisualizationFragment, const FTransform& Transform)
	: FMassSpriteRenderStateHelper(InEntityHandle, InEntityManager, SpriteFragment, VisualizationFragment
		, UE::MassEngine::Sprite::Private::BuildPrimitiveState(SpriteFragment, Transform))
{
}

FMassSpriteRenderStateHelper::FMassSpriteRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager
	, const FMassEditorSpriteFragment& SpriteFragment, const FMassEditorSpriteVisualizationFragment* VisualizationFragment, FMassRenderPrimitiveFragment&& InPrimitiveState)
	: Super(InEntityHandle, InEntityManager, InPrimitiveState)
	, PrimitiveState(MoveTemp(InPrimitiveState))
{
	InitializeSpriteSceneProxyDescFromFragments(SpriteFragment, VisualizationFragment, SpriteSceneProxyDesc);
}

void FMassSpriteRenderStateHelper::CalculateSpriteBounds(const FMassEditorSpriteFragment& SpriteFragment, const FTransform& Transform
	, FBoxSphereBounds& OutLocalBounds, FBoxSphereBounds& OutWorldBounds)
{
	// Mirrors UBillboardComponent::CalcBounds, minus its transform scale: a billboard draws with absolute scale,
	// so the entity's own scale must not grow the icon's bounds either.
	const UTexture2D* Sprite = SpriteFragment.Sprite;
	const double Extent = Sprite ? static_cast<double>(FMath::Max(Sprite->GetSizeX(), Sprite->GetSizeY())) : 1.0;

	OutLocalBounds = FBoxSphereBounds(FVector::ZeroVector, FVector(Extent, Extent, Extent), FMath::Sqrt(3.0 * FMath::Square(Extent)));
	OutWorldBounds = FBoxSphereBounds(Transform.GetLocation(), OutLocalBounds.BoxExtent, OutLocalBounds.SphereRadius);
}

void FMassSpriteRenderStateHelper::InitializeSpriteSceneProxyDescFromFragments(const FMassEditorSpriteFragment& SpriteFragment
	, const FMassEditorSpriteVisualizationFragment* VisualizationFragment, FSpriteSceneProxyDesc& OutSpriteSceneProxyDesc)
{
	OutSpriteSceneProxyDesc.Sprite = SpriteFragment.Sprite;
	OutSpriteSceneProxyDesc.SpriteCategory = SpriteFragment.SpriteCategory;
	OutSpriteSceneProxyDesc.Color = SpriteFragment.Color;
	OutSpriteSceneProxyDesc.ScreenSize = SpriteFragment.ScreenSize;
	OutSpriteSceneProxyDesc.SpriteScale = SpriteFragment.SpriteScale;
	OutSpriteSceneProxyDesc.bIsScreenSizeScaled = SpriteFragment.bIsScreenSizeScaled;

	// The entity transform only positions the icon.
	// A billboard component uses absolute scale and this keeps that property.
	OutSpriteSceneProxyDesc.TransformScale = 1.0f;
	// A change of the global editor scale reaches a live icon on its next rebuild.
	OutSpriteSceneProxyDesc.EditorScale = UBillboardComponent::EditorScale;

	// Matches UBillboardComponent::bHiddenInGame.
	// The icon is editor furniture, so a world that honours the game hidden flag gets no proxy at all
	// (see FMassPrimitiveRenderStateHelper::ShouldCreateRenderState),
	// while an editor world still draws it.
	OutSpriteSceneProxyDesc.bIsHidden = true;

	if (VisualizationFragment)
	{
		// No level-instance editing state: the editor drives it on mesh components only, so an icon never renders in it.
		UE::MassEngine::Mesh::InitializePrimitiveSceneProxyDescFromEditorState(
			{
				.bShouldRenderSelected = static_cast<bool>(VisualizationFragment->bShouldRenderSelected),
				.bHiddenInEditor = static_cast<bool>(VisualizationFragment->bHiddenInEditor),
			}, OutSpriteSceneProxyDesc);
	}
}

void FMassSpriteRenderStateHelper::RefreshFromFragments(const EMassRenderStateChange Changes, const FMassEntityView& EntityView, const FTransform& RenderTransform
	, FMassRenderPrimitiveFragment& RenderPrimitiveFragment)
{
	// A component-only removal strips the authored fragment at once and this render state through a deferred command,
	// so a signal raised before the removal can land in between.
	const FMassEditorSpriteFragment* SpriteFragmentPtr = EntityView.GetConstSharedFragmentDataPtr<FMassEditorSpriteFragment>();
	if (!SpriteFragmentPtr)
	{
		return;
	}
	const FMassEditorSpriteFragment& SpriteFragment = *SpriteFragmentPtr;
	const FMassEditorSpriteVisualizationFragment* VisualizationFragment = EntityView.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>();

	// Bounds are the one piece of state that lives outside the desc, so a move is the one change needing its own branch.
	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::Transform | EMassRenderStateChange::RenderStateDirty))
	{
		CalculateSpriteBounds(SpriteFragment, RenderTransform, RenderPrimitiveFragment.LocalBounds, RenderPrimitiveFragment.WorldBounds);
	}

	// Every change this kind hears about feeds the desc, so rewrite it whole rather than mapping each bit to the fields it moved.
	InitializeSpriteSceneProxyDescFromFragments(SpriteFragment, VisualizationFragment, SpriteSceneProxyDesc);
}

FMassPrimitiveRenderPose FMassSpriteRenderStateHelper::GetRenderPose(const FMassEntityView& EntityView) const
{
	return FMassPrimitiveRenderPose
		{
			.Transform = UE::MassEngine::RenderPose::GetRenderTransform(EntityView),
			.bRenderOnly = UE::MassEngine::Mesh::HasRenderOnlyPose(EntityView),
		};
}

bool FMassSpriteRenderStateHelper::IsHiddenInEditor() const
{
	const FMassEditorSpriteVisualizationFragment* VisualizationFragment
		= GetEntityManager().GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>(EntityHandle);
	return VisualizationFragment && VisualizationFragment->bHiddenInEditor;
}

TNotNull<const UScriptStruct*> FMassSpriteRenderStateHelper::GetSceneProxyCreatedTagType() const
{
	return FMassEditorSpriteSceneProxyCreatedTag::StaticStruct();
}

void FMassSpriteRenderStateHelper::WriteAnnotationComponents(const EMassRenderStateChange Changes)
{
	using namespace UE::StateStream::Annotation;

	FMassEntityManager& Manager = GetEntityManager();
	// A component-only removal strips the authored fragment at once and this render state through a deferred command,
	// so a signal raised before the removal can land in between.
	const FMassEditorSpriteFragment* SpriteFragment = Manager.GetConstSharedFragmentDataPtr<FMassEditorSpriteFragment>(EntityHandle);
	if (!SpriteFragment)
	{
		return;
	}
	const FMassEditorSpriteVisualizationFragment* VisualizationFragment = Manager.GetConstSharedFragmentDataPtr<FMassEditorSpriteVisualizationFragment>(EntityHandle);

	FSpriteComponent SpriteComponent;
	SpriteComponent.Texture = SpriteFragment->Sprite;
	SpriteComponent.Color = SpriteFragment->Color;
	SpriteComponent.ScreenSize = SpriteFragment->ScreenSize;
	// A quarter world unit per texel at unit scale, as a billboard draws.
	SpriteComponent.Scale = 0.25f * SpriteFragment->SpriteScale * UBillboardComponent::EditorScale;
	SpriteComponent.bScreenSizeScaled = SpriteFragment->bIsScreenSizeScaled;
	if (GIsEditor && GEngine)
	{
		SpriteComponent.SpriteCategoryIndex = GEngine->GetSpriteCategoryIndex(SpriteFragment->SpriteCategory);
	}

	// Editor furniture, hidden in game as UBillboardComponent is.
	FVisibilityComponent Visibility;
	Visibility.bVisibleInGame = false;
	Visibility.bVisibleInEditor = !(VisualizationFragment && VisualizationFragment->bHiddenInEditor);

	const bool bSelected = VisualizationFragment && VisualizationFragment->bShouldRenderSelected;

	AnnotationHandle.SetComponentData(MoveTemp(SpriteComponent));
	AnnotationHandle.SetComponentData(MoveTemp(Visibility));
	AnnotationHandle.SetComponentData(FEditorStateComponent{ .bSelected = bSelected });

	if (EnumHasAnyFlags(Changes, EMassRenderStateChange::Transform | EMassRenderStateChange::RenderStateDirty))
	{
		// The render pose only positions the icon: a billboard ignores its scale too.
		AnnotationHandle.SetComponentData(FTransformComponent{ FTransform(GetTransform().GetLocation()) });
	}
}

EMassRenderStateCreateResult FMassSpriteRenderStateHelper::CreatePrimitiveRenderState(FMassCreateRenderStateContext& Context)
{
	// The cvar picks the path for render state created from here on; an entity created before a change keeps its proxy until rebuilt.
	if (UE::StateStream::Annotation::IsEnabled())
	{
		if (UE::StateStream::FStateStreamProducer* GameProducer = UE::StateStream::GetGameProducer(GetWorld()))
		{
			GameProducer->CreateEntityData(AnnotationHandle, UE::StateStream::Annotation::FAnnotationEntity(), GetEntitySourceTypeId(),
				UE::StateStream::GetEntityMobility(SpriteSceneProxyDesc.Mobility));
		}
		if (!AnnotationHandle.IsHandleValid())
		{
			// Never falls back to the proxy while annotations are the enabled path: the create pass retries instead.
			return EMassRenderStateCreateResult::Pending;
		}

		TArray<TRefCountPtr<HHitProxy>> HitProxies;
		AnnotationHitProxy = CreatePrimitiveHitProxies(HitProxies);
		UE::StateStream::Annotation::FOwnerComponent OwnerComponent;
		OwnerComponent.OwnerPrimitiveId = GetPrimitiveSceneId();
		if (AnnotationHitProxy)
		{
			OwnerComponent.HitProxyId = AnnotationHitProxy->Id;
		}
		AnnotationHandle.SetComponentData(MoveTemp(OwnerComponent));

		WriteAnnotationComponents(EMassRenderStateChange::RenderStateDirty);
		return EMassRenderStateCreateResult::Done;
	}

	return Super::CreatePrimitiveRenderState(Context);
}

EMassRenderStateApplyResult FMassSpriteRenderStateHelper::ApplyChangesInPlace(const EMassRenderStateChange Changes, FMassUpdateRenderStateContext& Context)
{
	if (!AnnotationHandle.IsHandleValid())
	{
		return Super::ApplyChangesInPlace(Changes, Context);
	}

	WriteAnnotationComponents(Changes);
	return EMassRenderStateApplyResult::Applied;
}

void FMassSpriteRenderStateHelper::ReleaseRenderState(FMassDestroyRenderStateContext* Context)
{
	if (AnnotationHandle.IsHandleValid())
	{
		AnnotationHandle.ReleaseEntityData();
		AnnotationHitProxy.SafeRelease();
		return;
	}
	Super::ReleaseRenderState(Context);
}

bool FMassSpriteRenderStateHelper::PreInvalidateRenderState()
{
	bInvalidatingAnnotation = AnnotationHandle.IsHandleValid();
	return bInvalidatingAnnotation || Super::PreInvalidateRenderState();
}

void FMassSpriteRenderStateHelper::PostInvalidateRenderState()
{
	if (bInvalidatingAnnotation)
	{
		bInvalidatingAnnotation = false;
		return;
	}
	Super::PostInvalidateRenderState();
}

bool FMassSpriteRenderStateHelper::IsRenderStateCreated() const
{
	return AnnotationHandle.IsHandleValid() || Super::IsRenderStateCreated();
}

UMaterialInterface* FMassSpriteRenderStateHelper::GetMaterial(const int32 ElementIndex) const
{
	return nullptr;
}

int32 FMassSpriteRenderStateHelper::GetNumMaterials() const
{
	return 0;
}

void FMassSpriteRenderStateHelper::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, const bool bGetDebugMaterials) const
{
	// Only ever adds to the caller's list, like every other implementation; a sprite has nothing to add.
}

bool FMassSpriteRenderStateHelper::ShouldCreateRenderState() const
{
	return SpriteSceneProxyDesc.Sprite && Super::ShouldCreateRenderState();
}

FPrimitiveSceneProxyDesc& FMassSpriteRenderStateHelper::GetSceneProxyDesc()
{
	return SpriteSceneProxyDesc;
}

const FPrimitiveSceneProxyDesc& FMassSpriteRenderStateHelper::GetSceneProxyDesc() const
{
	return SpriteSceneProxyDesc;
}

void FMassSpriteRenderStateHelper::ResetSceneProxyDescUnsupportedProperties()
{
	Super::ResetSceneProxyDescUnsupportedProperties();

	// Restores what the primitive base clears for meshes: an editor sprite is exactly the case editor compositing exists for.
	// Without it the icon rasterizes into the main pass, depth-tested against the world instead of drawn over it.
	SpriteSceneProxyDesc.bUseEditorCompositing = true;
}

FPrimitiveSceneProxy* FMassSpriteRenderStateHelper::CreateSceneProxy(EMassSceneProxyCreationError* OutError)
{
	if (OutError)
	{
		*OutError = EMassSceneProxyCreationError::None;
	}

	if (!SpriteSceneProxyDesc.Sprite)
	{
		// A guard the create pass never reaches: ShouldCreateRenderState gates on the texture.
		// InvalidMesh rather than WaitingPSOs: a sprite never precaches.
		if (OutError)
		{
			*OutError = EMassSceneProxyCreationError::InvalidMesh;
		}
		return nullptr;
	}

	check(GetWorld());
	check(GetScene());

	InitializeSceneProxyDescDynamicProperties();

	PrimitiveSceneData.SceneProxy = ::CreateSpriteSceneProxy(SpriteSceneProxyDesc);
	return PrimitiveSceneData.SceneProxy;
}

int32 FMassSpriteRenderStateHelper::GetEntitySourceTypeId() const
{
	return UE::StateStream::GetSourceTypeId<FMassSpriteRenderStateHelper>();
}

#endif // WITH_EDITOR

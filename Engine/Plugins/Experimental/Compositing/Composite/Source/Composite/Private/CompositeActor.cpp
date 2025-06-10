// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeActor.h"

#include "CompositeCoreSubsystem.h"
#include "CompositeModule.h"
#include "CompositeCoreSettings.h"

#include "Components/CompositeShadowReflectionCatcherComponent.h"
#include "Components/CompositeViewProjectionComponent.h"
#include "Layers/CompositeLayerShadowReflection.h"
#include "Layers/CompositeLayerPlate.h"
#include "Layers/CompositeLayerMainRender.h"

#include "Algo/Rotate.h"
#include "Components/PrimitiveComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Texture.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "SceneView.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectIterator.h"

#if WITH_EDITOR
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"

/** The editor object. */
extern UNREALED_API class UEditorEngine* GEditor;
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(CompositeActor)

DECLARE_CYCLE_STAT(TEXT("Composite - Actor Tick"), STAT_Composite_Actor_Tick, STATGROUP_Composite);
DECLARE_CYCLE_STAT(TEXT("Composite - Actor EndOfFrame Update"), STAT_Composite_Actor_EndOfFrameUpdate, STATGROUP_Composite);

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			/** Return solo layer from list. */
			TObjectPtr<UCompositeLayerBase> FindSoloLayer(TArrayView<const TObjectPtr<UCompositeLayerBase>> InLayers)
			{
				TObjectPtr<UCompositeLayerBase> SoloLayer;

				// Iterate backwards so that lower passes in the UI are executed first
				for (const TObjectPtr<UCompositeLayerBase>& Layer : InLayers)
				{
					if (!IsValid(Layer) || !Layer->bIsEnabled)
					{
						continue;
					}

					if (Layer->bIsSolo)
					{
						SoloLayer = Layer;
					}
				}

				return SoloLayer;
			}

			/** Convenience function to register layers in the traversal context, while returning proxies for each layer input. */
			void RegisterLayers(UCompositeLayerBase::FTraversalContext& Context, TArrayView<const TObjectPtr<UCompositeLayerBase>> InLayers, FSceneRenderingBulkObjectAllocator& InFrameAllocator, TArray<const FCompositeCorePassProxy*>& OutProxies)
			{
				OutProxies.Reserve(InLayers.Num());
				Context.bIsSolo = (InLayers.Num() == 1);

				// Iterate backwards so that lower passes in the UI are executed first
				const int32 FirstPassIndex = InLayers.Num() - 1;

				TOptional<int32> FirstValidPassIndex;
				for (int32 LayerIndex = FirstPassIndex; LayerIndex >= 0; --LayerIndex)
				{
					const TObjectPtr<UCompositeLayerBase>& Layer = InLayers[LayerIndex];
					if (IsValid(Layer) && Layer->bIsEnabled)
					{
						FirstValidPassIndex = LayerIndex;
						break;
					}
				}

				for (int32 LayerIndex = FirstPassIndex; LayerIndex >= 0; --LayerIndex)
				{
					const TObjectPtr<UCompositeLayerBase>& Layer = InLayers[LayerIndex];
					if (!IsValid(Layer) || !Layer->bIsEnabled)
					{
						continue;
					}

					Context.bIsFirstPass = (LayerIndex == FirstValidPassIndex);

					FCompositeCorePassProxy* OutProxy;
					if (Layer->GetProxy(Context, InFrameAllocator, OutProxy))
					{
						OutProxies.Add(OutProxy);
					}
				}
			}

			/* Get post-processing render work (per frame) given the current composite actor properties. */
			UE::CompositeCore::FPostRenderWork GetPostRenderWork(const ACompositeActor& InCompositeActor)
			{
				if (InCompositeActor.CompositeLayers.IsEmpty())
				{
					return {};
				}

				UE::CompositeCore::FPostRenderWork RenderWork;
				TArray<TObjectPtr<UCompositeLayerBase>> Layers;

				TObjectPtr<UCompositeLayerBase> SoloLayer = FindSoloLayer(InCompositeActor.CompositeLayers);
				if (IsValid(SoloLayer))
				{
					Layers.Add(SoloLayer);
				}
				else
				{
					Layers = InCompositeActor.CompositeLayers;
				}

				{
					UCompositeLayerBase::FTraversalContext Context;
					RegisterLayers(Context, Layers, *RenderWork.FrameAllocator, RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::Tonemap));
					
					RenderWork.ExternalInputs = Context.ExternalTextures;
					RenderWork.PreprocessingPasses = Context.PreprocessingPasses;
				}

				// TODO: Recycle work between SSR input & after-tonemap composite step.
				if (InCompositeActor.bEnableScreenSpaceReflections)
				{
					UCompositeLayerBase::FTraversalContext TempContext;
					RegisterLayers(TempContext, Layers, *RenderWork.FrameAllocator, RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::SSRInput));
				}

				return RenderWork;
			}

			void SetCaptureEveryFrame(TMap<TWeakObjectPtr<const UCompositeLayerBase>, TObjectPtr<UCompositeShadowReflectionCatcherComponent>>& InComponents, bool bState)
			{
				for (auto& Pair : InComponents)
				{
					TObjectPtr<UCompositeShadowReflectionCatcherComponent>& Component = Pair.Value;
					if (IsValid(Component))
					{
						Component->bCaptureEveryFrame = bState;
					}
				}
			}
		}
	}
}

ACompositeActor::ACompositeActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, ViewProjectionComponent{}
	, bIsEnabled{true}
// TODO: Can we find the current viewport render resolution instead?
// View rects are only accessible from the render thread, but maybe there is an alternative.
// This isn't needed by custom render passes, only regular scene capture render targets...
	, RenderResolution{1920, 1080}
	, bEnableScreenSpaceReflections{true}
	, bOverridesViewUserFlags{true}
	, ViewUserFlags{1}
	, bIsModifyingAProperty{false}
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	PrimaryActorTick.bStartWithTickEnabled = true;
	bAllowTickBeforeBeginPlay = true;

	SetActorEnableCollision(false);

	RootComponent = CreateDefaultSubobject<USceneComponent>(USceneComponent::GetDefaultSceneRootVariableName());

	ViewProjectionComponent = CreateDefaultSubobject<UCompositeViewProjectionComponent>(TEXT("CameraViewProjectionComponent"));
	AddInstanceComponent(ViewProjectionComponent);

	// Default layers when creating a new actor
	CompositeLayers.Reserve(3);
	CompositeLayers.Add(CreateDefaultSubobject<UCompositeLayerMainRender>(TEXT("MainRenderLayer")));
	CompositeLayers.Add(CreateDefaultSubobject<UCompositeLayerShadowReflection>(TEXT("ShadowReflectionLayer")));
	CompositeLayers.Add(CreateDefaultSubobject<UCompositeLayerPlate>(TEXT("PlateLayer")));

	// By default, we disable the shadow reflection catcher due to its significant added cost.
	CompositeLayers[1]->bIsEnabled = false;
}

ACompositeActor::~ACompositeActor() = default;

void ACompositeActor::PostRegisterAllComponents()
{
	using namespace UE::Composite::Private;

	Super::PostRegisterAllComponents();

#if WITH_EDITOR
	if (IsTemplate() || bIsModifyingAProperty)
	{
		return;
	}
#endif

	if (IsActive())
	{
		ApplyAllState();
	}
}

void ACompositeActor::UnregisterAllComponents(bool bForReregister)
{
	using namespace UE::Composite::Private;

	Super::UnregisterAllComponents(bForReregister);

	if (bForReregister || bIsModifyingAProperty)
	{
		return;
	}

	RemoveAllState();
}

void ACompositeActor::PostUnregisterAllComponents()
{
	Super::PostUnregisterAllComponents();
}

void ACompositeActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	SCOPE_CYCLE_COUNTER(STAT_Composite_Actor_Tick);

	if (!IsActive())
	{
		return;
	}

	UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());
	if (IsValid(Subsystem))
	{
		Subsystem->SetPostRenderWork(UE::Composite::Private::GetPostRenderWork(*this));

		UE::CompositeCore::FBuiltInRenderPassOptions Options;
		if (bOverridesViewUserFlags)
		{
			Options.ViewUserFlagsOverride = ViewUserFlags;
		}
		Subsystem->SetBuiltInRenderPassOptions(Options);
	}
}

#if WITH_EDITOR
void ACompositeActor::PreEditChange(FProperty* PropertyAboutToChange)
{
	TOptional<TGuardValue<bool>> ModifyingPropertyGuard;
	if (!IsActorBeingDestroyed())
	{
		if ((GEditor && GEditor->bIsSimulatingInEditor && GetWorld() != nullptr) || ReregisterComponentsWhenModified())
		{
			if (PropertyAboutToChange)
			{
				ModifyingPropertyGuard.Emplace(bIsModifyingAProperty, true);
			}
		}
	}

	Super::PreEditChange(PropertyAboutToChange);

	if (PropertyAboutToChange && PropertyAboutToChange->GetFName() == GET_MEMBER_NAME_CHECKED(ThisClass, CompositeLayers))
	{
		PreEditCompositeLayers = CompositeLayers;
	}
	else
	{
		PreEditCompositeLayers.Reset();
	}
}

void ACompositeActor::PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedChainEvent)
{
	TGuardValue<bool> ModifyingPropertyGuard{ bIsModifyingAProperty, true };

	Super::PostEditChangeChainProperty(PropertyChangedChainEvent);

	const FName PropertyName = PropertyChangedChainEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bIsEnabled))
	{
		SetEnabled(bIsEnabled);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CompositeLayers))
	{
		// Verify that there isn't another container property node further down in the chain (so we don't respond to array change events from a different array!)
		bool bWasNestedContainerChanged = false;
		FEditPropertyChain::TDoubleLinkedListNode* Node = PropertyChangedChainEvent.PropertyChain.GetActiveNode()->GetNextNode();
		while (!bWasNestedContainerChanged && Node && Node->GetValue())
		{
			bWasNestedContainerChanged = Node->GetValue()->IsA<FArrayProperty>() || Node->GetValue()->IsA<FSetProperty>() || Node->GetValue()->IsA<FMapProperty>();
			Node = Node->GetNextNode();
		}

		if (!bWasNestedContainerChanged)
		{
			const int32 ArrayIndex = PropertyChangedChainEvent.GetArrayIndex(PropertyName.ToString());

			int32 MainRenderIndex = INDEX_NONE;
			
			for (int32 Index =0; Index < CompositeLayers.Num(); ++Index)
			{
				const TObjectPtr<UCompositeLayerBase>& Layer = CompositeLayers[Index];

				if (!IsValid(Layer) || !Layer->bIsEnabled)
				{
					continue;
				}

				if (Layer->IsA(UCompositeLayerMainRender::StaticClass()))
				{
					MainRenderIndex = Index;
				}
			}

			if (PropertyChangedChainEvent.ChangeType == EPropertyChangeType::ArrayAdd)
			{
				// Always add elements at the start of the array (top of the stack)
				Algo::Rotate(CompositeLayers, CompositeLayers.Num() - 1);
			}
			else if (PropertyChangedChainEvent.ChangeType == EPropertyChangeType::ValueSet || PropertyChangedChainEvent.ChangeType == EPropertyChangeType::Duplicate)
			{
				if (CompositeLayers.IsValidIndex(ArrayIndex))
				{
					if (const UCompositeLayerShadowReflection* CompositeLayer = Cast<UCompositeLayerShadowReflection>(CompositeLayers[ArrayIndex]))
					{
						FindOrCreateReflectionShadowCatcherPair(CompositeLayer, {});
					}
				}
			}
			else if (PropertyChangedChainEvent.ChangeType == EPropertyChangeType::ArrayRemove)
			{
				if (PreEditCompositeLayers.IsValidIndex(ArrayIndex))
				{
					if (const UCompositeLayerShadowReflection* CompositeLayer = Cast<UCompositeLayerShadowReflection>(PreEditCompositeLayers[ArrayIndex]))
					{
						DestroyReflectionShadowCatcherPair(CompositeLayer);
					}
				}
			}
			else if (PropertyChangedChainEvent.ChangeType == EPropertyChangeType::ArrayClear)
			{
				for (const UCompositeLayerBase* CompositeLayer : PreEditCompositeLayers)
				{
					DestroyReflectionShadowCatcherPair(CompositeLayer);
				}
			}

			if (PropertyChangedChainEvent.PropertyChain.Num() <= 1)
			{
				// We only activate the holdout composite pipeline if the plate layer is below the main render
				for (int32 Index = 0; Index < CompositeLayers.Num(); ++Index)
				{
					if (UCompositeLayerPlate* PlateLayer = Cast<UCompositeLayerPlate>(CompositeLayers[Index]))
					{
						const bool bHoldoutComposite = Index > MainRenderIndex;
						PlateLayer->SetHoldoutComposite(bHoldoutComposite);
					}
				}
			}
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Camera))
	{
		if (IsValid(ViewProjectionComponent))
		{
			ViewProjectionComponent->SetTargetComponent(Camera);
		}
	}
}

void ACompositeActor::SetIsTemporarilyHiddenInEditor(bool bIsHidden)
{
	Super::SetIsTemporarilyHiddenInEditor(bIsHidden);

	if (IsActive())
	{
		ApplyAllState();
	}
	else
	{
		RemoveAllState();
	}
}

bool ACompositeActor::ShouldTickIfViewportsOnly() const
{
	return true;
}
#endif

bool ACompositeActor::IsEnabled() const
{
	return bIsEnabled;
}

void ACompositeActor::SetEnabled(bool bInEnabled)
{
	bIsEnabled = bInEnabled;

	if (IsActive())
	{
		ApplyAllState();
	}
	else
	{
		RemoveAllState();
	}
}

FComponentReference& ACompositeActor::GetCamera()
{
	return Camera;
}

void ACompositeActor::SetCamera(const FComponentReference& InComponentReference)
{
	Camera = InComponentReference;
	
	if (IsValid(ViewProjectionComponent))
	{
		ViewProjectionComponent->SetTargetComponent(Camera);
	}
}

TShadowReflectionCatcherPair ACompositeActor::FindOrCreateReflectionShadowCatcherPair(const UCompositeLayerBase* InLayer, const TArray<TObjectPtr<AActor>>& InActorsToHide)
{
	bool bComponentCreated = false;

	if (!ReflectionShadowCatchers_CG.Contains(InLayer))
	{
		const FName UniqueName = MakeUniqueObjectName(this, UCompositeShadowReflectionCatcherComponent::StaticClass(), FName("ShadowReflectionCatcher_CG"));
		UCompositeShadowReflectionCatcherComponent* Component = NewObject<UCompositeShadowReflectionCatcherComponent>(this, UniqueName, RF_Transactional);
		Component->SetupAttachment(RootComponent);
		Component->RegisterComponent();
		AddInstanceComponent(Component);
		
		ReflectionShadowCatchers_CG.Add(InLayer, Component);
		bComponentCreated = true;
	}

	if (!ReflectionShadowCatchers_NoCG.Contains(InLayer))
	{
		const FName UniqueName = MakeUniqueObjectName(this, UCompositeShadowReflectionCatcherComponent::StaticClass(), FName("ShadowReflectionCatcher_NoCG"));
		UCompositeShadowReflectionCatcherComponent* Component = NewObject<UCompositeShadowReflectionCatcherComponent>(this, UniqueName, RF_Transactional);
		Component->SetupAttachment(RootComponent);
		Component->RegisterComponent();
		AddInstanceComponent(Component);

		ReflectionShadowCatchers_NoCG.Add(InLayer, Component);
		bComponentCreated = true;
	}

#if WITH_EDITOR
	if (bComponentCreated)
	{
		FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").BroadcastComponentsEdited();
	}
#endif

	TShadowReflectionCatcherPair OutPair;
	OutPair[0] = ReflectionShadowCatchers_CG[InLayer];
	OutPair[1] = ReflectionShadowCatchers_NoCG[InLayer];
	OutPair[1]->HiddenActors = InActorsToHide;

	return OutPair;
}

void ACompositeActor::DestroyReflectionShadowCatcherPair(const UCompositeLayerBase* InLayer)
{
	bool bComponentRemoved = false;

	{
		TObjectPtr<UCompositeShadowReflectionCatcherComponent> RemovedComponent;
		if (ReflectionShadowCatchers_CG.RemoveAndCopyValue(InLayer, RemovedComponent))
		{
			if (IsValid(RemovedComponent))
			{
				RemoveInstanceComponent(RemovedComponent);
				RemovedComponent->UnregisterComponent();
				RemovedComponent->DestroyComponent();

				bComponentRemoved = true;
			}
		}
	}

	{
		TObjectPtr<UCompositeShadowReflectionCatcherComponent> RemovedComponent;
		if (ReflectionShadowCatchers_NoCG.RemoveAndCopyValue(InLayer, RemovedComponent))
		{
			if (IsValid(RemovedComponent))
			{
				RemoveInstanceComponent(RemovedComponent);
				RemovedComponent->UnregisterComponent();
				RemovedComponent->DestroyComponent();

				bComponentRemoved = true;
			}
		}
	}

#if WITH_EDITOR
	if (bComponentRemoved)
	{
		FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor").BroadcastComponentsEdited();
	}
#endif
}

void ACompositeActor::SetReflectionShadowCatcherCaptureEveryFrame(const UCompositeLayerBase* InLayer, bool bState)
{
	TObjectPtr<UCompositeShadowReflectionCatcherComponent>* Component0 = ReflectionShadowCatchers_CG.Find(InLayer);
	if (Component0)
	{
		(*Component0)->bCaptureEveryFrame = bState;
	}

	TObjectPtr<UCompositeShadowReflectionCatcherComponent>* Component1 = ReflectionShadowCatchers_NoCG.Find(InLayer);
	if (Component1)
	{
		(*Component1)->bCaptureEveryFrame = bState;
	}
}

bool ACompositeActor::IsActive() const
{
	bool bIsActive = bIsEnabled;

#if WITH_EDITOR
	if (IsTemporarilyHiddenInEditor())
	{
		bIsActive = false;
	}
#endif

	return bIsActive;
}

void ACompositeActor::ApplyAllState()
{
	UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());

	OnEnabledStateChange.ExecuteIfBound(true, Subsystem);

	UE::Composite::Private::SetCaptureEveryFrame(ReflectionShadowCatchers_CG, true);
	UE::Composite::Private::SetCaptureEveryFrame(ReflectionShadowCatchers_NoCG, true);
}

void ACompositeActor::RemoveAllState()
{
	UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());

	OnEnabledStateChange.ExecuteIfBound(false, Subsystem);
	
	if (IsValid(Subsystem))
	{
		Subsystem->ResetPostRenderWork();
		Subsystem->ResetBuiltInRenderPassOptions();
	}

	UE::Composite::Private::SetCaptureEveryFrame(ReflectionShadowCatchers_CG, false);
	UE::Composite::Private::SetCaptureEveryFrame(ReflectionShadowCatchers_NoCG, false);
}



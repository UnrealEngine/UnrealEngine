// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mask2D/AvaMask2DReadModifier.h"
#include "AvaDataView.h"
#include "AvaMaskLog.h"
#include "AvaMaskSettings.h"
#include "AvaMaskSubsystem.h"
#include "AvaMaskUtilities.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Engine.h"
#include "GeometryMaskCanvas.h"
#include "GeometryMaskCanvasResource.h"
#include "MaterialBridge/AvaMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "MaterialBridge/Context/AvaMaterialBridgeApplyStateContext.h"
#include "MaterialBridge/Context/AvaMaterialBridgeReadSlotContext.h"
#include "MaterialBridge/Context/AvaMaterialBridgeStoreStateContext.h"
#include "MaterialBridge/Context/AvaMaterialBridgeWriteSlotContext.h"
#include "MaterialBridge/Slot/AvaMaterialBridgeReadSlot.h"
#include "MaterialBridge/Slot/AvaMaterialBridgeWriteSlot.h"
#include "MaterialBridge/Slot/CommonFeatures/AvaMaterialBridgeBlendModeFeature.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Modifiers/ActorModifierCoreStack.h"
#include "Modifiers/Utilities/ActorModifierCoreUtilities.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

#define LOCTEXT_NAMESPACE "AvaMask2DReadModifier"

#if WITH_EDITOR
const TAvaPropertyChangeDispatcher<UAvaMask2DReadModifier> UAvaMask2DReadModifier::PropertyChangeDispatcher =
{
	{ GET_MEMBER_NAME_CHECKED(UAvaMask2DReadModifier, BaseOpacity), &UAvaMask2DReadModifier::OnBaseOpacityChanged }
};
#endif

void UAvaMask2DReadModifier::SetBaseOpacity(float InBaseOpacity)
{
	InBaseOpacity = FMath::Clamp(InBaseOpacity, 0.0f, 1.0f);
	if (!FMath::IsNearlyEqual(BaseOpacity, InBaseOpacity))
	{
		BaseOpacity = InBaseOpacity;
		OnBaseOpacityChanged();
	}
}

#if WITH_EDITOR
void UAvaMask2DReadModifier::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	UAvaMask2DReadModifier::PropertyChangeDispatcher.OnPropertyChanged(this, InPropertyChangedEvent);
}

void UAvaMask2DReadModifier::OnMaterialCompiled(UMaterialInterface* InMaterial)
{
	if (!InMaterial)
	{
		return;
	}

	const int32 RemovedMaterialPreStateCount = MaterialPreStates.RemoveAll(
		[InMaterial](const FAvaMask2DMaterialState& InMaterialState)
		{
			return InMaterialState.IsDependentOf(InMaterial);
		});

	if (RemovedMaterialPreStateCount > 0)
	{
		MarkModifierDirty();
	}
}

void UAvaMask2DReadModifier::OnPIEEnded(bool bInIsSimulating)
{
	// Used to refresh mask canvas
	MarkModifierDirty();
}
#endif

void UAvaMask2DReadModifier::Apply()
{
	Super::Apply();

	if (UGeometryMaskCanvas* Canvas = GetCurrentCanvas())
	{
		for (TPair<TObjectPtr<UObject>, TInstancedStruct<FAvaMaterialContainerState>>& Pair : MaterialContainerStates)
		{
			if (Pair.Key)
			{
				ApplyRead(Pair.Key, Canvas);
			}
		}
	}

	Next();
}

void UAvaMask2DReadModifier::OnRenderStateUpdated(AActor* InActor, UActorComponent* InComponent)
{
	Super::OnRenderStateUpdated(InActor, InComponent);

	if (!CanMarkModifierDirty())
	{
		return;
	}

	const UActorModifierCoreBase* MaskModifier = UE::ActorModifierCore::Utilities::FindFirstActorModifierByClass(InActor, UAvaMask2DBaseModifier::StaticClass());

	// Only trigger update if first modifier found in the hierarchy above us is this modifier
	if (MaskModifier != this)
	{
		return;
	}

	const UE::Ava::FMaterialBridge* const MaterialBridge = UE::Ava::FMaterialBridgeRegistry::Get().GetMaterialBridge(UE::Ava::FConstDataView(InComponent));
	if (!MaterialBridge)
	{
		return;
	}

	bool bHasMaterials = false;

	MaterialBridge->AccessSlots(UE::Ava::FMaterialBridgeReadSlotContext(InComponent), 
		[&bHasMaterials](const UE::Ava::FMaterialBridgeReadSlotContext&, const UE::Ava::FMaterialBridgeReadSlot& InSlot)->UE::Ava::EControlFlow
		{
			bHasMaterials = true;
			return UE::Ava::EControlFlow::Break;
		}
		, /*Options*/{});

	if (bHasMaterials)
	{
		RemoveFromActor(InActor);
		MarkModifierDirty();
	}
}

void UAvaMask2DReadModifier::RemoveFromActor(AActor* InActor)
{
	Super::RemoveFromActor(InActor);

	MaterialContainerStates.Remove(InActor);

	for (FAvaMask2DMaterialState& PreState : MaterialPreStates)
	{
		PreState.TopmostMaterialContainers.Remove(InActor);
	}

	MaterialPreStates.RemoveAll(
		[](const FAvaMask2DMaterialState& InState)
		{
			return InState.TopmostMaterialContainers.IsEmpty();
		});
}

EBlendMode UAvaMask2DReadModifier::GetBlendMode() const
{
	return bUseBlur || bUseFeathering ? EBlendMode::BLEND_Translucent : EBlendMode::BLEND_Masked;
}

bool UAvaMask2DReadModifier::ApplyRead(TNotNull<UObject*> InMaterialContainer, TNotNull<const UGeometryMaskCanvas*> InCurrentCanvas)
{
	const UE::Ava::FMaterialBridge* const MaterialBridge = UE::Ava::FMaterialBridgeRegistry::Get().GetMaterialBridge(UE::Ava::FConstDataView(InMaterialContainer));
	if (!MaterialBridge)
	{
		// Ok to continue, just nothing done for this actor
		return true;
	}

	FGeometryMaskDrawingContext DrawingContext(InCurrentCanvas->GetCanvasId().Level);
	const FIntPoint ViewportSize = InCurrentCanvas->GetResource()->GetMaxViewportSize();
	const FVector2f ViewportPadding = FVector2f::One() - FVector2f(ViewportSize + InCurrentCanvas->GetResource()->GetViewportPadding(DrawingContext)) / ViewportSize;

	FAvaMask2DMaskState MaskedState;

#if WITH_EDITOR
	MaskedState.OutputProcessor = GetDefault<UAvaMaskSettings>()->GetMaterialFunction();
#endif
	MaskedState.MaterialParameters.BlendMode = GetBlendMode();		
	MaskedState.MaterialParameters.CanvasName = InCurrentCanvas->GetCanvasName();
	MaskedState.MaterialParameters.Texture = InCurrentCanvas->GetTexture();
	MaskedState.MaterialParameters.BaseOpacity = BaseOpacity;
	MaskedState.MaterialParameters.Channel = InCurrentCanvas->GetColorChannel();
	MaskedState.MaterialParameters.ChannelAsVector = UE::GeometryMask::MaskChannelEnumToVector[InCurrentCanvas->GetColorChannel()];
	MaskedState.MaterialParameters.bInvert = bInverted;
	MaskedState.MaterialParameters.Padding = ViewportPadding;
	MaskedState.MaterialParameters.bApplyFeathering = bUseFeathering;
	MaskedState.MaterialParameters.OuterFeatherRadius = OuterFeatherRadius;
	MaskedState.MaterialParameters.InnerFeatherRadius = InnerFeatherRadius;

	MaterialBridge->AccessSlots(UE::Ava::FMaterialBridgeWriteSlotContext(InMaterialContainer)
		, [This=this, &MaskedState](const UE::Ava::FMaterialBridgeWriteSlotContext& InContext, UE::Ava::FMaterialBridgeWriteSlot& InSlot)->UE::Ava::EControlFlow
		{
			This->ApplyMaskState(InContext, InSlot, MaskedState);
			return UE::Ava::EControlFlow::Continue;
		}
		, /*Options*/{});

	return true;
}

void UAvaMask2DReadModifier::ApplyMaskState(const UE::Ava::FMaterialBridgeWriteSlotContext& InContext, UE::Ava::FMaterialBridgeWriteSlot& InSlot, const FAvaMask2DMaskState& InMaskState)
{
	// Request the container to support the current blend mode.
	// Do this first as the slot material could change from this request.
	FAvaMaterialBridgeBlendModeFeature BlendModeFeature;
	BlendModeFeature.BlendMode = GetBlendMode();
	InSlot.RequestFeature(BlendModeFeature);

	UMaterialInterface* const SlotMaterial = InSlot.GetMaterial() ? InSlot.GetMaterial() : UAvaMaskSubsystem::StaticGetDefaultMaskMaterial();
	if (!SlotMaterial)
	{
		return;
	}

	// Re-use slot's existing MID
	if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(SlotMaterial))
	{
		// Only store the pre-state if it doesn't exist already.
		FAvaMask2DMaterialState* MaterialPreState = MaterialPreStates.FindByKey(MID);
		if (!MaterialPreState)
		{
			MaterialPreState = &MaterialPreStates.Emplace_GetRef(MID);
		}

		if (UObject* TopmostMaterialContainer = InContext.GetTopmostContext().GetMaterialContainerObject())
		{
			MaterialPreState->TopmostMaterialContainers.Add(TopmostMaterialContainer);
		}
		InMaskState.Apply(MID);
		return;
	}

	// Slot's material is an MIC or a UMaterial. Create an MID out of these
	if (UObject* MaterialContainer = InContext.GetMaterialContainerObject())
	{
		UMaterialInstanceDynamic* NewMID = UMaterialInstanceDynamic::Create(SlotMaterial, MaterialContainer);
		InSlot.SetMaterial(NewMID);

		// no need to store material prestate as it's a new material. The Material Bridge Slot state will restore to the older material.
		InMaskState.Apply(NewMID);
	}
}

bool UAvaMask2DReadModifier::ApplyRead(AActor* InActor, FAvaMask2DActorData& InActorData)
{
	FText FailReason;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return ApplyRead(InActor, InActorData, FailReason);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

bool UAvaMask2DReadModifier::ApplyRead(AActor* InActor, FAvaMask2DActorData& InActorData, FText& OutFailReason)
{
	if (InActor)
	{
		if (UGeometryMaskCanvas* Canvas = GetCurrentCanvas())
		{
			return ApplyRead(InActor, Canvas);
		}
	}
	// Ok to continue, just nothing done for this actor
	return true;
}

void UAvaMask2DReadModifier::OnModifierCDOSetup(FActorModifierCoreMetadata& InMetadata)
{
	Super::OnModifierCDOSetup(InMetadata);

	InMetadata.SetName(TEXT("MaskRead"));
	InMetadata.SetCategory(TEXT("Rendering"));
	InMetadata.DisallowAfter(TEXT("MaskWrite"));
	InMetadata.DisallowBefore(TEXT("MaskWrite"));
#if WITH_EDITOR
	InMetadata.SetDisplayName(LOCTEXT("ModifierDisplayName", "Masked Layer (Output)"));
	InMetadata.SetDescription(LOCTEXT("ModifierDescription", "Reads from a canvas texture and uses it on materials"));
#endif
}

void UAvaMask2DReadModifier::OnModifierEnabled(EActorModifierCoreEnableReason InReason)
{
	Super::OnModifierEnabled(InReason);

#if WITH_EDITOR
	UMaterial::OnMaterialCompilationFinished().AddUObject(this, &UAvaMask2DReadModifier::OnMaterialCompiled);
	FEditorDelegates::EndPIE.AddUObject(this, &UAvaMask2DReadModifier::OnPIEEnded);
#endif
}

void UAvaMask2DReadModifier::OnModifierDisabled(EActorModifierCoreDisableReason InReason)
{
	Super::OnModifierDisabled(InReason);

#if WITH_EDITOR
	UMaterial::OnMaterialCompilationFinished().RemoveAll(this);
	FEditorDelegates::EndPIE.RemoveAll(this);
#endif
}

void UAvaMask2DReadModifier::SavePreState()
{
	Super::SavePreState();

	auto StoreActorState = [&MaterialContainerStateData = MaterialContainerStates](AActor* InActor)
		{
			TInstancedStruct<FAvaMaterialContainerState>* StateData = MaterialContainerStateData.Find(InActor);
			if (StateData)
			{
				// Skip elements that already have pre-state
				return;
			}

			const UE::Ava::FMaterialBridge* const MaterialBridge = UE::Ava::FMaterialBridgeRegistry::Get().GetMaterialBridge(UE::Ava::FConstDataView(InActor));

			// Actors have a built-in bridge so there should always be a valid material bridge found
			if (!ensureMsgf(MaterialBridge, TEXT("Could not find a valid material bridge for actor of type '%s'!"), *GetNameSafe(InActor->GetClass())))
			{
				return;
			}

			StateData = &MaterialContainerStateData.Add(InActor);
			MaterialBridge->StoreState(UE::Ava::FMaterialBridgeStoreStateContext(InActor), StateData, /*Options*/{});
		};

	ForEachActor<AActor>(
		[this, &StoreActorState](AActor* InActor)
		{
			const UActorModifierCoreBase* MaskModifier = UE::ActorModifierCore::Utilities::FindFirstActorModifierByClass(InActor, UAvaMask2DBaseModifier::StaticClass());

			// If first modifier in the hierarchy is not this modifier, then skip actor
			if (MaskModifier == this)
			{
				StoreActorState(InActor);
			}
			return true;
		}
		, EActorModifierCoreLookup::SelfAndAllChildren);
}

void UAvaMask2DReadModifier::RestorePreState()
{
	Super::RestorePreState();

	// Restore material container state
	TMap<TObjectPtr<UObject>, TInstancedStruct<FAvaMaterialContainerState>> OldContainerStateData = MoveTemp(MaterialContainerStates);
	MaterialContainerStates.Reset();

	for (TPair<TObjectPtr<UObject>, TInstancedStruct<FAvaMaterialContainerState>>& Pair : OldContainerStateData)
	{
		const UE::Ava::FMaterialBridge* const MaterialBridge = UE::Ava::FMaterialBridgeRegistry::Get().GetMaterialBridge(UE::Ava::FConstDataView(Pair.Key));

		// Actors have a built-in bridge so there should always be a valid material bridge found
		if (ensureMsgf(MaterialBridge, TEXT("Could not find a valid material bridge for actor of type '%s'!"), *GetNameSafe(Pair.Key->GetClass())))
		{
			MaterialBridge->ApplyState(UE::Ava::FMaterialBridgeApplyStateContext(Pair.Key), Pair.Value, /*Options*/{});
		}
	}

	// Restore material state
	for (const FAvaMask2DMaterialState& PreState : MaterialPreStates)
	{
		PreState.Apply();
	}
	MaterialPreStates.Reset();
}

void UAvaMask2DReadModifier::OnBaseOpacityChanged()
{
	MarkModifierDirty();
}

void UAvaMask2DReadModifier::SetupMaskComponent(UActorComponent* InComponent)
{
}

void UAvaMask2DReadModifier::SetupMaskReadComponent(IGeometryMaskReadInterface* InMaskReader)
{
}

#undef LOCTEXT_NAMESPACE

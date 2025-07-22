// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerBase.h"

#include "CompositeActor.h"
#include "CompositeRenderTargetPool.h"

UCompositeLayerBase::UCompositeLayerBase(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UCompositeLayerBase::~UCompositeLayerBase() = default;


#if WITH_EDITOR
bool UCompositeLayerBase::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);

	if (bIsEditable && InProperty)
	{
		const FName PropertyName = InProperty->GetFName();

		// Always return true for enabled toggle
		if (PropertyName != GET_MEMBER_NAME_CHECKED(ThisClass, bIsEnabled))
		{
			bIsEditable = bIsEnabled;
		}
		
		if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Operation))
		{
			bIsEditable = bIsEnabled && !bIsSolo;
		}
	}

	return bIsEditable;
}

void UCompositeLayerBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ThisClass, bIsSolo))
	{
		if (ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>())
		{
			for (TObjectPtr<UCompositeLayerBase>& CompositeLayer : CompositeActor->CompositeLayers)
			{
				if (CompositeLayer != this)
				{
					CompositeLayer->bIsSolo = false;
				}
			}
		}
	}
}
#endif //WITH_EDITOR

const FIntPoint UCompositeLayerBase::GetRenderResolution() const
{
	const ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	
	if (IsValid(CompositeActor))
	{
		return CompositeActor->RenderResolution;
	}

	return FCompositeRenderTargetPool::DefaultSize;
}

ECompositeCoreMergeOp UCompositeLayerBase::GetMergeOperation(const FTraversalContext& InContext) const
{
	return InContext.bIsSolo ? ECompositeCoreMergeOp::None : Operation;
}

UE::CompositeCore::FPassInputDecl UCompositeLayerBase::GetDefaultSecondInput(const FTraversalContext& InContext) const
{
	using namespace UE::CompositeCore;

	UE::CompositeCore::FPassInputDecl InputDecl;

	if (InContext.bIsFirstPass)
	{
		// Force an empty previous texture on the first pass
		FPassExternalResourceDesc Desc1;
		Desc1.Id = BUILT_IN_EMPTY_ID;
		InputDecl.Set<FPassExternalResourceDesc>(Desc1);
	}
	else
	{
		InputDecl.Set<FPassInternalResourceDesc>({});
	}

	return InputDecl;
}


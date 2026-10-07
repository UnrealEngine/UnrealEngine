// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AnimNodes/UAFAnimNodeDescAsset.h"

#include "CoreGlobals.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFAnimNodeDescAsset)

UUAFAnimNodeDescAsset* UUAFAnimNodeDescAsset::Create(TSharedPtr<const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>> InNodeDesc)
{
	check(IsInGameThread());

	UUAFAnimNodeDescAsset* Asset = NewObject<UUAFAnimNodeDescAsset>(GetTransientPackage());
	Asset->NodeDesc = MoveTemp(InNodeDesc);
	return Asset;
}

void UUAFAnimNodeDescAsset::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UUAFAnimNodeDescAsset* This = CastChecked<UUAFAnimNodeDescAsset>(InThis);
	if (This->NodeDesc.IsValid())
	{
		const_cast<TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>&>(*This->NodeDesc).AddReferencedObjects(Collector);
	}
}

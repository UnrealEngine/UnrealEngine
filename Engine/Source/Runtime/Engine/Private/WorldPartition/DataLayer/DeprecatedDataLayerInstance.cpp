// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldPartition/DataLayer/DeprecatedDataLayerInstance.h"
#include "Misc/StringFormatArg.h"
#include "WorldPartition/DataLayer/DataLayerUtils.h"
#include "WorldPartition/DataLayer/WorldDataLayers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeprecatedDataLayerInstance)

UDeprecatedDataLayerInstance::UDeprecatedDataLayerInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer),
	DataLayerType(EDataLayerType::Editor)
{

}

PRAGMA_DISABLE_DEPRECATION_WARNINGS

#if WITH_EDITOR

FName UDeprecatedDataLayerInstance::MakeName()
{
	return FName(FString::Format(TEXT("DataLayer_{0}"), { FGuid::NewGuid().ToString() }));
}

void UDeprecatedDataLayerInstance::OnCreated()
{
	Modify(/*bAlwaysMarkDirty*/false);

	FDataLayerUtils::SetDataLayerShortName(this, TEXT("DataLayer"));

	DeprecatedDataLayerFName = TEXT("");

	DebugColor = FColor::MakeRandomSeededColor(GetTypeHash(GetDataLayerFName().ToString()));
}

void UDeprecatedDataLayerInstance::PostLoad()
{
	if (DebugColor == FColor::Black)
	{
		DebugColor = FColor::MakeRandomSeededColor(GetTypeHash(GetDataLayerFName().ToString()));
	}

	Super::PostLoad();
}

FActorDataLayer UDeprecatedDataLayerInstance::GetActorDataLayer() const
{
	return FActorDataLayer(GetDataLayerFName());
}

bool UDeprecatedDataLayerInstance::PerformAddActor(AActor* InActor) const
{
	return InActor->AddDataLayer(GetActorDataLayer());
}

bool UDeprecatedDataLayerInstance::PerformRemoveActor(AActor* InActor) const
{
	return InActor->RemoveDataLayer(GetActorDataLayer());
}

bool UDeprecatedDataLayerInstance::RelabelDataLayer(FName InDataLayerLabel)
{
	return FDataLayerUtils::SetDataLayerShortName(this, InDataLayerLabel.ToString());
}

#endif // WITH_EDITOR

PRAGMA_ENABLE_DEPRECATION_WARNINGS

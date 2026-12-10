// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldPartition/DataLayer/DataLayerAsset.h"

#include "Math/Color.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "GameFramework/Actor.h"
#include "Engine/Level.h"
#if WITH_EDITOR
#include "Cooker/CookEvents.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataLayerAsset)

UDataLayerAsset::UDataLayerAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, DataLayerType(EDataLayerType::Editor)
	, bSupportsActorFilters(false)
	, DebugColor(FColor::Black)
{}

bool UDataLayerAsset::IsPrivate() const
{
	return !!GetTypedOuter<UDataLayerInstance>();
}

bool UDataLayerAsset::IsEditorOnly() const
{
	// Only runtime data layers are needed in cooked builds (private data layers are always Editor type).
	// If this is not done, they may still end up in AssetRegistry (non-deterministically, based on when GC runs).
	if (!IsRuntime())
	{
		return true;
	}

	return Super::IsEditorOnly();
}

#if WITH_EDITOR
void UDataLayerAsset::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	using namespace UE::Cook;
	// IsEditorOnly reads DataLayerType and the outer.
	if (CookEvent == ECookEvent::NeedsCook && !CookContext.GetTargetObject()
		&& CookContext.GetNeedsCookInGame() == ENeedsCook::Unspecified)
	{
		CookContext.SetNeedsCookInGame(ENeedsCook::NeedsInstanceData);
	}
	Super::OnCookEvent(CookEvent, CookContext);
}

bool UDataLayerAsset::CanBeReferencedByActor(const TSoftObjectPtr<UDataLayerAsset>& InDataLayerAsset, AActor* InActor)
{
	if (UDataLayerAsset* DataLayerAsset = InDataLayerAsset.Get())
	{
		return DataLayerAsset->CanBeReferencedByActor(InActor);
	}

	// Only accept references to unloaded UDataLayerAsset if the path is indeed an Asset Path (no sub path string)
	return InDataLayerAsset.ToSoftObjectPath().IsAsset();
}

bool UDataLayerAsset::CanBeReferencedByActor(AActor* InActor) const
{
	return !IsPrivate() || GetTypedOuter<ULevel>() == InActor->GetLevel();
}

void UDataLayerAsset::PostLoad()
{
	if (DebugColor == FColor::Black)
	{
		DebugColor = FColor::MakeRandomSeededColor(GetTypeHash(GetName()));
	}

	Super::PostLoad();
}

bool UDataLayerAsset::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (InProperty)
	{
		if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UDataLayerAsset, DataLayerType))
		{
			return CanEditDataLayerType();
		}
		else if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UDataLayerAsset, LoadFilter))
		{
			// Only runtime data layer assets can be set to client only
			return IsRuntime();
		}
	}

	return true;
}

FText UDataLayerAsset::GetDisplayNameText() const
{
	if (IsPrivate())
	{
		if (const UDataLayerInstance* DataLayerInstance = GetTypedOuter<UDataLayerInstance>())
		{
			return FText::FromString(DataLayerInstance->GetDataLayerShortName());
		}
	}
	return Super::GetDisplayNameText();
}

void UDataLayerAsset::OnCreated()
{
	SetDebugColor(FColor::MakeRandomSeededColor(GetTypeHash(GetFullName())));
	if (!IsPrivate())
	{
		SetType(EDataLayerType::Runtime);
	}
}

bool UDataLayerAsset::CanEditDataLayerType() const
{
    // UDataLayerAsset outered to a UDataLayerInstance do not support Runtime type
	return !IsPrivate();
}

void UDataLayerAsset::SetType(EDataLayerType InDataLayerType)
{
	check(DataLayerType == EDataLayerType::Editor || !IsPrivate());
	if (CanEditDataLayerType())
	{
		DataLayerType = InDataLayerType;
	}
}
void UDataLayerAsset::SetLoadFilter(EDataLayerLoadFilter InLoadFilter)
{
	check(DataLayerType == EDataLayerType::Runtime || !IsPrivate());
	if (CanEditDataLayerType())
	{
		LoadFilter = InLoadFilter;
	}
}

#endif

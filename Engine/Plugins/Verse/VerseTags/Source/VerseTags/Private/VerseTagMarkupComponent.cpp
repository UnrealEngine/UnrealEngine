// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagMarkupComponent.h"
#include "TaggedObjectQueryWorldSubsystemBase.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagMarkupComponent)

UVerseTagMarkupComponent::UVerseTagMarkupComponent()
{
	bWantsInitializeComponent = true;
	SetIsReplicatedByDefault(false);

	PrimaryComponentTick.bCanEverTick = false;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UVerseTagMarkupComponent::InitializeComponent()
{
	Super::InitializeComponent();
	
	if (IsValid(this) && !IsUnreachable() && !HasAnyFlags(RF_ClassDefaultObject))
	{
		Register();
	}
}

void UVerseTagMarkupComponent::UninitializeComponent()
{
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		Unregister();
	}

	Super::UninitializeComponent();
}

void UVerseTagMarkupComponent::GetTagTypeInfos(FVerseTagTypeInfoContainer& TagTypeInfos) const
{
	TagTypeInfos.AppendTags(InternalTags);
}

bool UVerseTagMarkupComponent::HasMatchingTag(FVerseTagTypeInfo TagTypeInfos) const
{
	return InternalTags.Has(TagTypeInfos);
}

bool UVerseTagMarkupComponent::HasAllMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const
{
	return InternalTags.HasAll(TagTypeInfos);
}

bool UVerseTagMarkupComponent::HasAnyMatchingTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const
{
	return InternalTags.HasAny(TagTypeInfos);
}

void UVerseTagMarkupComponent::Register()
{
	UWorld* World = GetWorld();
	if (UTaggedObjectQueryWorldSubsystemBase* TagQuerySubsystem = UTaggedObjectQueryWorldSubsystemBase::GetFromWorld(World))
	{
		TagQuerySubsystem->RegisterObjectWithTags(this);
	}
}

void UVerseTagMarkupComponent::Unregister()
{
	UWorld* World = GetWorld();
	if (UTaggedObjectQueryWorldSubsystemBase* TagQuerySubsystem = UTaggedObjectQueryWorldSubsystemBase::GetFromWorld(World))
	{
		TagQuerySubsystem->UnregisterObjectWithTags(this);
	}
}

#if WITH_EDITOR
bool UVerseTagMarkupComponent::IsInPIEorSIE()
{
	return GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor);
}

void UVerseTagMarkupComponent::PreEditChange(FProperty* PropertyThatWillChange)
{
	Super::PreEditChange(PropertyThatWillChange);

	if (IsInPIEorSIE())
	{
		Unregister();
	}
}

void UVerseTagMarkupComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (IsInPIEorSIE())
	{
		Register();
	}
}
#endif //WITH_EDITOR
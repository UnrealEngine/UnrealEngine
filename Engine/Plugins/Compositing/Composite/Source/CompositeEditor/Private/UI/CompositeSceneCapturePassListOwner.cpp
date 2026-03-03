// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeSceneCapturePassListOwner.h"

#include "PropertyEditorUtils.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "UObject/Package.h"

bool FCompositeSceneCapturePassListOwner::IsObjectValid()
{
	return SceneCapture.IsValid();
}

TStrongObjectPtr<UObject> FCompositeSceneCapturePassListOwner::GetObject()
{
	return SceneCapture.Pin();
}

bool FCompositeSceneCapturePassListOwner::IsPassListPropertyName(const FName& InPropertyName)
{
	return InPropertyName == GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, LayerPasses);
}

bool FCompositeSceneCapturePassListOwner::IsValidPassIndex(int32 InGroupIndex, int32 InPassIndex)
{
	if (InGroupIndex != INDEX_NONE)
	{
		return false;
	}
	
	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return false;
	}

	return PinnedSceneCapture->LayerPasses.IsValidIndex(InPassIndex);
}

UCompositePassBase* FCompositeSceneCapturePassListOwner::GetPass(int32 InGroupIndex, int32 InPassIndex)
{
	if (InGroupIndex != INDEX_NONE)
	{
		return nullptr;
	}
	
	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return nullptr;
	}

	if (!PinnedSceneCapture->LayerPasses.IsValidIndex(InPassIndex))
	{
		return nullptr;
	}

	return PinnedSceneCapture->LayerPasses[InPassIndex];
}

TArray<TObjectPtr<UCompositePassBase>>& FCompositeSceneCapturePassListOwner::GetPassesForGroup(int32 InGroupIndex)
{
	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	check(PinnedSceneCapture.IsValid());

	return PinnedSceneCapture->LayerPasses;
}

bool FCompositeSceneCapturePassListOwner::CanAddPass(const UClass* InPassClass, int32 InGroupIndex, int32 InPassIndex) const
{
	if (InGroupIndex != INDEX_NONE)
	{
		return false;
	}

	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return false;
	}

	FProperty* PassListProperty = FindFProperty<FProperty>(UCompositeLayerSceneCapture::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, LayerPasses));

	TArray<const UClass*> AllowedClassFilters;
	TArray<const UClass*> DisallowedClassFilters;
	PropertyEditorUtils::GetAllowedAndDisallowedClasses({ PinnedSceneCapture.Get() }, *PassListProperty, AllowedClassFilters, DisallowedClassFilters, false);

	bool bIsAllowed = AllowedClassFilters.IsEmpty() || AllowedClassFilters.Contains(InPassClass);
	bool bIsDisallowed = DisallowedClassFilters.Contains(InPassClass);
	
	return bIsAllowed && !bIsDisallowed;
}

int32 FCompositeSceneCapturePassListOwner::AddPass(const UClass* InPassClass, int32 InGroupIndex, int32 InPassIndex)
{
	if (InGroupIndex != INDEX_NONE)
	{
		return INDEX_NONE;
	}

	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return INDEX_NONE;
	}
	
	PinnedSceneCapture->Modify();

	UCompositePassBase* NewPass = NewObject<UCompositePassBase>(PinnedSceneCapture.Get(), InPassClass, NAME_None, RF_Transactional);

	FProperty* PassListProperty = FindFProperty<FProperty>(UCompositeLayerSceneCapture::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, LayerPasses));
	PinnedSceneCapture->PreEditChange(PassListProperty);
	
	int32 NewPassIndex = SceneCapture->LayerPasses.Insert(NewPass, InPassIndex);

	FPropertyChangedEvent PropertyChangedEvent(PassListProperty, EPropertyChangeType::ArrayAdd);
	PinnedSceneCapture->PostEditChangeProperty(PropertyChangedEvent);

	return NewPassIndex;
}

TArray<int32> FCompositeSceneCapturePassListOwner::CopyPasses(const TArray<UCompositePassBase*>& InPassesToCopy, int32 InGroupIndex, int32 InPassIndex)
{
	TArray<int32> OutNewPassIndices;
	if (InGroupIndex != INDEX_NONE)
	{
		return OutNewPassIndices;
	}

	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return OutNewPassIndices;
	}
	
	FProperty* PassListProperty = FindFProperty<FProperty>(UCompositeLayerSceneCapture::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, LayerPasses));
	PinnedSceneCapture->PreEditChange(PassListProperty);

	int32 IndexToCopyTo = InPassIndex;
	for (UCompositePassBase* PassToPaste : InPassesToCopy)
	{
		UCompositePassBase* NewPass = DuplicateObject(PassToPaste, PinnedSceneCapture.Get());
			
		const int32 NewPassIndex = PinnedSceneCapture->LayerPasses.Insert(NewPass, IndexToCopyTo);
		OutNewPassIndices.Add(NewPassIndex);
		++IndexToCopyTo;
	}

	FPropertyChangedEvent PropertyChangedEvent(PassListProperty, EPropertyChangeType::ArrayAdd);
	PinnedSceneCapture->PostEditChangeProperty(PropertyChangedEvent);

	return OutNewPassIndices;
}

void FCompositeSceneCapturePassListOwner::MovePass(int32 InSourceGroupIndex, int32 InSourcePassIndex, int32 InDestGroupIndex, int32 InDestPassIndex)
{
	if (InSourceGroupIndex != INDEX_NONE || InDestGroupIndex != INDEX_NONE)
	{
		return;
	}

	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return;
	}

	PinnedSceneCapture->Modify();

	FProperty* PassListProperty = FindFProperty<FProperty>(UCompositeLayerSceneCapture::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, LayerPasses));
	UCompositePassBase* Pass = PinnedSceneCapture->LayerPasses[InSourcePassIndex];
	
	PinnedSceneCapture->PreEditChange(PassListProperty);
	PinnedSceneCapture->LayerPasses.RemoveAt(InSourcePassIndex);
	PinnedSceneCapture->LayerPasses.Insert(Pass, InDestPassIndex);

	FPropertyChangedEvent MoveChangedEvent(PassListProperty, EPropertyChangeType::ArrayMove);
	PinnedSceneCapture->PostEditChangeProperty(MoveChangedEvent);
}

void FCompositeSceneCapturePassListOwner::RemovePasses(int32 InGroupIndex, const TArray<int32>& InPassIndices)
{
	if (InGroupIndex != INDEX_NONE)
	{
		return;
	}

	TStrongObjectPtr<UCompositeLayerSceneCapture> PinnedSceneCapture = SceneCapture.Pin();
	if (!PinnedSceneCapture.IsValid())
	{
		return;
	}

	// Delete the passes in reverse order so that indices don't get messed up as we delete
	TArray<int32> SortedPassIndices = InPassIndices;
	SortedPassIndices.Sort();

	FProperty* PassListProperty = FindFProperty<FProperty>(UCompositeLayerSceneCapture::StaticClass(), GET_MEMBER_NAME_CHECKED(UCompositeLayerSceneCapture, LayerPasses));
	PinnedSceneCapture->PreEditChange(PassListProperty);

	for (int32 Index = SortedPassIndices.Num() - 1; Index >= 0; --Index)
	{
		const int32 PassIndex = SortedPassIndices[Index];

		// Here we replicate details panels instanced property array removal code.
		// The removed instanced pass objects must be moved to the transient package.
		TObjectPtr<UCompositePassBase>& PassToRemove = PinnedSceneCapture->LayerPasses[PassIndex];
		if (IsValid(PassToRemove))
		{
			PassToRemove->Modify();
			PassToRemove->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors);
		}

		PinnedSceneCapture->LayerPasses.RemoveAt(PassIndex, EAllowShrinking::No);
	}

	PinnedSceneCapture->LayerPasses.Shrink();
			
	FPropertyChangedEvent PropertyChangedEvent(PassListProperty, EPropertyChangeType::ArrayAdd);
	PinnedSceneCapture->PostEditChangeProperty(PropertyChangedEvent);
}

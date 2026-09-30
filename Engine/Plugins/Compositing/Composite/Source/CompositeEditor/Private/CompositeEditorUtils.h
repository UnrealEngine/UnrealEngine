// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UnrealType.h"

class ACompositeActor;
class UCompositeLayerBase;
class UCompositePassBase;

namespace UE::CompositeEditor::Private
{
	/** Choose a copied display name that does not collide with existing siblings. */
	template<typename T>
	FString MakeUniqueCopiedDisplayName(const FString& SourceName, TArrayView<TObjectPtr<T>> Siblings, const UObject* Exclude)
	{
		FString Candidate = SourceName;
		for (int32 Suffix = 2; ; ++Suffix)
		{
			const bool bTaken = Siblings.ContainsByPredicate([&](const TObjectPtr<T>& Sibling)
			{
				return IsValid(Sibling) && Sibling != Exclude && Sibling->GetDisplayName() == Candidate;
			});
			if (!bTaken)
			{
				return Candidate;
			}
			Candidate = FString::Printf(TEXT("%s %d"), *SourceName, Suffix);
		}
	}

	/** Notify the editor that the actor's layer list changed. */
	void NotifyCompositeLayersChanged(
		ACompositeActor& CompositeActor, FProperty* CompositeLayersProperty, EPropertyChangeType::Type ChangeType);

	/**
	 * Copy passes into the destination list with unique names and editor notifications. An index of -1 appends them.
	 * The caller owns the transaction and supplies valid passes and the destination group.
	 */
	TArray<int32> CopyPasses(
		UCompositeLayerBase& DestinationLayer, FProperty* PassListProperty,
		TArray<TObjectPtr<UCompositePassBase>>& DestinationPasses, const TArray<UCompositePassBase*>& SourcePasses, int32 Index);
}

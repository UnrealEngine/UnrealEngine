// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyBindingBindingCollection.h"

#if WITH_EDITOR
#include "PropertyBindingBinding.h"
#include "PropertyBindingBindingCollectionOwner.h"
#include "PropertyBindingDataView.h"
#include "PropertyBindingPath.h"

void FPropertyBindingBindingCollection::AddBinding(const FPropertyBindingPath& InSourcePath, const FPropertyBindingPath& InTargetPath)
{
	RemoveBindings(InTargetPath, ESearchMode::Exact);

	FPropertyBindingBinding* AddedBinding = AddBindingInternal(InSourcePath, InTargetPath);

	// If we have bindings owner, update property path segments to capture property IDs, etc.
	const IPropertyBindingBindingCollectionOwner* PropertyBindingsOwner = BindingsOwner.GetInterface();
	if (PropertyBindingsOwner != nullptr && AddedBinding != nullptr)
	{
		FPropertyBindingBinding& Binding = *AddedBinding;
		FPropertyBindingDataView SourceDataView;
		if (PropertyBindingsOwner->GetBindingDataViewByID(Binding.GetSourcePath().GetStructID(), SourceDataView))
		{
			Binding.GetMutableSourcePath().UpdateSegmentsFromValue(SourceDataView);
		}
		FPropertyBindingDataView TargetDataView;
		if (PropertyBindingsOwner->GetBindingDataViewByID(Binding.GetTargetPath().GetStructID(), TargetDataView))
		{
			Binding.GetMutableTargetPath().UpdateSegmentsFromValue(TargetDataView);
		}
	}
}

void FPropertyBindingBindingCollection::AddBinding(const FPropertyBindingBinding& InBinding)
{
	RemoveBindings(InBinding.GetTargetPath(), ESearchMode::Exact);

	AddBindingInternal(InBinding);
}

void FPropertyBindingBindingCollection::RemoveBindings(const FPropertyBindingPath& InTargetPath, ESearchMode InSearchMode)
{
	if (InSearchMode == ESearchMode::Exact)
	{
		RemoveBindingsInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
			{
				return Binding.GetTargetPath() == InTargetPath;
			});
	}
	else
	{
		RemoveBindingsInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
			{
				return Binding.GetTargetPath().Includes(InTargetPath);
			});
	}
}

void FPropertyBindingBindingCollection::CopyBindings(const FGuid InFromStructID, const FGuid InToStructID)
{
	// Copy all bindings that target "InFromStructID" and retarget them to "InToStructID".
	const int32 NumBindingsToVisit = GetNumBindings();
	int32 NumVisited = 0;
	VisitBindings([&NumVisited, NumBindingsToVisit, InFromStructID, InToStructID, this](const FPropertyBindingBinding& Binding)
	{
		NumVisited++;
		if (Binding.GetTargetPath().GetStructID() == InFromStructID)
		{
			AddBindingInternal(Binding.GetSourcePath(), FPropertyBindingPath(InToStructID, Binding.GetTargetPath().GetSegments()));
		}
		return NumVisited == NumBindingsToVisit ? EVisitResult::Break : EVisitResult::Continue;
	});
}

bool FPropertyBindingBindingCollection::HasBinding(const FPropertyBindingPath& InTargetPath, ESearchMode RemoveMode) const
{
	if (RemoveMode == ESearchMode::Exact)
	{
		return HasBindingInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
			{
				return Binding.GetTargetPath() == InTargetPath;
			});
	}
	else
	{
		return HasBindingInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
			{
				return Binding.GetTargetPath().Includes(InTargetPath);
			});
	}
}

const FPropertyBindingBinding* FPropertyBindingBindingCollection::FindBinding(const FPropertyBindingPath& InTargetPath, ESearchMode RemoveMode) const
{
	if (RemoveMode == ESearchMode::Exact)
	{
		return FindBindingInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
			{
				return Binding.GetTargetPath() == InTargetPath;
			});
	}
	else
	{
		return FindBindingInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
			{
				return Binding.GetTargetPath().Includes(InTargetPath);
			});
	}
}

const FPropertyBindingPath* FPropertyBindingBindingCollection::GetBindingSource(const FPropertyBindingPath& InTargetPath) const
{
	const FPropertyBindingBinding* Binding = FindBindingInternal([&InTargetPath](const FPropertyBindingBinding& Binding)
		{
			return Binding.GetTargetPath() == InTargetPath;
		});
	return Binding ? &Binding->GetSourcePath() : nullptr;
}

void FPropertyBindingBindingCollection::GetBindingsFor(const FGuid InStructID, TArray<const FPropertyBindingBinding*>& OutBindings) const
{
	ForEachBinding([&OutBindings, &InStructID](const FPropertyBindingBinding& Binding)
	{
		if (Binding.GetSourcePath().GetStructID().IsValid() && Binding.GetTargetPath().GetStructID() == InStructID)
		{
			OutBindings.Add(&Binding);
		}
	});
}

void FPropertyBindingBindingCollection::RemoveInvalidBindings(const TMap<FGuid, const FPropertyBindingDataView>& InValidStructs)
{
	RemoveBindingsInternal([InValidStructs](const FPropertyBindingBinding& Binding)
		{
			// Remove binding if it's target struct has been removed
			if (!InValidStructs.Contains(Binding.GetTargetPath().GetStructID()))
			{
				// Remove
				return true;
			}

			// Target path should always have at least one segment (copy bind directly on a target struct/object). 
			if (Binding.GetTargetPath().IsPathEmpty())
			{
				return true;
			}

			// Remove binding if path containing instanced indirections (e.g. instance struct or object) cannot be resolved.
			// TODO: Try to use core redirect to find new name.
			{
				const FPropertyBindingDataView* SourceValue = InValidStructs.Find(Binding.GetSourcePath().GetStructID());
				if (SourceValue && SourceValue->IsValid())
				{
					FString Error;
					TArray<FPropertyBindingPathIndirection> Indirections;
					if (!Binding.GetSourcePath().ResolveIndirectionsWithValue(*SourceValue, Indirections, &Error))
					{
						UE_LOG(LogPropertyBindingUtils, Verbose, TEXT("Removing binding to %s because binding source path cannot be resolved: %s"),
							*Binding.GetSourcePath().ToString(), *Error); // Error contains the target path.

						// Remove
						return true;
					}
				}
			}
			
			{
				const FPropertyBindingDataView TargetValue = InValidStructs.FindChecked(Binding.GetTargetPath().GetStructID());
				FString Error;
				TArray<FPropertyBindingPathIndirection> Indirections;
				if (!Binding.GetTargetPath().ResolveIndirectionsWithValue(TargetValue, Indirections, &Error))
				{
					UE_LOG(LogPropertyBindingUtils, Verbose, TEXT("Removing binding to %s because binding target path cannot be resolved: %s"),
						*Binding.GetSourcePath().ToString(), *Error); // Error contains the target path.

					// Remove
					return true;
				}
			}

			return false;
		});
}

bool FPropertyBindingBindingCollection::ContainsAnyStruct(const TSet<const UStruct*>& InStructs) const
{
	auto PathContainsStruct = [&InStructs](const FPropertyBindingPath& PropertyPath)
	{
		for (const FPropertyBindingPathSegment& Segment : PropertyPath.GetSegments())
		{
			if (InStructs.Contains(Segment.GetInstanceStruct()))
			{
				return true;
			}
		}
		return false;
	};

	bool bFound = false;
	ForEachBinding([&PathContainsStruct, &bFound](const FPropertyBindingBinding& PropertyPathBinding)
	{
		if (PathContainsStruct(PropertyPathBinding.GetSourcePath()))
		{
			bFound = true;
			return EVisitResult::Break;
		}

		if (PathContainsStruct(PropertyPathBinding.GetTargetPath()))
		{
			bFound = true;
			return EVisitResult::Break;
		}

		return EVisitResult::Continue;
	});
	
	return false;
}

#endif //WITH_EDITOR

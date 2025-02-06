// Copyright Epic Games, Inc. All Rights Reserved.

#include "SpatialReadinessHandle.h"
#include "SpatialReadinessAPIDelegates.h"

FSpatialReadinessHandle::FSpatialReadinessHandle(
	TWeakPtr<FSpatialReadinessAPIDelegates> InDelegates,
	const FBox& InBounds,
	const FString& InDescription)
	: Delegates(InDelegates)
	, Index(INDEX_NONE)
	, Bounds(InBounds)
#if WITH_SPATIALREADINESS_HANDLE_DESCRIPTIONS
	, Description(InDescription)
#endif
{ }

FSpatialReadinessHandle::FSpatialReadinessHandle(FSpatialReadinessHandle&& Other)
	: Delegates(Other.Delegates)
	, Index(Other.Index)
	, Bounds(Other.Bounds)
#if WITH_SPATIALREADINESS_HANDLE_DESCRIPTIONS
	, Description(Other.Description)
#endif
{
	Other.Delegates.Reset();
	Other.Index = INDEX_NONE;
	Other.Bounds = FBox();
#if WITH_SPATIALREADINESS_HANDLE_DESCRIPTIONS
	Other.Description = TEXT("");
#endif
}

FSpatialReadinessHandle::~FSpatialReadinessHandle()
{
	// When a handle is destroyed, we mark the corresponding volume as
	// "ready" (in case it wasn't already). This ensures that we do not
	// end up losing track of unready volumes and leaving them hanging
	// around in an acceleration structure.
	//
	// This is the only case where we actually do an IsValid check
	// without _ensuring_ validity. If the api which created this
	// handle has already been deleted, then MarkReady is not going to
	// do anything anyway...
	//
	// I'm a bit conflicted on adding this check because if we ever
	// come in here when IsValid == false, that means a handle was held
	// onto for too long.
	if (IsValid())
	{
		MarkReady();
	}
}

bool FSpatialReadinessHandle::IsValid() const
{
	return Delegates.IsValid();
}

bool FSpatialReadinessHandle::EnsureIsValid() const
{
	return ensureMsgf(IsValid(), TEXT("Readiness volume handle with invalid delegates pointer is being accessed"));
}

bool FSpatialReadinessHandle::IsReady() const
{
	EnsureIsValid();

	// If we have no index, that means there's no underlying unready volume,
	// so we're "ready"
	return Index == INDEX_NONE;
}

void FSpatialReadinessHandle::MarkReady()
{
	if (IsReady())
	{
		return;
	}

	TSharedPtr<FSpatialReadinessAPIDelegates> SharedDelegates = Delegates.Pin();
	if (ensureMsgf(SharedDelegates, TEXT("Tried to mark ready a readiness volume handle with an invalid delegates container")))
	{
		// Remove the unready volume corresponding with our current index
		SharedDelegates->RemoveUnreadyVolumeDelegate.ExecuteIfBound(Index);
	}

	// Stop tracking this index
	Index = INDEX_NONE;
}

void FSpatialReadinessHandle::MarkUnready()
{
	if (!IsReady())
	{
		return;
	}

	TSharedPtr<FSpatialReadinessAPIDelegates> SharedDelegates = Delegates.Pin();
	if (ensureMsgf(SharedDelegates, TEXT("Tried to mark unready a readiness volume handle with an invalid delegates container")))
	{
		// If we've got an index, that means we're already associated with an
		// existing unready volume, which must be destroyed.
		if (Index != INDEX_NONE)
		{
			// If we already had an unread volume, remove it so we can make
			// a new one without leaving the old one dangling
			SharedDelegates->RemoveUnreadyVolumeDelegate.ExecuteIfBound(Index);
		}

		// Update our index to a new unready volume
		if (SharedDelegates->AddUnreadyVolumeDelegate.IsBound())
		{
			Index = SharedDelegates->AddUnreadyVolumeDelegate.Execute(Bounds, GetDescription());
		}
	}
}

void FSpatialReadinessHandle::MarkUnready(FBox& NewBounds)
{
	// Store new bounds
	Bounds = NewBounds;

	// Create a new unready volume with new bounds
	MarkUnready();
}

const FString& FSpatialReadinessHandle::GetDescription() const
{
#if WITH_SPATIALREADINESS_HANDLE_DESCRIPTIONS
	return Description;
#else
	static const FString EmptyString;
	return EmptyString;
#endif
}

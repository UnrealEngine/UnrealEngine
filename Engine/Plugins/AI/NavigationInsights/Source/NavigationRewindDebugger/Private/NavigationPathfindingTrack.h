// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationPathfindingViewModel.h"
#include "Math/Range.h"
#include "RewindDebuggerTrack.h"

class FNavigationEventReadModel;

struct FNavigationPathfindingTimelineBar
{
	FNavigationPathfindingQueryKey Query;
	double Begin = 0.;
	double End = 0.;
	uint8 RawResult = 0;
	bool bPartial = false;
	bool bNoSolve = false;
};

/** Navmesh child tracks use recorder owner IDs independently of object-track discovery. */
class FNavigationPathfindingTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FNavigationPathfindingTrack(TSharedRef<FNavigationEventReadModel> InModel,
		RewindDebugger::FObjectId InObjectId, TOptional<uint64> InOwner = {}, bool bInShowMeshName = false);
	static void BuildBars(FNavigationEventReadModel& Model, uint64 MeshId, uint64 OwnerId,
		double Begin, double End, TArray<FNavigationPathfindingTimelineBar>& OutBars);
	static void HitBars(const TArray<FNavigationPathfindingTimelineBar>& Bars,
		double Begin, double End, double Width, double X, TArray<FNavigationPathfindingQueryKey>& OutKeys);

private:
	friend class FNavigationPathfindingVisibleRangeTest;
	friend class FNavigationPathfindingTrackTest;
	friend class FNavigationPathfindingOwnerTrackTest;
	friend class FNavigationStopPreservesOwnersTest;
	bool UpdateOwners(const TRange<double>& Range);
	virtual FName GetNameInternal() const override;
	virtual FText GetDisplayNameInternal() const override;
	virtual bool UpdateInternal() override;
	virtual uint64 GetObjectIdInternal() const override;
	virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> GetChildrenInternal(
		TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const override;
	TSharedRef<FNavigationEventReadModel> Model;
	RewindDebugger::FObjectId ObjectId;
	TOptional<uint64> OwnerId;
	uint64 Generation = 0;
	bool bShowMeshName = false;
	uint64 CachedOwnerRevision = MAX_uint64;
	TRange<double> CachedOwnerRange;
	TArray<uint64> OwnerIds;
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Children;
};

/** Exact recorded object and alias identities expose their associated navmesh groups. */
class FNavigationPathfindingOwnerTrack : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FNavigationPathfindingOwnerTrack(TSharedRef<FNavigationEventReadModel> InModel, RewindDebugger::FObjectId InObjectId);
	virtual ~FNavigationPathfindingOwnerTrack() override;
	static bool HasQueriesForObject(const FNavigationEventReadModel& Model, uint64 ObjectId);

private:
	virtual FName GetNameInternal() const override;
	virtual FText GetDisplayNameInternal() const override;
	virtual bool UpdateInternal() override;
	virtual uint64 GetObjectIdInternal() const override;
	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override;
	virtual TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> GetChildrenInternal(
		TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const override;
	TSharedRef<FNavigationEventReadModel> Model;
	RewindDebugger::FObjectId ObjectId;
	uint64 Generation = 0;
	uint64 CachedRevision = MAX_uint64;
	TArray<uint64> MeshIds;
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Children;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/SyncGroup_GraphInstanceComponent.h"
#include "TraitInterfaces/IGroupSynchronization.h"
#include "TraitInterfaces/ITimeline.h"
#include "Animation/AnimTypes.h"
#include "Animation/AnimationAsset.h"
#include "AnimationUtils.h"

#define UE_LOG_ENABLE_MARKER_DEBUG 0

namespace UE::AnimNext
{
	namespace Private
	{
		// Sync group member state as collected during graph traversal
		struct FSyncGroupMember
		{
			FTraitUpdateState					TraitState;
			FWeakTraitPtr						TraitPtr;

			FSyncGroupParameters				GroupParameters;
		};

		// Sync group state as collected during graph traversal
		struct FSyncGroupState
		{
			// The sync group name
			FName GroupName;

			// The list of sync group members during the current update
			TArray<FSyncGroupMember> Members;

			// If this sync group was active during the previous update, this is the timeline progress of its leader
			FTimelineState PreviousLeaderTimelineState;

			// If this sync group was active during the previous update and using sync markers, this is the sync position of the leader
			FMarkerSyncAnimPosition PreviousLeaderSyncPosition;

			// Whether or not this sync group was active during the previous update
			bool bWasActive = false;
		};

		// Sync group member context when performing group synchronization
		struct FSyncGroupMemberContext
		{
			const FSyncGroupMember* State = nullptr;

			FTraitStackBinding TraitStack;
			
			FTimelineState TimelineState;
			TTraitBinding<ITimeline> TimelineTrait;

			FTimelineSyncMarkerArray SyncMarkers;
			bool bUseMarkerSyncing = false;

			void Init(const FSyncGroupMember& InState)
			{
				State = &InState;
				TraitStack.Reset();
				TimelineState.Reset();
				TimelineTrait.Reset();
				SyncMarkers.Reset();
				bUseMarkerSyncing = false;
			}
		};

		// Sync group context when performing group synchronization
		struct FSyncGroupContext
		{
			TArrayView<FSyncGroupMemberContext> Members;

			// If this sync group was active during the previous update, this is the timeline progress of its leader
			FTimelineState PreviousLeaderTimelineState;

			// If this sync group was active during the previous update and using sync markers, this is the sync position of the leader
			FMarkerSyncAnimPosition PreviousLeaderSyncPosition;

			// Current leader progress, set after leader has advanced
			FTimelineState LeaderTimelineState;
			int32 LeaderIndex = INDEX_NONE;
			float LeaderDeltaTime = 0.0f;

			// Whether or not this sync group was active during the previous update
			bool bWasActive = false;

			bool bCanGroupUseMarkerSyncing = false;
			FMarkerSyncAnimPosition SyncPositionStart;
			FMarkerSyncAnimPosition SyncPositionEnd;
			FMarkerPair LeaderStartMarker;
			FMarkerPair LeaderEndMarker;

			TSet<FName> ValidMarkers;
			TSet<FName> CandidateMarkers;
			TBitArray<TMemStackAllocator<>> GroupSeenMarkers;
			TBitArray<TMemStackAllocator<>> MemberSeenMarkers;
		};

		// A unique group name we've generated
		struct FSyncGroupUniqueName
		{
			FName GroupName;

			FSyncGroupUniqueName* NextFreeEntry = nullptr;
		};

		static FName NAME_UniqueGroupNamePrefix = TEXT("UE_UNIQUE_GROUP_NAME");

		static void InitGroup(const FSyncGroupState& GroupState, TArray<FSyncGroupMemberContext, TMemStackAllocator<>>& ContextPool, FSyncGroupContext& GroupContext)
		{
			const int32 NumMembers = GroupState.Members.Num();
			check(NumMembers != 0);	// Groups should never be empty

			TArrayView<FSyncGroupMemberContext> Contextes(ContextPool.GetData(), NumMembers);
			for (int32 MemberIndex = 0; MemberIndex < NumMembers; ++MemberIndex)
			{
				Contextes[MemberIndex].Init(GroupState.Members[MemberIndex]);
			}

			GroupContext.Members = Contextes;
			GroupContext.PreviousLeaderTimelineState = GroupState.PreviousLeaderTimelineState;
			GroupContext.PreviousLeaderSyncPosition = GroupState.PreviousLeaderSyncPosition;
			GroupContext.LeaderTimelineState.Reset();
			GroupContext.LeaderIndex = INDEX_NONE;
			GroupContext.LeaderDeltaTime = 0.0f;
			GroupContext.bWasActive = GroupState.bWasActive;
			GroupContext.bCanGroupUseMarkerSyncing = false;
			GroupContext.ValidMarkers.Reset();
			GroupContext.CandidateMarkers.Reset();
			GroupContext.GroupSeenMarkers.Reset();
			GroupContext.MemberSeenMarkers.Reset();
		}

		static void FindLeaderIndex(FSyncGroupContext& GroupContext)
		{
			// Find our leader by looking at the total weight and the group role
			const int32 NumMembers = GroupContext.Members.Num();
			check(NumMembers != 0);	// Groups should never be empty

			int32 LeaderIndex = INDEX_NONE;
			float LeaderTotalWeight = -1.0f;

			for (int32 MemberIndex = 0; MemberIndex < NumMembers; ++MemberIndex)
			{
				const FSyncGroupMemberContext& MemberContext = GroupContext.Members[MemberIndex];
				const FSyncGroupMember& GroupMember = *MemberContext.State;

				switch (GroupMember.GroupParameters.GroupRole)
				{
				case EAnimGroupSynchronizationRole::CanBeLeader:
				case EAnimGroupSynchronizationRole::TransitionLeader:
					// Highest weight is the leader
					if (GroupMember.TraitState.GetTotalWeight() > LeaderTotalWeight)
					{
						LeaderIndex = MemberIndex;
						LeaderTotalWeight = GroupMember.TraitState.GetTotalWeight();
					}
					break;
				case EAnimGroupSynchronizationRole::AlwaysLeader:
				case EAnimGroupSynchronizationRole::ExclusiveAlwaysLeader:
					// Always set the leader index
					LeaderIndex = MemberIndex;
					LeaderTotalWeight = 2.0f;		// Some high value
					break;
				default:
				case EAnimGroupSynchronizationRole::AlwaysFollower:
				case EAnimGroupSynchronizationRole::TransitionFollower:
					// Never set the leader index
					// If we find no leader, we'll use the first index as set below
					break;
				}
			}

			if (LeaderIndex == INDEX_NONE)
			{
				// If none of the entries wish to be a leader, grab the first and force it
				LeaderIndex = 0;
			}

			GroupContext.LeaderIndex = LeaderIndex;
		}

		static void CheckSyncMarkersSorted(const FTimelineSyncMarkerArray& SyncMarkers)
		{
#if DO_CHECK
			float PreviousMarkerPosition = -1.0f;
			for (const FTimelineSyncMarker& SyncMarker : SyncMarkers)
			{
				const float MarkerPosition = SyncMarker.GetPosition();

				checkf(MarkerPosition >= 0.0, TEXT("Sync Markers should have a positive finite position"));
				checkf(MarkerPosition > PreviousMarkerPosition, TEXT("Sync Markers should be sorted ascending by their position"));

				PreviousMarkerPosition = MarkerPosition;
			}
#endif
		}

		static void BuildGroupState(FExecutionContext& Context, FSyncGroupContext& GroupContext)
		{
			const int32 NumMembers = GroupContext.Members.Num();
			const int32 LeaderIndex = GroupContext.LeaderIndex;
			FSyncGroupMemberContext& GroupLeaderContext = GroupContext.Members[LeaderIndex];

			bool bCanGroupUseMarkerSyncing = false;

			// Get the group sync marker names from the leader
			{
				const FSyncGroupMember& GroupLeader = *GroupLeaderContext.State;

				FTraitStackBinding& LeaderTraitStack = GroupLeaderContext.TraitStack;

				Context.BindTo(GroupLeader.TraitPtr);
				ensure(Context.GetStack(GroupLeader.TraitPtr, LeaderTraitStack));
				ensure(LeaderTraitStack.GetInterface(GroupLeaderContext.TimelineTrait));

				if (NumMembers == 1)
				{
					return;	// If the leader is alone, we have no need for syncing, we'll advance the leader normally
				}

				FTimelineSyncMarkerArray& SyncMarkers = GroupLeaderContext.SyncMarkers;

				SyncMarkers.Reset();
				GroupLeaderContext.TimelineTrait.GetSyncMarkers(Context, SyncMarkers);
				CheckSyncMarkersSorted(SyncMarkers);

				bCanGroupUseMarkerSyncing = !SyncMarkers.IsEmpty();
				GroupLeaderContext.bUseMarkerSyncing = bCanGroupUseMarkerSyncing;
			}

			// If our leader has sync markers, iterate over every member of the group and remove markers
			// that they do not share
			if (bCanGroupUseMarkerSyncing)
			{
				TSet<FName>& ValidMarkers = GroupContext.ValidMarkers;
				TSet<FName>& CandidateMarkers = GroupContext.CandidateMarkers;
				TBitArray<TMemStackAllocator<>>& GroupSeenMarkers = GroupContext.GroupSeenMarkers;
				TBitArray<TMemStackAllocator<>>& MemberSeenMarkers = GroupContext.MemberSeenMarkers;

				CandidateMarkers.Reset();
				CandidateMarkers.Reserve(GroupLeaderContext.SyncMarkers.Num());
				for (const FTimelineSyncMarker& SyncMarker : GroupLeaderContext.SyncMarkers)
				{
					CandidateMarkers.Add(SyncMarker.GetName());
				}

				// The group of seen markers starts with the list from the leader
				// We'll combine this bitset for every follower and only the markers in common to each of them will be used
				const int32 NumGroupSyncMarkerBits = CandidateMarkers.GetMaxIndex();
				GroupSeenMarkers.Reset();
				GroupSeenMarkers.Add(false, NumGroupSyncMarkerBits);

				// Initialize seen markers using the leader
				for (auto It = CandidateMarkers.CreateConstIterator(); It; ++It)
				{
					const FSetElementId SyncMarkerId = It.GetId();
					check(SyncMarkerId.IsValidId());

					GroupSeenMarkers[SyncMarkerId.AsInteger()] = true;
				}

				for (int32 MemberIndex = 0; MemberIndex < NumMembers; ++MemberIndex)
				{
					if (MemberIndex == LeaderIndex)
					{
						continue;	// Ignore the leader
					}

					FSyncGroupMemberContext& GroupMemberContext = GroupContext.Members[MemberIndex];
					const FSyncGroupMember& GroupMember = *GroupMemberContext.State;

					FTraitStackBinding& MemberTraitStack = GroupMemberContext.TraitStack;

					Context.BindTo(GroupMember.TraitPtr);
					ensure(Context.GetStack(GroupMember.TraitPtr, MemberTraitStack));
					ensure(MemberTraitStack.GetInterface(GroupMemberContext.TimelineTrait));

					FTimelineSyncMarkerArray& SyncMarkers = GroupMemberContext.SyncMarkers;
					SyncMarkers.Reset();
					GroupMemberContext.TimelineTrait.GetSyncMarkers(Context, SyncMarkers);
					CheckSyncMarkersSorted(SyncMarkers);

					// Members without markers can still use time based syncing
					const bool bCanMemberUseMarkerSyncing = !SyncMarkers.IsEmpty();
					GroupMemberContext.bUseMarkerSyncing = bCanMemberUseMarkerSyncing;

					if (bCanMemberUseMarkerSyncing)
					{
						MemberSeenMarkers.Reset();
						MemberSeenMarkers.Add(false, NumGroupSyncMarkerBits);

						// Increment the markers this member contains
						for (const FTimelineSyncMarker& SyncMarker : SyncMarkers)
						{
							const FSetElementId SyncMarkerId = CandidateMarkers.FindId(SyncMarker.GetName());
							if (SyncMarkerId.IsValidId())
							{
								MemberSeenMarkers[SyncMarkerId.AsInteger()] = true;
							}
						}

						GroupSeenMarkers.CombineWithBitwiseAND(MemberSeenMarkers, EBitwiseOperatorFlags::MaintainSize);
					}
				}

				// Build the list of valid markers
				// A marker is valid if it is present in every member of the group
				// We build a new set as it is faster than repeatedly removing entries
				{
					ValidMarkers.Reset();
					ValidMarkers.Reserve(GroupSeenMarkers.Num());

					FSetElementId SyncMarkerId = FSetElementId::FromInteger(GroupSeenMarkers.FindFrom(true, 0));
					while (CandidateMarkers.IsValidId(SyncMarkerId))
					{
						ValidMarkers.Add(CandidateMarkers.Get(SyncMarkerId));

						SyncMarkerId = FSetElementId::FromInteger(GroupSeenMarkers.FindFrom(true, SyncMarkerId.AsInteger() + 1));
					}
				}

				bCanGroupUseMarkerSyncing = !ValidMarkers.IsEmpty();
			}
			else
			{
				for (int32 MemberIndex = 0; MemberIndex < NumMembers; ++MemberIndex)
				{
					if (MemberIndex == LeaderIndex)
					{
						continue;	// Ignore the leader
					}

					FSyncGroupMemberContext& GroupMemberContext = GroupContext.Members[MemberIndex];
					const FSyncGroupMember& GroupMember = *GroupMemberContext.State;

					FTraitStackBinding& MemberTraitStack = GroupMemberContext.TraitStack;

					Context.BindTo(GroupMember.TraitPtr);
					ensure(Context.GetStack(GroupMember.TraitPtr, MemberTraitStack));
					ensure(MemberTraitStack.GetInterface(GroupMemberContext.TimelineTrait));
				}
			}

			GroupContext.bCanGroupUseMarkerSyncing = bCanGroupUseMarkerSyncing;
		}

		// Returns the sync marker index immediately after the specified position
		static int32 GetNextSyncMarkerAt(const FTimelineSyncMarkerArray& SyncMarkers, float Position)
		{
			// Returns the index of the first sync marker greater than the specified position
			return Algo::UpperBoundBy(SyncMarkers, Position, [](const FTimelineSyncMarker& Marker) { return Marker.GetPosition(); });
		}

		// Returns the boundary sync markers around the specified timeline position using the supplied predicate to determine marker validity
		static void GetBoundarySyncMarkersAt(const TFunctionRef<bool(FName MarkerName, bool bIsNextMarker)>& MarkerValidityPredicate, const FTimelineSyncMarkerArray& SyncMarkers, const FTimelineState& TimelineState, FMarkerPair& OutPrevMarker, FMarkerPair& OutNextMarker)
		{
			const float CurrentTime = TimelineState.GetPosition();
			const float Duration = TimelineState.GetDuration();

			// Pick a guess to start our search
			int32 NextMarkerIndex = GetNextSyncMarkerAt(SyncMarkers, CurrentTime);
			int32 PrevMarkerIndex = NextMarkerIndex >= 0 ? (NextMarkerIndex - 1) : INDEX_NONE;

			float PrevTimeToMarker = 0.0f;
			float NextTimeToMarker = 0.0f;

			const bool bIsLooping = TimelineState.IsLooping();

			// Handle previous marker
			{
				// Refine our search using the valid markers
				while (PrevMarkerIndex >= 0)
				{
					//if (ValidMarkers.Contains(SyncMarkers[PrevMarkerIndex].GetName()))
					if (MarkerValidityPredicate(SyncMarkers[PrevMarkerIndex].GetName(), false))
					{
						// This marker is valid, use it
						break;
					}

					PrevMarkerIndex--;
				}

				// If we reached the start of the marker list
				if (PrevMarkerIndex == INDEX_NONE)
				{
					if (bIsLooping)
					{
						PrevMarkerIndex = SyncMarkers.Num() - 1;

						while (PrevMarkerIndex >= 0)
						{
							//if (ValidMarkers.Contains(SyncMarkers[PrevMarkerIndex].GetName()))
							if (MarkerValidityPredicate(SyncMarkers[PrevMarkerIndex].GetName(), false))
							{
								// This marker is valid, use it
								break;
							}

							PrevMarkerIndex--;
						}

						check(PrevMarkerIndex != INDEX_NONE);

						// Marker lives in previous loop iteration, in the 'past'
						const float MarkerTime = SyncMarkers[PrevMarkerIndex].GetPosition() - Duration;
						PrevTimeToMarker = MarkerTime - CurrentTime;
					}
					else
					{
						PrevMarkerIndex = MarkerIndexSpecialValues::AnimationBoundary;
						PrevTimeToMarker = CurrentTime;
					}
				}
				else
				{
					PrevTimeToMarker = SyncMarkers[PrevMarkerIndex].GetPosition() - CurrentTime;
				}
			}

			// Handle next marker
			{
				// Refine our search using the valid markers
				while (NextMarkerIndex < SyncMarkers.Num())
				{
					//if (ValidMarkers.Contains(SyncMarkers[NextMarkerIndex].GetName()))
					if (MarkerValidityPredicate(SyncMarkers[NextMarkerIndex].GetName(), true))
					{
						// This marker is valid, use it
						break;
					}

					NextMarkerIndex++;
				}

				// If we reached the end of the marker list
				if (NextMarkerIndex == SyncMarkers.Num())
				{
					if (bIsLooping)
					{
						NextMarkerIndex = 0;

						while (NextMarkerIndex < SyncMarkers.Num())
						{
							//if (ValidMarkers.Contains(SyncMarkers[NextMarkerIndex].GetName()))
							if (MarkerValidityPredicate(SyncMarkers[NextMarkerIndex].GetName(), true))
							{
								// This marker is valid, use it
								break;
							}

							NextMarkerIndex++;
						}

						check(NextMarkerIndex != SyncMarkers.Num());

						// Marker lives in next loop iteration, in the 'future'
						const float MarkerTime = SyncMarkers[NextMarkerIndex].GetPosition() + Duration;
						NextTimeToMarker = MarkerTime - CurrentTime;
					}
					else
					{
						NextMarkerIndex = MarkerIndexSpecialValues::AnimationBoundary;
						NextTimeToMarker = CurrentTime;
					}
				}
				else
				{
					NextTimeToMarker = SyncMarkers[NextMarkerIndex].GetPosition() - CurrentTime;
				}
			}

			OutPrevMarker.MarkerIndex = PrevMarkerIndex;
			OutPrevMarker.TimeToMarker = PrevTimeToMarker;
			OutNextMarker.MarkerIndex = NextMarkerIndex;
			OutNextMarker.TimeToMarker = NextTimeToMarker;
		}

		// Returns the boundary sync markers around the specified timeline position
		static void GetBoundarySyncMarkersAt(const TSet<FName>& ValidMarkers, const FTimelineSyncMarkerArray& SyncMarkers, const FTimelineState& TimelineState, FMarkerPair& OutPrevMarker, FMarkerPair& OutNextMarker)
		{
			const auto MarkerValidityPredicate =
				[&ValidMarkers](FName MarkerName, bool bIsNextMarker)
				{
					return ValidMarkers.Contains(MarkerName);
				};

			return GetBoundarySyncMarkersAt(MarkerValidityPredicate, SyncMarkers, TimelineState, OutPrevMarker, OutNextMarker);
		}

		// Returns the boundary sync markers around the specified timeline position
		static void GetBoundarySyncMarkersAt(const FMarkerSyncAnimPosition& SyncPosition, const FTimelineSyncMarkerArray& SyncMarkers, const FTimelineState& TimelineState, FMarkerPair& OutPrevMarker, FMarkerPair& OutNextMarker)
		{
			const auto MarkerValidityPredicate =
				[&SyncPosition](FName MarkerName, bool bIsNextMarker)
				{
					return MarkerName == SyncPosition.PreviousMarkerName || MarkerName == SyncPosition.NextMarkerName;
				};

			return GetBoundarySyncMarkersAt(MarkerValidityPredicate, SyncMarkers, TimelineState, OutPrevMarker, OutNextMarker);
		}

		// Returns the boundary sync markers around the specified timeline position matching the supplied marker pair exactly
		static void GetExactBoundarySyncMarkersAt(const FMarkerSyncAnimPosition& SyncPosition, const FTimelineSyncMarkerArray& SyncMarkers, const FTimelineState& TimelineState, FMarkerPair& OutPrevMarker, FMarkerPair& OutNextMarker)
		{
			const auto MarkerValidityPredicate =
				[&SyncPosition](FName MarkerName, bool bIsNextMarker)
				{
					return bIsNextMarker ? (MarkerName == SyncPosition.NextMarkerName) : (MarkerName == SyncPosition.PreviousMarkerName);
				};

			return GetBoundarySyncMarkersAt(MarkerValidityPredicate, SyncMarkers, TimelineState, OutPrevMarker, OutNextMarker);
		}

		// Returns the boundary sync markers matching the sync position pair nearest the specified timeline position and the adjusted current time based on the sync position
		static float GetNearestMatchingBoundarySyncMarkers(const FMarkerSyncAnimPosition& SyncPosition, const FTimelineSyncMarkerArray& SyncMarkers, const FTimelineState& TimelineState, FMarkerPair& OutPrevMarker, FMarkerPair& OutNextMarker)
		{
			check(SyncPosition.PreviousMarkerName != NAME_None || SyncPosition.NextMarkerName != NAME_None);

			// If we are not looping or if we have no usable sync position
			//		- We scan the marker list for the matching marker pair around the current time of the follower
			//		- Current time is unchanged (no syncing)
			//		- Done
			if (!TimelineState.IsLooping())
			{
				GetBoundarySyncMarkersAt(SyncPosition, SyncMarkers, TimelineState, OutPrevMarker, OutNextMarker);
				return TimelineState.GetPosition();
			}

			// If the sync position's previous marker is the start boundary
			//		- We keep the previous marker at the boundary
			//		- We look for the next marker, the first instance of the next marker's name
			//		- We return the current time based on the sync position (see GetCurrentTimeFromMarkers)
			//		- Done
			if (SyncPosition.PreviousMarkerName == NAME_None)
			{
				const float PrevMarkerTime = 0.0f;	// Start of sequence
				float CurrentTime = 0.0f;

				OutPrevMarker.MarkerIndex = MarkerIndexSpecialValues::AnimationBoundary;

				const int32 NumSyncMarkers = SyncMarkers.Num();
				for (int32 MarkerIndex = 0; MarkerIndex < NumSyncMarkers; ++MarkerIndex)
				{
					if (SyncMarkers[MarkerIndex].GetName() == SyncPosition.NextMarkerName)
					{
						const float NextMarkerTime = SyncMarkers[MarkerIndex].GetPosition();
						CurrentTime = FMath::LerpStable(PrevMarkerTime, NextMarkerTime, SyncPosition.PositionBetweenMarkers);

						OutPrevMarker.TimeToMarker = PrevMarkerTime - CurrentTime;

						OutNextMarker.MarkerIndex = MarkerIndex;
						OutNextMarker.TimeToMarker = NextMarkerTime - CurrentTime;
						break;
					}
				}

				return CurrentTime;
			}

			// If the sync position's next marker is the end boundary
			//		- We keep the next marker at the boundary
			//		- We look for the previous marker, the last instance of the previous marker's name
			//		- We return the current time based on the sync position (see GetCurrentTimeFromMarkers)
			//		- Done
			if (SyncPosition.NextMarkerName == NAME_None)
			{
				const float NextMarkerTime = TimelineState.GetDuration();	// End of sequence
				float CurrentTime = 0.0f;

				OutNextMarker.MarkerIndex = MarkerIndexSpecialValues::AnimationBoundary;

				const int32 NumSyncMarkers = SyncMarkers.Num();
				for (int32 MarkerIndex = NumSyncMarkers - 1; MarkerIndex >= 0; --MarkerIndex)
				{
					if (SyncMarkers[MarkerIndex].GetName() == SyncPosition.NextMarkerName)
					{
						const float PrevMarkerTime = SyncMarkers[MarkerIndex].GetPosition();
						CurrentTime = FMath::LerpStable(PrevMarkerTime, NextMarkerTime, SyncPosition.PositionBetweenMarkers);

						OutNextMarker.TimeToMarker = PrevMarkerTime - CurrentTime;

						OutPrevMarker.MarkerIndex = MarkerIndex;
						OutPrevMarker.TimeToMarker = NextMarkerTime - CurrentTime;
						break;
					}
				}

				return CurrentTime;
			}

			// Otherwise
			//		- Scan the marker pairs that match the previous/next markers from the leader
			//		- We look for the pair that yields an adjusted current time closest to the follower's current time, O(N^2) search
			//		- Once we find that pair, we return the current time based on the sync position (see GetCurrentTimeFromMarkers)
			//		- If no such pair is found, the follower must not contain the pair of markers present on the leader (not possible)
			//		- Done
			GetExactBoundarySyncMarkersAt(SyncPosition, SyncMarkers, TimelineState, OutPrevMarker, OutNextMarker);

			float CurrentTime = TimelineState.GetPosition();
			float PrevMarkerTime = SyncMarkers[OutPrevMarker.MarkerIndex].GetPosition();
			float NextMarkerTime = SyncMarkers[OutNextMarker.MarkerIndex].GetPosition();

			// Handle looping
			if (PrevMarkerTime > CurrentTime)
			{
				PrevMarkerTime -= TimelineState.GetDuration();
			}
			else if (NextMarkerTime < CurrentTime)
			{
				NextMarkerTime += TimelineState.GetDuration();
			}

			CurrentTime = FMath::LerpStable(PrevMarkerTime, NextMarkerTime, SyncPosition.PositionBetweenMarkers);
			return CurrentTime;
		}

		// Returns the relative sync position between the two specified markers
		static FMarkerSyncAnimPosition CalculateSyncPosition(const FTimelineSyncMarkerArray& SyncMarkers, const FTimelineState& TimelineState, const FMarkerPair& PrevMarker, const FMarkerPair& NextMarker)
		{
			const float Duration = TimelineState.GetDuration();
			float CurrentTime = TimelineState.GetPosition();

			FMarkerSyncAnimPosition SyncPosition;
			float PrevTime = 0.0f;
			float NextTime = Duration;

			// Get previous marker's time and name.
			if (PrevMarker.MarkerIndex != MarkerIndexSpecialValues::AnimationBoundary && ensureAlwaysMsgf(SyncMarkers.IsValidIndex(PrevMarker.MarkerIndex),
				TEXT("MarkerCount: %d, PrevMarker : %d, NextMarker: %d, CurrentTime : %0.2f"), SyncMarkers.Num(), PrevMarker.MarkerIndex, NextMarker.MarkerIndex, CurrentTime))
			{
				PrevTime = SyncMarkers[PrevMarker.MarkerIndex].GetPosition();
				SyncPosition.PreviousMarkerName = SyncMarkers[PrevMarker.MarkerIndex].GetName();
			}

			// Get next marker's time and name.
			if (NextMarker.MarkerIndex != MarkerIndexSpecialValues::AnimationBoundary && ensureAlwaysMsgf(SyncMarkers.IsValidIndex(NextMarker.MarkerIndex),
				TEXT("MarkerCount: %d, PrevMarker : %d, NextMarker: %d, CurrentTime : %0.2f"), SyncMarkers.Num(), PrevMarker.MarkerIndex, NextMarker.MarkerIndex, CurrentTime))
			{
				NextTime = SyncMarkers[NextMarker.MarkerIndex].GetPosition();
				SyncPosition.NextMarkerName = SyncMarkers[NextMarker.MarkerIndex].GetName();
			}

			// Account for looping
			if (PrevTime > NextTime)
			{
				PrevTime = PrevTime > CurrentTime ? (PrevTime - Duration) : PrevTime;
				NextTime = NextTime < CurrentTime ? (NextTime + Duration) : NextTime;
			}
			else if (PrevTime > CurrentTime)
			{
				CurrentTime += Duration;
			}

			if (PrevTime == NextTime)
			{
				PrevTime -= Duration;
			}

			check(NextTime > PrevTime);

			// Store the encoded current time position as a ratio between markers
			SyncPosition.PositionBetweenMarkers = (CurrentTime - PrevTime) / (NextTime - PrevTime);
			return SyncPosition;
		}

		static float MatchLeaderMarkerPhase(const FSyncGroupContext& GroupContext, const FSyncGroupMemberContext& GroupLeaderContext, const FSyncGroupMemberContext& GroupMemberContext)
		{
			// Find the nearest markers matching our start position
			FMarkerPair PrevMarker;
			FMarkerPair NextMarker;
			GetNearestMatchingBoundarySyncMarkers(GroupContext.SyncPositionStart, GroupMemberContext.SyncMarkers, GroupMemberContext.TimelineState, PrevMarker, NextMarker);

			// Using the leader start/end sync position, skip as many markers as the leader skipped
			int32 NumPassedMarkers;
			if (GroupContext.LeaderStartMarker.MarkerIndex > GroupContext.LeaderEndMarker.MarkerIndex)
			{
				// We looped, add the trailing markers
				NumPassedMarkers = GroupLeaderContext.SyncMarkers.Num() - GroupContext.LeaderStartMarker.MarkerIndex + GroupContext.LeaderEndMarker.MarkerIndex;
			}
			else
			{
				NumPassedMarkers = GroupContext.LeaderEndMarker.MarkerIndex - GroupContext.LeaderStartMarker.MarkerIndex;
			}

			int32 PrevMarkerIndex = PrevMarker.MarkerIndex + NumPassedMarkers;
			float PrevMarkerTime = 0.0f;

			{
				if (PrevMarkerIndex >= GroupMemberContext.SyncMarkers.Num())
				{
					if (GroupMemberContext.TimelineState.IsLooping())
					{
						PrevMarkerIndex = 0;

						while (PrevMarkerIndex < GroupMemberContext.SyncMarkers.Num())
						{
							if (GroupContext.SyncPositionEnd.PreviousMarkerName == GroupMemberContext.SyncMarkers[PrevMarkerIndex].GetName())
							{
								// This marker is valid, use it
								break;
							}

							PrevMarkerIndex++;
						}

						check(PrevMarkerIndex != GroupMemberContext.SyncMarkers.Num());

						// Marker lives in next loop iteration, in the 'future'
						PrevMarkerTime = GroupMemberContext.SyncMarkers[PrevMarkerIndex].GetPosition();
					}
					else
					{
						PrevMarkerIndex = MarkerIndexSpecialValues::AnimationBoundary;
						PrevMarkerTime = GroupMemberContext.TimelineState.GetDuration();
					}
				}
				else
				{
					PrevMarkerTime = GroupMemberContext.SyncMarkers[PrevMarkerIndex].GetPosition();
				}

				check(GroupMemberContext.SyncMarkers[PrevMarkerIndex].GetName() == GroupContext.SyncPositionEnd.PreviousMarkerName);
			}

			int32 NextMarkerIndex = PrevMarkerIndex + 1;
			float NextMarkerTime = PrevMarkerTime;

			{
				if (NextMarkerIndex >= GroupMemberContext.SyncMarkers.Num())
				{
					if (GroupMemberContext.TimelineState.IsLooping())
					{
						NextMarkerIndex = 0;

						while (NextMarkerIndex < GroupMemberContext.SyncMarkers.Num())
						{
							if (GroupContext.SyncPositionEnd.NextMarkerName == GroupMemberContext.SyncMarkers[NextMarkerIndex].GetName())
							{
								// This marker is valid, use it
								break;
							}

							NextMarkerIndex++;
						}

						check(NextMarkerIndex != GroupMemberContext.SyncMarkers.Num());

						// Marker lives in next loop iteration, in the 'future'
						NextMarkerTime = GroupMemberContext.SyncMarkers[NextMarkerIndex].GetPosition() + GroupMemberContext.TimelineState.GetDuration();
					}
					else
					{
						NextMarkerIndex = MarkerIndexSpecialValues::AnimationBoundary;
						NextMarkerTime = GroupMemberContext.TimelineState.GetDuration();
					}
				}
				else
				{
					NextMarkerTime = GroupMemberContext.SyncMarkers[NextMarkerIndex].GetPosition();
				}

				check(GroupMemberContext.SyncMarkers[NextMarkerIndex].GetName() == GroupContext.SyncPositionEnd.NextMarkerName);
			}

			const float CurrentTime = FMath::LerpStable(PrevMarkerTime, NextMarkerTime, GroupContext.SyncPositionEnd.PositionBetweenMarkers);

			float DeltaTime = CurrentTime - GroupMemberContext.TimelineState.GetPosition();
			if (DeltaTime >= GroupMemberContext.TimelineState.GetDuration())
			{
				DeltaTime -= GroupMemberContext.TimelineState.GetDuration();
			}

#if UE_LOG_ENABLE_MARKER_DEBUG
			UE_LOG(LogAnimMarkerSync, Warning,
				TEXT("[%p] Follower PreviousTime(%0.2f) CurrentTime(%0.2f) MoveDelta(%0.2f) Looping(%d) [(Prev '%s' @ %d | Next '%s' @ %d | %0.2f)]"),
				GroupMemberContext.State->TraitPtr.GetNodeInstance(),
				GroupMemberContext.TimelineState.GetPosition(),
				CurrentTime,
				DeltaTime,
				GroupLeaderContext.TimelineState.IsLooping() ? 1 : 0,
				*GroupMemberContext.SyncMarkers[PrevMarkerIndex].GetName().ToString(),
				PrevMarkerIndex,
				*GroupMemberContext.SyncMarkers[NextMarkerIndex].GetName().ToString(),
				NextMarkerIndex,
				GroupContext.SyncPositionEnd.PositionBetweenMarkers);
#endif

			return DeltaTime;
		}

		static void AdvanceLeader(FExecutionContext& Context, FSyncGroupContext& GroupContext)
		{
			const int32 LeaderIndex = GroupContext.LeaderIndex;

			FSyncGroupMemberContext& GroupLeaderContext = GroupContext.Members[LeaderIndex];
			const FSyncGroupMember& GroupLeader = *GroupLeaderContext.State;

			FTraitStackBinding& LeaderTraitStack = GroupLeaderContext.TraitStack;

			TTraitBinding<IGroupSynchronization> GroupSyncTrait;

			Context.BindTo(GroupLeader.TraitPtr);
			ensure(Context.GetStack(GroupLeader.TraitPtr, LeaderTraitStack));
			ensure(LeaderTraitStack.GetInterface(GroupSyncTrait));

			// Cache our starting timeline state
			GroupLeaderContext.TimelineState = GroupLeaderContext.TimelineTrait.GetState(Context);

			float DeltaTime = GroupLeader.TraitState.GetDeltaTime();

			if (GroupContext.bCanGroupUseMarkerSyncing)
			{
				FTimelineState LeaderTimelineState;
				FMarkerPair PrevMarkerStart;
				FMarkerPair NextMarkerStart;

				if (GroupContext.bWasActive)
				{
					if (GroupLeaderContext.State->GroupParameters.bMatchSyncPoint)
					{
						// This is a soft join where we wish to match the current sync group position
						float CurrentTime = GroupContext.PreviousLeaderTimelineState.GetPositionRatio() * GroupLeaderContext.TimelineState.GetDuration();

						LeaderTimelineState = GroupLeaderContext.TimelineState.WithPosition(CurrentTime);

						if (GroupContext.PreviousLeaderSyncPosition.IsValid() &&
							GroupContext.ValidMarkers.Contains(GroupContext.PreviousLeaderSyncPosition.PreviousMarkerName) &&
							GroupContext.ValidMarkers.Contains(GroupContext.PreviousLeaderSyncPosition.NextMarkerName))
						{
							// Previous sync position markers are valid, we can use them
							CurrentTime = GetNearestMatchingBoundarySyncMarkers(GroupContext.PreviousLeaderSyncPosition, GroupLeaderContext.SyncMarkers, LeaderTimelineState, PrevMarkerStart, NextMarkerStart);

							LeaderTimelineState = GroupLeaderContext.TimelineState.WithPosition(CurrentTime);
						}
						else
						{
							// Previous sync position markers are invalid, we can't use them
							GetBoundarySyncMarkersAt(GroupContext.ValidMarkers, GroupLeaderContext.SyncMarkers, LeaderTimelineState, PrevMarkerStart, NextMarkerStart);
						}
					}
					else
					{
						// This is a hard join where the leader dictates its new position
						float CurrentTime = GroupLeaderContext.TimelineState.GetPosition();

						LeaderTimelineState = GroupLeaderContext.TimelineState.WithPosition(CurrentTime);

						GetBoundarySyncMarkersAt(GroupContext.ValidMarkers, GroupLeaderContext.SyncMarkers, LeaderTimelineState, PrevMarkerStart, NextMarkerStart);
					}
				}
				else
				{
					// This is a new sync group, leader dictates its position
					float CurrentTime = GroupLeaderContext.TimelineState.GetPosition();

					LeaderTimelineState = GroupLeaderContext.TimelineState.WithPosition(CurrentTime);

					GetBoundarySyncMarkersAt(GroupContext.ValidMarkers, GroupLeaderContext.SyncMarkers, LeaderTimelineState, PrevMarkerStart, NextMarkerStart);
				}

				// Cache the start sync position
				GroupContext.SyncPositionStart = CalculateSyncPosition(GroupLeaderContext.SyncMarkers, LeaderTimelineState, PrevMarkerStart, NextMarkerStart);
				GroupContext.LeaderStartMarker = PrevMarkerStart;

				// We advance the leader by its desired delta time
				GroupSyncTrait.AdvanceBy(Context, DeltaTime);

				// Compute our new timeline state
				const FTimelineState NewTimelineState = GroupLeaderContext.TimelineTrait.GetState(Context);

				GroupContext.LeaderTimelineState = NewTimelineState;
				GroupContext.LeaderDeltaTime = DeltaTime;

				// Find our new markers
				FMarkerPair PrevMarkerEnd;
				FMarkerPair NextMarkerEnd;
				GetBoundarySyncMarkersAt(GroupContext.ValidMarkers, GroupLeaderContext.SyncMarkers, NewTimelineState, PrevMarkerEnd, NextMarkerEnd);

				// Cache the end sync position
				GroupContext.SyncPositionEnd = CalculateSyncPosition(GroupLeaderContext.SyncMarkers, NewTimelineState, PrevMarkerEnd, NextMarkerEnd);
				GroupContext.LeaderEndMarker = PrevMarkerEnd;

#if UE_LOG_ENABLE_MARKER_DEBUG
				UE_LOG(LogAnimMarkerSync, Warning,
					TEXT("[%p] Leader CurrentTime(%0.2f, %0.2f%%) MoveDelta(%0.2f) Looping(%d) [(Prev '%s' @ %d | Next '%s' @ %d | %0.2f) -> (Prev '%s' @ %d | Next '%s' @ %d | %0.2f)]"),
					GroupLeader.TraitPtr.GetNodeInstance(),
					GroupContext.LeaderTimelineState.GetPosition(),
					GroupContext.LeaderTimelineState.GetPositionRatio(),
					DeltaTime,
					LeaderTimelineState.IsLooping() ? 1 : 0,
					*GroupContext.SyncPositionStart.PreviousMarkerName.ToString(),
					PrevMarkerStart.MarkerIndex,
					*GroupContext.SyncPositionStart.NextMarkerName.ToString(),
					NextMarkerStart.MarkerIndex,
					GroupContext.SyncPositionStart.PositionBetweenMarkers,
					*GroupContext.SyncPositionEnd.PreviousMarkerName.ToString(),
					PrevMarkerEnd.MarkerIndex,
					*GroupContext.SyncPositionEnd.NextMarkerName.ToString(),
					NextMarkerEnd.MarkerIndex,
					GroupContext.SyncPositionEnd.PositionBetweenMarkers);
#endif
			}
			else
			{
				if (GroupContext.bWasActive)
				{
					if (GroupLeaderContext.State->GroupParameters.bMatchSyncPoint)
					{
						// This is a soft join where we wish to match the current sync group position
						const float CurrentPosition = GroupLeaderContext.TimelineState.GetPosition();
						const float PreviousPosition = GroupContext.PreviousLeaderTimelineState.GetPositionRatio() * GroupLeaderContext.TimelineState.GetDuration();
						DeltaTime = (CurrentPosition + DeltaTime) - PreviousPosition;
					}
					else
					{
						// This is a hard join where the leader dictates its new position
					}
				}
				else
				{
					// This is a new sync group, leader dictates its position
				}

				GroupSyncTrait.AdvanceBy(Context, DeltaTime);

				GroupContext.LeaderTimelineState = GroupLeaderContext.TimelineTrait.GetState(Context);
				GroupContext.LeaderDeltaTime = DeltaTime;

#if UE_LOG_ENABLE_MARKER_DEBUG
				const bool bLooped = DeltaTime >= 0.0f
					? (GroupContext.LeaderTimelineState.GetPosition() < GroupLeaderContext.TimelineState.GetPosition())
					: (GroupContext.LeaderTimelineState.GetPosition() > GroupLeaderContext.TimelineState.GetPosition());

				UE_LOG(LogAnimMarkerSync, Warning,
					TEXT("[%p] Leader [Time] [%0.2f + %0.2f -> %0.2f / %0.2f (%0.2f%%)]%s"),
					GroupLeader.TraitPtr.GetNodeInstance(),
					GroupLeaderContext.TimelineState.GetPosition(), DeltaTime,
					GroupContext.LeaderTimelineState.GetPosition(), GroupContext.LeaderTimelineState.GetDuration(),
					GroupContext.LeaderTimelineState.GetPositionRatio(),
					bLooped ? TEXT(" (looped)") : TEXT(""));
#endif
			}
		}

		static void AdvanceFollowers(FExecutionContext& Context, FSyncGroupContext& GroupContext)
		{
			const int32 NumMembers = GroupContext.Members.Num();
			if (NumMembers == 1)
			{
				return;	// No followers if we have a single leader in the group
			}

			const int32 LeaderIndex = GroupContext.LeaderIndex;
			const float LeaderProgressRatio = GroupContext.LeaderTimelineState.GetPositionRatio();
			const FSyncGroupMemberContext& GroupLeaderContext = GroupContext.Members[LeaderIndex];

			TTraitBinding<IGroupSynchronization> GroupSyncTrait;

			// Advance every follower to the same progress ratio as the leader
			for (int32 MemberIndex = 0; MemberIndex < NumMembers; ++MemberIndex)
			{
				if (MemberIndex == LeaderIndex)
				{
					continue;	// Ignore the leader, it already advanced
				}

				FSyncGroupMemberContext& GroupMemberContext = GroupContext.Members[MemberIndex];
				const FSyncGroupMember& GroupMember = *GroupMemberContext.State;

				FTraitStackBinding& MemberTraitStack = GroupMemberContext.TraitStack;

				Context.BindTo(GroupMember.TraitPtr);
				ensure(Context.GetStack(GroupMember.TraitPtr, MemberTraitStack));
				ensure(MemberTraitStack.GetInterface(GroupSyncTrait));

				// Cache our starting timeline state
				GroupMemberContext.TimelineState = GroupMemberContext.TimelineTrait.GetState(Context);

				float DeltaTime = 0.0f;

#if UE_LOG_ENABLE_MARKER_DEBUG
				const TCHAR* SyncMode = TEXT("????");
				bool bLooped = false;
#endif

				if (GroupMember.GroupParameters.GroupRole == EAnimGroupSynchronizationRole::ExclusiveAlwaysLeader)
				{
					// We asked to be a leader and we weren't picked as leader
					// We don't want to follow anyone so we tick on our own
					DeltaTime = GroupMember.TraitState.GetDeltaTime();

#if UE_LOG_ENABLE_MARKER_DEBUG
					SyncMode = TEXT("Excl");
#endif
				}
				else if (GroupMemberContext.bUseMarkerSyncing)
				{
					DeltaTime = MatchLeaderMarkerPhase(GroupContext, GroupLeaderContext, GroupMemberContext);

#if UE_LOG_ENABLE_MARKER_DEBUG
					SyncMode = TEXT("Mark");
#endif
				}
				else
				{
					const float PreviousPosition = GroupMemberContext.TimelineState.GetPosition();
					float CurrentPosition = LeaderProgressRatio * GroupMemberContext.TimelineState.GetDuration();

					if (GroupContext.LeaderDeltaTime >= 0.0f)
					{
						if (CurrentPosition < PreviousPosition)
						{
							// We must have looped around but we still want a positive delta time to match our leader
							CurrentPosition += GroupMemberContext.TimelineState.GetDuration();

#if UE_LOG_ENABLE_MARKER_DEBUG
							bLooped = true;
#endif
						}
					}
					else
					{
						if (CurrentPosition > PreviousPosition)
						{
							// We must have looped around but we still want a negative delta time to match our leader
							CurrentPosition -= GroupMemberContext.TimelineState.GetDuration();

#if UE_LOG_ENABLE_MARKER_DEBUG
							bLooped = true;
#endif
						}
					}

					DeltaTime = CurrentPosition - PreviousPosition;

#if UE_LOG_ENABLE_MARKER_DEBUG
					SyncMode = TEXT("Time");
#endif
				}

				GroupSyncTrait.AdvanceBy(Context, DeltaTime);

#if UE_LOG_ENABLE_MARKER_DEBUG
				const FTimelineState CurrTimelineState = GroupMemberContext.TimelineTrait.GetState(Context);

				UE_LOG(LogAnimMarkerSync, Warning,
					TEXT("[%p] Follower [%s] [%0.2f + %0.2f -> %0.2f / %0.2f (%0.2f%%)]%s"),
					GroupMember.TraitPtr.GetNodeInstance(), SyncMode,
					GroupMemberContext.TimelineState.GetPosition(), DeltaTime,
					CurrTimelineState.GetPosition(), CurrTimelineState.GetDuration(),
					CurrTimelineState.GetPositionRatio(),
					bLooped ? TEXT(" (looped)") : TEXT(""));
#endif
			}
		}
	}

	FSyncGroupGraphInstanceComponent::FSyncGroupGraphInstanceComponent(FAnimNextGraphInstance& InOwnerInstance)
		: FGraphInstanceComponent(InOwnerInstance)
	{
	}

	FSyncGroupGraphInstanceComponent::~FSyncGroupGraphInstanceComponent()
	{
		// We should have released all used group names before we are destroyed
		check(UsedUniqueGroupNames.IsEmpty());

		Private::FSyncGroupUniqueName* Entry = FirstFreeUniqueGroupName;
		while (Entry != nullptr)
		{
			Private::FSyncGroupUniqueName* NextEntry = Entry->NextFreeEntry;

			delete Entry;

			Entry = NextEntry;
		}

		FirstFreeUniqueGroupName = nullptr;
	}

	void FSyncGroupGraphInstanceComponent::RegisterWithGroup(const FSyncGroupParameters& GroupParameters, const FWeakTraitPtr& TraitPtr, const FTraitUpdateState& TraitState)
	{
		const int32 GroupIndex = SyncGroupMap.FindOrAdd(GroupParameters.GroupName, SyncGroups.Num());
		Private::FSyncGroupState& GroupState = GroupIndex == SyncGroups.Num() ? SyncGroups.AddDefaulted_GetRef() : SyncGroups[GroupIndex];
		GroupState.GroupName = GroupParameters.GroupName;
		GroupState.Members.Add(Private::FSyncGroupMember{ TraitState, TraitPtr, GroupParameters });
		MaxNumMembers = FMath::Max<uint32>(MaxNumMembers, GroupState.Members.Num());
	}

	FName FSyncGroupGraphInstanceComponent::CreateUniqueGroupName()
	{
		// We create a unique group name by incrementing a counter and using it to generate a new FName
		// We also recycle them to keep the counter as low as possible because in some configurations
		// FNames are 32-bit as the number is stored in the string table. Recycling the group names
		// ensures we don't pollute the FName string table.
		// The counter could be the same across multiple graph instances which is fine since we only
		// synchronize using groups within a single graph instance.

		Private::FSyncGroupUniqueName* Entry;

		if (FirstFreeUniqueGroupName != nullptr)
		{
			// Recycle an old entry
			Entry = FirstFreeUniqueGroupName;
			FirstFreeUniqueGroupName = Entry->NextFreeEntry;
		}
		else
		{
			// Generate a new unique group name
			FName UniqueGroupName = FName(Private::NAME_UniqueGroupNamePrefix, UniqueGroupNameCounter);
			UniqueGroupNameCounter++;

			Entry = new Private::FSyncGroupUniqueName();
			Entry->GroupName = UniqueGroupName;
		}

		Entry->NextFreeEntry = nullptr;

		UsedUniqueGroupNames.Add(Entry->GroupName, Entry);

		return Entry->GroupName;
	}

	void FSyncGroupGraphInstanceComponent::ReleaseUniqueGroupName(FName GroupName)
	{
		Private::FSyncGroupUniqueName* Entry = nullptr;
		if (ensure(UsedUniqueGroupNames.RemoveAndCopyValue(GroupName, Entry)))
		{
			Entry->NextFreeEntry = FirstFreeUniqueGroupName;
			FirstFreeUniqueGroupName = Entry;
		}
	}

	void FSyncGroupGraphInstanceComponent::PreUpdate(FExecutionContext& Context)
	{
		bool bRebuildGroupIndexMap = false;

		const int32 NumPreviousSyncGroups = SyncGroups.Num();
		for (int32 SyncGroupIndex = NumPreviousSyncGroups - 1; SyncGroupIndex >= 0; --SyncGroupIndex)
		{
			Private::FSyncGroupState& GroupState = SyncGroups[SyncGroupIndex];

			const bool bWasActive = GroupState.Members.IsEmpty();
			if (!GroupState.bWasActive && !bWasActive)
			{
				// We have been inactive for two consecutive updates, time to purge this group
				SyncGroups.RemoveAtSwap(SyncGroupIndex, EAllowShrinking::No);
				bRebuildGroupIndexMap = true;
			}
			else
			{
				GroupState.bWasActive = bWasActive;
				GroupState.Members.Reset();
			}
		}

		if (bRebuildGroupIndexMap)
		{
			// We purged one or more inactive groups, rebuild our map
			SyncGroupMap.Reset();

			const int32 NumSyncGroups = SyncGroups.Num();
			for (int32 SyncGroupIndex = 0; SyncGroupIndex < NumSyncGroups; ++SyncGroupIndex)
			{
				const Private::FSyncGroupState& GroupState = SyncGroups[SyncGroupIndex];
				SyncGroupMap.Add(GroupState.GroupName, SyncGroupIndex);
			}
		}

		MaxNumMembers = 0;
	}

	void FSyncGroupGraphInstanceComponent::PostUpdate(FExecutionContext& Context)
	{
		using namespace Private;

		TArray<FSyncGroupMemberContext, TMemStackAllocator<>> MemberContexts;
		MemberContexts.AddDefaulted(MaxNumMembers);

		FSyncGroupContext GroupContext;

		// Now that we have discovered all groups and their memberships, we can perform synchronization
		for (FSyncGroupState& GroupState : SyncGroups)
		{
			if (GroupState.Members.IsEmpty())
			{
				// Skip empty groups
				// A group can be empty if it became inactive in the previous frame
				check(!GroupState.bWasActive);
				continue;
			}

			// Initialize our context for this new group
			InitGroup(GroupState, MemberContexts, GroupContext);

			// Find our leader for this group
			FindLeaderIndex(GroupContext);

			// If the leader has sync markers, collect and filter them
			// We'll retain only markers common to all members
			BuildGroupState(Context, GroupContext);

			// Advance the leader position as it determines the position of its followers
			AdvanceLeader(Context, GroupContext);

			// Advance the follower positions based on their leader
			AdvanceFollowers(Context, GroupContext);

			// Retain the leader progress as we might need it if a new leader joins the group during the next update
			GroupState.PreviousLeaderTimelineState = GroupContext.LeaderTimelineState;
			GroupState.PreviousLeaderSyncPosition = GroupContext.SyncPositionEnd;
		}
	}
}

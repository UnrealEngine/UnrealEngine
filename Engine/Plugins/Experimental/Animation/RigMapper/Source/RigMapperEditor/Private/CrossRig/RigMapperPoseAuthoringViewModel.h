// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AdvancedPreviewScene.h"
#include "CrossRig/RigMapperPoseAuthoringTypes.h"
#include "CrossRig/RigMapperPreviewEvaluator.h"
#include "UObject/StrongObjectPtr.h"

class FRigMapperPoseAuthoringDriver;
class URigMapperDefinitionEditorGraph;

/** One isolated preview world for the authoring session, not the mapping-driven Preview tab. */
class FRigMapperPoseAuthoringScene : public FAdvancedPreviewScene
{
public:
	FRigMapperPoseAuthoringScene();
	virtual void Tick(float InDeltaTime) override;
	void SetActive(bool bInActive);

private:
	bool bActive = true;
};

class FRigMapperPoseAuthoringViewModel : public TSharedFromThis<FRigMapperPoseAuthoringViewModel>
{
public:
	/** Plain-language state of the current mapping group, derived from the same checks Review performs. */
	struct FReadiness
	{
		bool bReady = false;
		/** 1 choose channels, 2 pose both rigs, 3 add examples, 4 review. */
		int32 Step = 1;
		FString Message;
		/** Included source channels that never leave neutral in any example; their influence cannot be learned. */
		TArray<FString> UnusedSources;
	};

	explicit FRigMapperPoseAuthoringViewModel(URigMapperDefinitionEditorGraph* InGraph);
	~FRigMapperPoseAuthoringViewModel();

	const FRigMapperPoseAuthoringSession& GetSession() const;
	const FRigMapperAuthoringSide& GetSide(bool bSource) const;
	const FRigMapperAuthoringChannel* FindChannel(bool bSource, const FString& InName) const;
	TSharedRef<FRigMapperPoseAuthoringScene> GetScene() const;
	FBox GetPreviewBounds() const;
	bool IsConfigured() const;
	bool IsDirty() const;
	bool HasProposal() const;
	bool CanCommitProposal() const;
	bool IsShowingMapped() const;
	const FString& GetStatus() const;
	const FString& GetSessionFilename() const;
	const FString& GetProposalSummary() const;
	const FReadiness& GetReadiness() const;
	/** True when the neutral pair differs from the rigs' rest poses. */
	bool HasCustomNeutral() const;
	/** Bumped whenever channel lists or inclusion may have changed; pose-value edits do not bump it. */
	uint32 GetChannelRevision() const;

	/** Replaces the rigs only after both drivers initialize successfully. Starts a new mapping group. */
	bool Configure(const FRigMapperAuthoringRigSettings& InSource, const FRigMapperAuthoringRigSettings& InTarget);
	bool SetChannelValue(bool bSource, const FString& InName, double InValue);
	void SetChannelIncluded(bool bSource, const FString& InName, bool bIncluded);
	bool SetMixerWeight(const FString& InName, double InWeight);
	void SetLabel(const FString& InLabel);
	void SetRule(ERigMapperAuthoringRule InRule);
	bool ResetPose(bool bSource, bool bIncludedOnly);
	bool SetCurrentPoseAsNeutral();
	bool RevertNeutralToRest();
	void ExcludeChannels(bool bSource, const TArray<FString>& InNames);
	bool SampleAnimation(bool bSource, double InTimeSeconds);
	bool FreezeAnimation(bool bSource);

	bool AddExample(const FString& InLabel);
	bool RestoreExample(int32 InIndex);
	bool RemoveExample(int32 InIndex);
	void StartNewMappingGroup();

	bool BuildProposal();
	bool CompareProposal(bool bShowMapped);
	bool CommitProposal(bool bReplaceExistingOutputs);
	void NotifyGraphEdited();

	bool SaveSession(const FString& InFilename);
	bool LoadSession(const FString& InFilename);
	void SetActive(bool bInActive);
	void Shutdown();

	FSimpleMulticastDelegate OnPlacementChanged;

private:
	bool SetError(const FString& InError);
	void MarkEdited(bool bInvalidateProposal);
	/** Dirty without rebuilding readiness when examples already exist (live slider values). */
	void MarkPoseValueEdited();
	void InvalidateProposal();
	void RebuildChannelIndex() const;
	void InvalidateChannelIndex();
	FRigMapperAuthoringChannel* FindChannelMutable(bool bSource, const FString& InName);
	void UpdatePlacement();
	bool RefreshMappedPose();
	uint32 ComputeGraphHash() const;
	bool RestoreSession(FRigMapperPoseAuthoringSession&& InSession);
	static FRigMapperPoseSnapshot MakeSnapshot(const FRigMapperAuthoringSide& InSide, bool bIncludedOnly);
	static bool RestoreSide(const FRigMapperAuthoringSide& InSaved, FRigMapperAuthoringSide& InOutCurrent, FString& OutError);

	TWeakObjectPtr<URigMapperDefinitionEditorGraph> Graph;
	TSharedPtr<FRigMapperPoseAuthoringScene> Scene;
	TUniquePtr<FRigMapperPoseAuthoringDriver> SourceDriver;
	TUniquePtr<FRigMapperPoseAuthoringDriver> TargetDriver;
	TUniquePtr<FRigMapperPoseAuthoringDriver> MappedDriver;
	TStrongObjectPtr<URigMapperDefinition> ProposalDefinition;
	FRigMapperPreviewEvaluator ProposalEvaluator;
	FRigMapperPoseAuthoringSession Session;
	FRigMapperPoseMappingProposal Proposal;
	FString Status;
	FString SessionFilename;
	uint32 ProposalGraphHash = 0;
	bool bDirty = false;
	bool bHasProposal = false;
	bool bShowingMapped = false;
	bool bComparisonValid = false;
	bool bClosed = false;
	FRigMapperPoseSnapshot SourceRestNeutral;
	FRigMapperPoseSnapshot TargetRestNeutral;
	mutable FReadiness CachedReadiness;
	mutable bool bReadinessValid = false;
	mutable bool bCustomNeutralValid = false;
	mutable bool bCachedCustomNeutral = false;

	struct FCaseSensitiveNameKeyFuncs : TDefaultMapKeyFuncs<FString, int32, false>
	{
		static FORCEINLINE bool Matches(KeyInitType A, KeyInitType B)
		{
			return A.Equals(B, ESearchCase::CaseSensitive);
		}
		static FORCEINLINE uint32 GetKeyHash(KeyInitType Key)
		{
			return GetTypeHash(Key);
		}
	};
	using FChannelIndexMap = TMap<FString, int32, FDefaultSetAllocator, FCaseSensitiveNameKeyFuncs>;
	mutable FChannelIndexMap SourceChannelIndex;
	mutable FChannelIndexMap TargetChannelIndex;
	mutable bool bChannelIndexValid = false;
	mutable uint64 LastMissRebuildFrame = MAX_uint64;
	uint32 ChannelRevision = 0;
};

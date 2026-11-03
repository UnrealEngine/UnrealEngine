// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DrawSplineTool.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "AnimGenOfflineDrawSplineTool.generated.h"

class FMenuBuilder;
class ISequencer;
class UAnimGenOfflineGeneratorSection;
class UMovieSceneSequence;

namespace UE::AnimGenOffline
{
	void AddDrawSplineMenuEntry(FMenuBuilder& MenuBuilder, TWeakPtr<ISequencer> Sequencer,
		TWeakObjectPtr<UAnimGenOfflineGeneratorSection> Section);
	bool CanDrawSpline(ISequencer& Sequencer, const UAnimGenOfflineGeneratorSection& Section);
	bool StartDrawSpline(TSharedRef<ISequencer> Sequencer, UAnimGenOfflineGeneratorSection& Section);
}

UCLASS(Transient)
class UAnimGenOfflineDrawSplineTool : public UDrawSplineTool
{
	GENERATED_BODY()

public:
	UAnimGenOfflineDrawSplineTool();

	virtual void Setup() override;
	virtual bool CanAccept() const override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;

	TWeakPtr<ISequencer> Sequencer;
	TWeakObjectPtr<UAnimGenOfflineGeneratorSection> Section;
	FName PreviousMode;
	TWeakObjectPtr<UMovieSceneSequence> Sequence;

private:
	friend class FAnimGenOfflineDrawSplineTest;

	UDrawSplineToolProperties* GetSplineSettings() const;
	TFunction<bool()> ConfirmTargetKeyRemoval;
};

UCLASS(Transient)
class UAnimGenOfflineDrawSplineToolBuilder : public UDrawSplineToolBuilder
{
	GENERATED_BODY()

public:
	virtual USingleSelectionMeshEditingTool* CreateNewTool(const FToolBuilderState& SceneState) const override;

	TWeakPtr<ISequencer> Sequencer;
	TWeakObjectPtr<UAnimGenOfflineGeneratorSection> Section;
	FName PreviousMode;
};

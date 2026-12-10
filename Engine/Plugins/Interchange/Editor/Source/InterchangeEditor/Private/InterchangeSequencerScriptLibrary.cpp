// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeSequencerScriptLibrary.h"

#include "GameFramework/Actor.h"
#include "InterchangeEditorLog.h"
#include "InterchangeGenericAnimationPipeline.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeLevelSequenceFactoryNode.h"
#include "InterchangeManager.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeResult.h"
#include "InterchangeSourceData.h"
#include "LevelSequence.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "ScopedTransaction.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeSequencerScriptLibrary)

#define LOCTEXT_NAMESPACE "InterchangeSequencerScriptLibrary"

bool UInterchangeSequencerScriptLibrary::ImportAnimationIntoLevelSequence(
	ULevelSequence* TargetLevelSequence,
	const FString& Filename,
	const TArray<AActor*>& BindableActors,
	EInterchangeLevelSequenceTrackCollision TrackCollisionHandling,
	bool bAllowCreatingBindings,
	bool bAllowCreatingTracks,
	bool bShowImportDialog
)
{
	if (!TargetLevelSequence || !TargetLevelSequence->GetMovieScene())
	{
		UE_LOGF(LogInterchangeEditor, Error, "Cannot import animation without a valid target level sequence.");
		return false;
	}

	if (TargetLevelSequence->GetMovieScene()->IsReadOnly())
	{
		UE_LOGF(LogInterchangeEditor, Warning, "Cannot import animation into level sequence %ls because it is read only.", *TargetLevelSequence->GetName());
		return false;
	}

	if (!FPaths::FileExists(Filename))
	{
		UE_LOGF(LogInterchangeEditor, Error, "Cannot import animation because the file %ls does not exist.", *Filename);
		return false;
	}

	const UInterchangeProjectSettings* InterchangeProjectSettings = GetDefault<UInterchangeProjectSettings>();
	UClass* GenericPipelineClass = InterchangeProjectSettings->GenericPipelineClass.LoadSynchronous();
	if (!GenericPipelineClass)
	{
		UE_LOGF(LogInterchangeEditor, Error, "Could not load the generic pipeline class needed to import animation into a level sequence.");
		return false;
	}

	// The project setting accepts any pipeline class, but we need the animation pipeline of the generic one
	if (!GenericPipelineClass->IsChildOf<UInterchangeGenericAssetsPipeline>())
	{
		UE_LOGF(LogInterchangeEditor, Error, "Cannot import animation into a level sequence because the generic pipeline class %ls does not derive from UInterchangeGenericAssetsPipeline.", *GenericPipelineClass->GetName());
		return false;
	}

	UInterchangeGenericAssetsPipeline* Pipeline = NewObject<UInterchangeGenericAssetsPipeline>(GetTransientPackage(), GenericPipelineClass);
	if (!Pipeline || !Pipeline->AnimationPipeline)
	{
		UE_LOGF(LogInterchangeEditor, Error, "Could not create the pipeline needed to import animation into a level sequence.");
		return false;
	}
	Pipeline->ClearFlags(EObjectFlags::RF_Standalone | EObjectFlags::RF_Public);

	// OverridePipelines only stores a path, so keep the pipeline alive for the duration of the import
	TStrongObjectPtr<UInterchangeGenericAssetsPipeline> PipelineGuard{Pipeline};

	Pipeline->AnimationPipeline->TargetLevelSequence = TargetLevelSequence;
	Pipeline->AnimationPipeline->TrackCollisionHandling = TrackCollisionHandling;
	Pipeline->AnimationPipeline->bAllowCreatingBindings = bAllowCreatingBindings;
	Pipeline->AnimationPipeline->bAllowCreatingTracks = bAllowCreatingTracks;
	for (const AActor* BindableActor : BindableActors)
	{
		if (BindableActor)
		{
			Pipeline->AnimationPipeline->BindableActors.Add(FSoftObjectPath{BindableActor});
		}
	}

	FImportAssetParameters ImportAssetParameters;
	ImportAssetParameters.bIsAutomated = !bShowImportDialog;
	ImportAssetParameters.OverridePipelines.Add(Pipeline);

	// Turns off everything that is not scene animation, and makes the animation pipeline emit a level sequence factory
	// node even though this is not a scene import
	ImportAssetParameters.PipelineContextOverride = EInterchangePipelineContext::LevelSequenceAnimationImport;

	// The level sequence factory redirects itself onto the target sequence, so nothing is created here. We still need a
	// valid content path because Interchange derives package names from it for every factory node.
	const FString ImportAssetPath = TEXT("/Engine/TempEditor/Interchange/") + FGuid::NewGuid().ToString(EGuidFormats::Base36Encoded);

	UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
	UE::Interchange::FScopedSourceData ScopedSourceData{Filename};

	const FGuid SignatureBeforeImport = TargetLevelSequence->GetMovieScene()->GetSignature();

	// The factory modifies the target sequence itself when it starts writing to it, so all this has to do is group those
	// changes into one entry. Nothing is recorded until then, which is what lets us drop the transaction below
	FScopedTransaction Transaction{LOCTEXT("ImportAnimationTransaction", "Import Animation Into Level Sequence")};
	TargetLevelSequence->Modify();

	UE::Interchange::FAssetImportResultRef ImportResult = InterchangeManager.ImportAssetWithResult(ImportAssetPath, ScopedSourceData.GetSourceData(), ImportAssetParameters);
	ImportResult->WaitUntilDone();

	if (TargetLevelSequence->GetMovieScene()->GetSignature() == SignatureBeforeImport)
	{
		// Don't leave the transaction in the history if it didn't modify the LevelSequence
		Transaction.Cancel();
	}

	// The tracks land on the target sequence rather than on a new asset, so success is measured by the results container
	bool bSuccess = true;
	for (const UInterchangeResult* Result : ImportResult->GetResults()->GetResults())
	{
		if (Result && Result->GetResultType() == EInterchangeResultType::Error)
		{
			UE_LOGF(LogInterchangeEditor, Error, "Failed to import animation into level sequence %ls: %ls", *TargetLevelSequence->GetName(), *Result->GetText().ToString());
			bSuccess = false;
		}
	}

	return bSuccess;
}

#undef LOCTEXT_NAMESPACE

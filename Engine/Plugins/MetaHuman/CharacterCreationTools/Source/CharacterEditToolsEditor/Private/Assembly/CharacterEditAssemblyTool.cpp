// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assembly/CharacterEditAssemblyTool.h"
#include "ContentBrowserDataSubsystem.h"
#include "IContentBrowserDataModule.h"
#include "Internationalization/Internationalization.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Engine/Blueprint.h"
#include "CharacterEditToolsLog.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionEditorPipeline.h"
#include "MetaHumanCollectionPipeline.h"
#include "MetaHumanInstance.h"

#define LOCTEXT_NAMESPACE "CharacterEditAssemblyTool"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditAssemblyTool)

namespace UE::CharacterEditPipelineTools::Private
{
	/**
	 * The pipeline family InCollection's own pipeline belongs to, used to scope the assembly targets offered.
	 *
	 * Returns the first native class at or above the Collection's pipeline, not that pipeline's own class: a
	 * family root is typically Abstract and Blueprintable, so the Collection can only hold a concrete Blueprint
	 * leaf, and scoping to that leaf would exclude the sibling Blueprints this tool exists to run.
	 *
	 * Only as correct as the assumption that the family root is the nearest native ancestor: a native class
	 * between the two would narrow the offered set to that intermediate.
	 */
	static TSubclassOf<UMetaHumanCollectionPipeline> DerivePipelineBaseClass(const UMetaHumanCollection* InCollection)
	{
		if (!IsValid(InCollection))
		{
			return nullptr;
		}

		const UMetaHumanCollectionPipeline* CollectionPipeline = InCollection->GetPipeline();
		if (!IsValid(CollectionPipeline))
		{
			return nullptr;
		}

		UClass* NativeAncestor = CollectionPipeline->GetClass();
		while (NativeAncestor && NativeAncestor->HasAnyClassFlags(CLASS_CompiledFromBlueprint))
		{
			NativeAncestor = NativeAncestor->GetSuperClass();
		}

		return NativeAncestor;
	}
}

void UCharacterEditAssemblyTool::Initialize(const FInitParams& InitParams)
{
	ToolName = InitParams.ToolName;
	AssemblyState = InitParams.InitialState;
	Collection = InitParams.Collection;
	CharacterName = InitParams.CharacterName;

	// Falling back to the tool keeps the tool usable without a host (tests, previews) at the cost of the
	// configured pipelines being session-only, since the tool is Transient.
	StateOwner = InitParams.StateOwner ? InitParams.StateOwner : this;

	// Resolved once: the offered set must stay fixed for the tool's lifetime, so a later change to the
	// Collection's pipeline cannot retroactively invalidate a selection the user has already configured.
	PipelineBaseClass = UE::CharacterEditPipelineTools::Private::DerivePipelineBaseClass(Collection);

	if (!PipelineBaseClass)
	{
		UE_LOGF(LogCharacterEditTools, Warning,
			"Assembly tool could not derive a pipeline base class from the Collection; no assembly targets will be offered.");
	}
}

bool UCharacterEditAssemblyTool::SetSelectedPipelineClass(TSubclassOf<UMetaHumanCollectionPipeline> InClass)
{
	// Null is a valid selection (clears it); anything else must be offerable.
	if (InClass && !IsSelectablePipelineClass(InClass))
	{
		return false;
	}

	// An unchanged selection can still be missing its configured instance, e.g. restored from a host that
	// persisted the selection but not the instance, so this cannot bail out on the class alone: reselecting
	// the same class has to stay a way to repair that.
	const bool bIsAlreadyConfigured = InClass == AssemblyState.SelectedPipelineClass
		&& (!InClass || AssemblyState.PipelinesPerClass.Contains(InClass));
	if (bIsAlreadyConfigured)
	{
		return true;
	}

	Modify();

	AssemblyState.SelectedPipelineClass = InClass;

	if (InClass)
	{
		FindOrCreateConfiguredPipeline(InClass);
	}

	NotifyCommitted();
	return true;
}

void UCharacterEditAssemblyTool::SetAppearanceName(FName InAppearanceName)
{
	if (InAppearanceName == AssemblyState.AppearanceName)
	{
		return;
	}

	Modify();

	AssemblyState.AppearanceName = InAppearanceName;

	NotifyCommitted();
}

void UCharacterEditAssemblyTool::SetBakeMaterials(bool bInBakeMaterials)
{
	if (bInBakeMaterials == AssemblyState.bBakeMaterials)
	{
		return;
	}

	Modify();

	AssemblyState.bBakeMaterials = bInBakeMaterials;

	NotifyCommitted();
}

void UCharacterEditAssemblyTool::SetUnpackFolderPath(const FString& InUnpackFolderPath)
{
	if (InUnpackFolderPath == AssemblyState.UnpackFolderPath)
	{
		return;
	}

	Modify();

	AssemblyState.UnpackFolderPath = InUnpackFolderPath;

	NotifyCommitted();
}

UMetaHumanCollectionPipeline* UCharacterEditAssemblyTool::GetSelectedPipelineInstance() const
{
	if (!AssemblyState.SelectedPipelineClass)
	{
		return nullptr;
	}

	// Deliberately a lookup, not FindOrCreateConfiguredPipeline: a const getter must never create or
	// mutate configured state, only SetSelectedPipelineClass (an explicit user action) does that.
	const TObjectPtr<UMetaHumanCollectionPipeline>* ExistingPipeline = AssemblyState.PipelinesPerClass.Find(AssemblyState.SelectedPipelineClass);
	return ExistingPipeline ? ExistingPipeline->Get() : nullptr;
}

bool UCharacterEditAssemblyTool::IsSelectablePipelineClass(TSubclassOf<UMetaHumanCollectionPipeline> InClass) const
{
	if (!InClass
		|| !PipelineBaseClass
		|| !InClass->IsChildOf(PipelineBaseClass)
		|| InClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return false;
	}

	// Mirrors UMetaHumanCollection::GetDisallowedPipelineClasses: pipelines tagged MetaHumanCreatorOnly are
	// reserved for the MetaHuman Creator and must not be offered as an assembly target here either.
	static const FName MetaHumanCreatorOnlyTag(TEXT("MetaHumanCreatorOnly"));
	if (InClass->HasMetaData(MetaHumanCreatorOnlyTag))
	{
		return false;
	}

	return true;
}

UMetaHumanCollectionPipeline* UCharacterEditAssemblyTool::FindOrCreateConfiguredPipeline(TSubclassOf<UMetaHumanCollectionPipeline> InClass)
{
	// Looked up before validating so a class that has gone stale since it was configured (a Blueprint
	// recompiled mid-session, say) still yields the settings the user already entered, rather than
	// silently discarding them.
	if (TObjectPtr<UMetaHumanCollectionPipeline>* ExistingPipeline = AssemblyState.PipelinesPerClass.Find(InClass))
	{
		return *ExistingPipeline;
	}

	if (!IsSelectablePipelineClass(InClass))
	{
		return nullptr;
	}

	// Outered to StateOwner rather than the tool so the instance is durable from birth: the details panel
	// edits it directly, without routing through this tool, so there is no commit hook that could copy a
	// tool-owned instance's settings across to the host afterwards.
	UMetaHumanCollectionPipeline* NewPipeline = NewObject<UMetaHumanCollectionPipeline>(StateOwner, InClass, NAME_None, RF_Transactional);
	AssemblyState.PipelinesPerClass.Add(InClass, NewPipeline);
	return NewPipeline;
}

bool UCharacterEditAssemblyTool::CanRunPipeline(FText& OutFailureReason) const
{
	if (bIsRunningPipeline)
	{
		OutFailureReason = LOCTEXT("RunFailed_AlreadyRunning", "An assembly is already in progress.");
		return false;
	}

	if (!IsValid(Collection))
	{
		OutFailureReason = LOCTEXT("RunFailed_NoCollection", "This character has no Collection to assemble.");
		return false;
	}

	const UMetaHumanCollectionPipeline* SelectedPipeline = GetSelectedPipelineInstance();
	if (!IsValid(SelectedPipeline))
	{
		OutFailureReason = LOCTEXT("RunFailed_NoPipeline", "Select a pipeline to assemble with.");
		return false;
	}

	// Only the editor pipeline can build; a runtime-only pipeline has nothing to run here.
	const UMetaHumanCollectionEditorPipeline* EditorPipeline = SelectedPipeline->GetEditorPipeline();
	if (!IsValid(EditorPipeline))
	{
		OutFailureReason = LOCTEXT("RunFailed_NoEditorPipeline", "The selected pipeline has no editor pipeline and cannot assemble.");
		return false;
	}

	if (!EditorPipeline->CanBuild())
	{
		OutFailureReason = LOCTEXT("RunFailed_PipelineCannotBuild", "The selected pipeline is not configured correctly to assemble.");
		return false;
	}

	OutFailureReason = FText::GetEmpty();
	return true;
}

FString UCharacterEditAssemblyTool::ResolveUnpackFolderPath(const FString& InFolderPath)
{
	if (InFolderPath.IsEmpty())
	{
		return InFolderPath;
	}

	constexpr int32 AllPrefixLen = 4; // Length of "/All"

	// Guard before virtual-path conversion: TryConvertVirtualPath builds FNames from path prefixes,
	// which hits a fatal check if a path exceeds NAME_SIZE. Let IsValidUnpackRoot reject overlong paths cleanly.
	if (InFolderPath.Len() + AllPrefixLen < NAME_SIZE)
	{
		if (IContentBrowserDataModule* ContentBrowserDataModule = IContentBrowserDataModule::GetPtr())
		{
			if (UContentBrowserDataSubsystem* ContentBrowserData = ContentBrowserDataModule->GetSubsystem())
			{
				FString InternalPath;
				if (ContentBrowserData->TryConvertVirtualPath(InFolderPath, InternalPath) == EContentBrowserPathType::Internal)
				{
					return InternalPath;
				}

				if (InFolderPath.StartsWith(TEXT("/All/")))
				{
					// Handle retained "/All/..." paths when the Content Browser's Show All Folder setting is disabled.
					const FStringView WithoutAllPrefix = FStringView(InFolderPath).RightChop(AllPrefixLen);
					if (ContentBrowserData->TryConvertVirtualPath(WithoutAllPrefix, InternalPath) == EContentBrowserPathType::Internal)
					{
						return InternalPath;
					}
				}
				else if (InFolderPath.StartsWith(TEXT("/")))
				{
					// Only try prepending "/All" when the path is not already under a mounted root,
					// so an explicit internal path is never shadowed by a virtual folder of the same name.
					const bool bWithoutSlashes = false;
					const FName MountPoint = FPackageName::GetPackageMountPoint(InFolderPath, bWithoutSlashes);
					if (!FPackageName::MountPointExists(MountPoint.ToString()))
					{
						// UEFN Content Browser pickers can omit the leading "/All" virtual root (e.g. "/<Owner>/<Project>/...").
						const FString AllPrefixedVirtualPath = TEXT("/All") + InFolderPath;
						if (ContentBrowserData->TryConvertVirtualPath(AllPrefixedVirtualPath, InternalPath) == EContentBrowserPathType::Internal)
						{
							return InternalPath;
						}
					}
				}
			}
		}
	}

	return InFolderPath;
}

bool UCharacterEditAssemblyTool::IsValidUnpackRoot(EMetaHumanCharacterUnpackPathMode InMode, const FString& InFolderPath, FText& OutFailureReason)
{
	// The run always builds its Collection in the transient package (see RunPipeline), so a mode that resolves
	// relative to the Collection's own location has nothing meaningful to resolve against -- it would land
	// under /Engine/Transient regardless of InFolderPath, which is exactly the bug this validation exists to
	// catch. Only lift this once the scratch Collection can be outered somewhere durable.
	if (InMode != EMetaHumanCharacterUnpackPathMode::Absolute)
	{
		OutFailureReason = LOCTEXT("UnpackRootFailed_UnsupportedMode", "Only the Absolute unpack path mode is supported when running a pipeline through this tool.");
		return false;
	}

	if (InFolderPath.IsEmpty())
	{
		OutFailureReason = LOCTEXT("UnpackRootFailed_Empty", "Choose a destination folder for the assembled assets.");
		return false;
	}

	const FString ResolvedFolderPath = ResolveUnpackFolderPath(InFolderPath);

	if (ResolvedFolderPath.Len() >= NAME_SIZE)
	{
		OutFailureReason = FText::Format(
			LOCTEXT("UnpackRootFailed_TooLong", "'{0}' is too long to be a valid content folder path."),
			FText::FromString(InFolderPath));
		return false;
	}

	// Checked ahead of IsValidLongPackageName because a syntactically valid path can still name a root that
	// was never mounted, which only fails later when the packages are saved.
	const bool bWithoutSlashes = false;
	const FName MountPoint = FPackageName::GetPackageMountPoint(ResolvedFolderPath, bWithoutSlashes);
	if (!FPackageName::MountPointExists(MountPoint.ToString()))
	{
		OutFailureReason = FText::Format(
			LOCTEXT("UnpackRootFailed_NoMountPoint", "'{0}' is not a content folder. Choose one under a mounted content root, such as your project's or a plugin's content folder."),
			FText::FromString(InFolderPath));
		return false;
	}

	// Read-only roots excluded: /Engine and friends parse as valid package names but must not be written to,
	// and they are exactly where an unset destination would otherwise send the assets.
	const bool bIncludeReadOnlyRoots = false;
	FText InvalidPathReason;
	if (!FPackageName::IsValidLongPackageName(ResolvedFolderPath, bIncludeReadOnlyRoots, &InvalidPathReason))
	{
		OutFailureReason = FText::Format(
			LOCTEXT("UnpackRootFailed_InvalidPackageName", "'{0}' cannot be written to: {1}"),
			FText::FromString(ResolvedFolderPath),
			InvalidPathReason);
		return false;
	}

	OutFailureReason = FText::GetEmpty();
	return true;
}

void UCharacterEditAssemblyTool::RunPipeline(const FRunPipelineParams& Params, const FOnRunPipelineComplete& OnComplete)
{
	FText FailureReason;
	if (!CanRunPipeline(FailureReason))
	{
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	const FString ResolvedUnpackFolderPath = Params.bUnpackAssets ? ResolveUnpackFolderPath(Params.UnpackFolderPath) : Params.UnpackFolderPath;

	// Only meaningful when the assets are being written out; a preview run never resolves an unpack folder.
	if (Params.bUnpackAssets && !IsValidUnpackRoot(Params.UnpackPathMode, ResolvedUnpackFolderPath, FailureReason))
	{
		UE_LOGF(LogCharacterEditTools, Error, "RunPipeline: %ls", *FailureReason.ToString());
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	const FString& EffectiveCharacterName = Params.CharacterNameOverride.IsEmpty() ? CharacterName : Params.CharacterNameOverride;

	// Scratch copy: built and assembled in place of the character's own Collection, so neither the authored
	// Collection nor the pipeline instance the user is configuring is touched by the run. Outered to the
	// transient package because it is discarded once the run completes.
	UMetaHumanCollection* RunCollection = DuplicateObject(Collection, GetTransientPackage());
	if (!IsValid(RunCollection))
	{
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	// Keep the scratch Collection alive through the tool while the pipeline runs.
	bIsRunningPipeline = true;
	RunningCollection = RunCollection;

	// Rooted here for the same reason, and on the caller's behalf: Params is a plain struct on their stack, so
	// until this copy exists the UObjects inside their build input are invisible to the collector too.
	RunningBuildInput = Params.BuildInput;

	// Set unconditionally, even for a preview run, so the copy never inherits a stale destination from a
	// previous run or from the character's own Collection. IsValidUnpackRoot above has already confirmed
	// Params.UnpackPathMode is Absolute when unpacking; for a preview run (bUnpackAssets false) the value is
	// never read, so whatever Params carries is harmless.
	RunCollection->UnpackPathMode = Params.UnpackPathMode;
	RunCollection->UnpackFolderPath = ResolvedUnpackFolderPath / EffectiveCharacterName;

	// The copy has to own its pipeline too: SetPipeline stores the instance directly, and handing it the
	// one the user is still editing would let the build mutate the configured settings.
	UMetaHumanCollectionPipeline* RunPipelineInstance = DuplicateObject<UMetaHumanCollectionPipeline>(GetSelectedPipelineInstance(), RunCollection);
	RunCollection->SetPipeline(RunPipelineInstance);

	UMetaHumanCollectionEditorPipeline* RunEditorPipeline = RunPipelineInstance ? RunPipelineInstance->GetMutableEditorPipeline() : nullptr;
	if (!IsValid(RunEditorPipeline)
		|| RunningCollection != RunCollection
		|| !RunEditorPipeline->BeginCharacterEditorAssemble(RunCollection, EffectiveCharacterName))
	{
		if (RunningCollection == RunCollection)
		{
			FinishRun();
		}
		OnComplete.ExecuteIfBound(EMetaHumanBuildStatus::Failed);
		return;
	}

	// Written before the build, matching the MetaHuman Character build order: the asset has to exist for the
	// build's generated assets to be able to reference it, and it is populated with the assembly result after
	// the instance has been assembled. Only for a run that is writing assets out -- a preview run assembles
	// into memory and must not create a Blueprint asset as a side effect.
	//
	// A failure here does not stop the run: the meshes and materials are still worth producing, and the
	// pipeline has logged why the Blueprint could not be written.
	TStrongObjectPtr<UBlueprint> GeneratedBlueprint;
	if (Params.bUnpackAssets && RunningCollection == RunCollection)
	{
		UMetaHumanCollectionEditorPipeline::FWriteBlueprintSettings WriteBlueprintSettings;
		WriteBlueprintSettings.BlueprintPath = RunCollection->GetUnpackFolder() / FString::Printf(TEXT("BP_%s"), *EffectiveCharacterName);

		GeneratedBlueprint = TStrongObjectPtr<UBlueprint>(RunEditorPipeline->WriteActorBlueprint(WriteBlueprintSettings));
	}

	// bIsRunningPipeline/RunningCollection are already set, above; this is the point the run is actually
	// committed to, so this is where the host/UI is told about it.
	NotifyChanged();

	// Weak capture: the build is allowed to complete after the tool has been shut down, and the completion
	// path touches tool state. Build calls ValidateCollection itself, so there is no separate call here.
	const bool bUnpackAssets = Params.bUnpackAssets;
	TWeakObjectPtr<UCharacterEditAssemblyTool> WeakThis(this);
	TWeakObjectPtr<UMetaHumanCollection> WeakRunCollection(RunCollection);

	// PinnedToEmpty rather than Unpinned so a slot with nothing selected is pinned empty instead of being left
	// open, matching every MetaHuman Character assembly path. Requires the pipeline to have been set above.
	//
	// Left empty when the caller didn't ask for it: Build then falls back to its own default of building
	// every item in every slot, which is correct for a caller that wants a Collection an Instance can later
	// pick from rather than one baked character.
	const TArray<FMetaHumanPinnedSlotSelection> PinnedSlotSelections = Params.bPinCharacterSelections
		? RunCollection->GetDefaultInstance()->ToPinnedSlotSelections(EMetaHumanUnusedSlotBehavior::PinnedToEmpty)
		: TArray<FMetaHumanPinnedSlotSelection>();

	// The Blueprint is captured strongly: compiling one triggers garbage collection, and nothing else holds a
	// reference to the newly written asset until the completion below hands it back to the pipeline.
	const UMetaHumanCollection::FOnBuildComplete OnBuildComplete =
		UMetaHumanCollection::FOnBuildComplete::CreateLambda(
			[WeakThis, WeakRunCollection, bUnpackAssets, GeneratedBlueprint, OnComplete](EMetaHumanBuildStatus BuildStatus)
			{
				UMetaHumanCollection* CompletedCollection = WeakRunCollection.Get();
				UCharacterEditAssemblyTool* Tool = WeakThis.Get();
				if (!Tool || !CompletedCollection || Tool->RunningCollection != CompletedCollection)
				{
					BuildStatus = EMetaHumanBuildStatus::Failed;
				}
				if (Tool && IsValid(CompletedCollection) && BuildStatus == EMetaHumanBuildStatus::Succeeded)
				{
					// Assembly produces the per-instance result: the item assembly outputs, plus the dynamic
					// material instances ProcessAssemblyParameters creates for the instance's parameter
					// overrides. Those objects are owned by the Instance and live only in memory.
					UMetaHumanInstance* CompletedInstance = CompletedCollection->GetMutableDefaultInstance();
					// Assembly is synchronous, propagate its actual result rather than just the build's.
					BuildStatus = EMetaHumanBuildStatus::Failed;
					CompletedInstance->Assemble(FMetaHumanCharacterAssembledNative::CreateLambda(
						[&BuildStatus](EMetaHumanCharacterAssemblyResult Result)
						{
							BuildStatus = Result == EMetaHumanCharacterAssemblyResult::Succeeded
								? EMetaHumanBuildStatus::Succeeded : EMetaHumanBuildStatus::Failed;
						}));

					// Writes the assembly-generated assets out and, for the dynamic material instances among
					// them, retargets the assembly output at saveable copies. Must run between Assemble and
					// UpdateActorBlueprint: Assemble is what produces the objects, and the Blueprint reads the
					// assembly output afterwards -- unpack later and the Blueprint keeps pointing at the dynamic
					// instances, which cannot be saved and come back as no material at all.
					if (bUnpackAssets && BuildStatus == EMetaHumanBuildStatus::Succeeded
						&& Tool->RunningCollection == CompletedCollection)
					{
						if (!CompletedInstance->TryUnpack(CompletedCollection->GetUnpackFolder())
							|| Tool->RunningCollection != CompletedCollection)
						{
							BuildStatus = EMetaHumanBuildStatus::Failed;
						}
					}

					// Populates the Blueprint written before the build with the assembly result. Deliberately after
					// Assemble, which is what produces the meshes being assigned. The package is left dirty for the
					// user to save, as the unpacked assets are.
					if (UBlueprint* BlueprintToUpdate = GeneratedBlueprint.Get(); BlueprintToUpdate
						&& BuildStatus == EMetaHumanBuildStatus::Succeeded && Tool->RunningCollection == CompletedCollection)
					{
						if (UMetaHumanCollectionPipeline* BuiltPipeline = CompletedCollection->GetMutablePipeline())
						{
							if (UMetaHumanCollectionEditorPipeline* BuiltEditorPipeline = BuiltPipeline->GetMutableEditorPipeline())
							{
								BuiltEditorPipeline->UpdateActorBlueprint(CompletedCollection->GetDefaultInstance(), BlueprintToUpdate);
							}
						}
					}
				}

				if (!Tool || Tool->RunningCollection != CompletedCollection)
				{
					BuildStatus = EMetaHumanBuildStatus::Failed;
				}

				if (IsValid(CompletedCollection))
				{
					if (UMetaHumanCollectionPipeline* CompletedPipeline = CompletedCollection->GetMutablePipeline())
					{
						if (UMetaHumanCollectionEditorPipeline* CompletedEditorPipeline = CompletedPipeline->GetMutableEditorPipeline())
						{
							CompletedEditorPipeline->EndCharacterEditorAssemble(CompletedCollection);
						}
					}
				}

				if (Tool && CompletedCollection && Tool->RunningCollection == CompletedCollection)
				{
					Tool->FinishRun();
				}

				OnComplete.ExecuteIfBound(BuildStatus);
			});

	// Build is synchronous, but clears instance assembly output AFTER invoking its callback.
	// Continue only after it returns, otherwise that invalidation discards the completed assembly.
	EMetaHumanBuildStatus BuildStatus = EMetaHumanBuildStatus::Failed;
	if (RunningCollection == RunCollection)
	{
		RunCollection->Build(RunningBuildInput, UMetaHumanCollection::FOnBuildComplete::CreateLambda(
			[&BuildStatus](EMetaHumanBuildStatus Status)
			{
				BuildStatus = Status;
			}), PinnedSlotSelections);
	}

	// Unpack before assembling, matching the MetaHuman Character build. UnpackAssets moves the
	// build output, including the meshes and textures under ItemBuiltData, into their own packages,
	// so assembly then reads assets already at their final location.
	// Unlike Build, unpack may be asynchronous. Continue when its delegate reports completion.
	if (bUnpackAssets && BuildStatus == EMetaHumanBuildStatus::Succeeded && RunningCollection == RunCollection)
	{
		RunCollection->UnpackAssets(FOnMetaHumanCharacterAssetsUnpacked::CreateLambda(
			[OnBuildComplete](EMetaHumanCharacterAssetsUnpackResult Result)
			{
				OnBuildComplete.Execute(Result == EMetaHumanCharacterAssetsUnpackResult::Succeeded
					? EMetaHumanBuildStatus::Succeeded : EMetaHumanBuildStatus::Failed);
			}));
	}
	else
	{
		OnBuildComplete.Execute(BuildStatus);
	}
}

void UCharacterEditAssemblyTool::FinishRun()
{
	bIsRunningPipeline = false;

	// Drops the last reference to the scratch Collection, leaving it to GC.
	RunningCollection = nullptr;

	// Likewise for the build input: the build has read it, and whatever it produced owns its own copies.
	RunningBuildInput.Reset();

	// OnChanged only: a run produces assets, it does not change any state the host has to persist.
	NotifyChanged();
}

void UCharacterEditAssemblyTool::Shutdown()
{
	// Abandon the run and release the scratch Collection. Pending weak callbacks may no longer run.
	bIsRunningPipeline = false;
	RunningCollection = nullptr;
	RunningBuildInput.Reset();

	Super::Shutdown();
}

void UCharacterEditAssemblyTool::SetState(const FCharacterEditAssemblyToolState& InState)
{
	AssemblyState = InState;
	NotifyChanged();
}

void UCharacterEditAssemblyTool::ReconcileAfterUndo()
{
	// Selection and the configured-pipeline map are the tool's entire state, and every mutation is
	// preceded by Modify(), so undo has already restored both. There is no external preview/host object
	// to re-sync here, unlike the wardrobe tool's Collection.
	//
	// A host mirroring this state onto its own asset does not change that, provided it enrols the asset in
	// the same transaction: the configured pipelines are outered to StateOwner, so undo restores the tool's
	// references and the asset's in one step, and their properties are never copied in the first place.
	//
	// The panel still caches the selection, so it is told.
	NotifyChanged();
}

#undef LOCTEXT_NAMESPACE

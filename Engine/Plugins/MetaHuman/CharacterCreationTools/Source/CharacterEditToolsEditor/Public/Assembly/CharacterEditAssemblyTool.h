// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "StructUtils/InstancedStruct.h"
#include "Tools/CharacterEditToolBase.h"
#include "Assembly/CharacterEditAssemblyToolState.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCollection.h"

#include "CharacterEditAssemblyTool.generated.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class UMetaHumanCollection;
class UMetaHumanCollectionPipeline;

/**
 * Editor state-tool for configuring and selecting the pipeline used to assemble a character for a particular
 * purpose (e.g. a production export), independent of the pipeline its Collection is authored with.
 *
 * Rather than a closed enum of purposes, the host offers any concrete subclass of a derived base class and the
 * tool keeps one configured instance per class ever selected. Framework-agnostic: no Slate or Interactive-Tools
 * state, so it can be driven by a widget or exercised directly in tests.
 */
UCLASS(MinimalAPI)
class UCharacterEditAssemblyTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	struct FInitParams
	{
		/**
		 * Outer for the pipeline instances this tool configures, normally the host's saved asset.
		 *
		 * The tool is Transient, so anything outered to it is unsaveable. Configured pipelines are edited in
		 * place through the details panel, bypassing the tool, so they must be durable from birth rather than
		 * copied across on commit. Falls back to the tool when null, making settings session-only.
		 */
		TObjectPtr<UObject> StateOwner;

		/**
		 * Previously configured pipelines and selection to restore. May be empty.
		 *
		 * References to StateOwner's own instances, not copies: the tool and host address the same objects.
		 */
		FCharacterEditAssemblyToolState InitialState;

		/** The character's authored Collection, whose contents RunPipeline assembles. Never mutated. */
		TObjectPtr<UMetaHumanCollection> Collection;

		/** Character name, passed to the pipeline's BeginCharacterEditorAssemble. */
		FString CharacterName;

		FName ToolName;
	};
	UE_API void Initialize(const FInitParams& InitParams);

	/**
	 * Root class assembly targets must derive from. Derived at Initialize from the Collection's own pipeline
	 * and read-only thereafter; see DerivePipelineBaseClass.
	 *
	 * Public because the class picker needs the runtime value: a TSubclassOf property filters on its
	 * compile-time template argument, so a picker scoped to this must be handed it explicitly.
	 */
	UPROPERTY()
	TSubclassOf<UMetaHumanCollectionPipeline> PipelineBaseClass;

	/**
	 * Character name passed to BeginCharacterEditorAssemble, and the default a host's name-override UI seeds
	 * itself from. Set at Initialize and read-only thereafter.
	 */
	UPROPERTY()
	FString CharacterName;

	/**
	 * Configured pipelines and current selection, for the host to persist on commit.
	 *
	 * Write the selection only through SetSelectedPipelineClass: assigning it directly bypasses the
	 * offerable-class check, instance creation and the undo transaction.
	 */
	UPROPERTY()
	FCharacterEditAssemblyToolState AssemblyState;

	/**
	 * Selects which pipeline class is being configured, creating its instance on first selection. Pass null to
	 * clear; the class keeps its settings for when it is reselected.
	 *
	 * Returns false (no-op) if InClass is set but isn't a concrete subclass of PipelineBaseClass.
	 */
	UE_API bool SetSelectedPipelineClass(TSubclassOf<UMetaHumanCollectionPipeline> InClass);

	/** The configured pipeline instance for the current selection, or null if nothing is selected. */
	UE_API UMetaHumanCollectionPipeline* GetSelectedPipelineInstance() const;

	/**
	 * Replaces the state with one the host holds, such as its asset's after something else edited the asset, as undo
	 * restores it, and broadcasts OnChanged. The pipelines it refers to must already be outered to the state owner.
	 * Records no transaction and broadcasts no commit.
	 */
	UE_API void SetState(const FCharacterEditAssemblyToolState& InState);

	/**
	 * Sets the apperance to be used when assembling the character.
	 */
	UE_API void SetAppearanceName(FName InAppearanceName);

	/** Sets whether to assemble with baked materials, for an appearance that supports baking. */
	UE_API void SetBakeMaterials(bool bInBakeMaterials);

	/** Sets the root content folder assembled assets are written under. Persisted on the character asset. */
	UE_API void SetUnpackFolderPath(const FString& InUnpackFolderPath);

	DECLARE_DELEGATE_OneParam(FOnRunPipelineComplete, EMetaHumanBuildStatus /* Status */);

	/**
	 * Resolves a Content Browser virtual folder path (such as UEFN's /<Owner>/<Project>/...) to its
	 * internal mounted package path. Paths that already name a mounted root or cannot be converted are
	 * returned unchanged.
	 */
	static UE_API FString ResolveUnpackFolderPath(const FString& InFolderPath);

	/**
	 * Whether InFolderPath can be written to under InMode, with a user-facing reason when it cannot.
	 *
	 * Static because the answer depends only on the arguments: a caller wanting to report the problem before
	 * starting a run can ask without constructing a tool.
	 */
	static UE_API bool IsValidUnpackRoot(EMetaHumanCharacterUnpackPathMode InMode, const FString& InFolderPath, FText& OutFailureReason);

	/**
	 * Whether RunPipeline can currently be started, with a user-facing reason when it cannot.
	 *
	 * Consults the pipeline's own CanBuild(), so cache the result against OnChanged rather than polling it
	 * from a Slate attribute getter every frame.
	 */
	UE_API bool CanRunPipeline(FText& OutFailureReason) const;

	struct FRunPipelineParams
	{
		/** Pipeline-specific build input, typically a struct deriving FMetaHumanBuildInputBase. */
		FInstancedStruct BuildInput;

		/**
		 * Whether to restrict the build to what the character's default Instance has selected.
		 *
		 * Left clear, Build produces every item in every slot, which is what a caller wanting a Collection an
		 * Instance can later pick from needs. Set it when baking one specific character instead.
		 */
		bool bPinCharacterSelections = false;

		/** Whether to unpack the built assets into their own packages (i.e. write them to the Content Browser). */
		bool bUnpackAssets = true;

		/**
		 * How UnpackFolderPath is interpreted. Today only Absolute works: the run builds a throwaway Collection
		 * in the transient package, so the relative modes would resolve against /Engine/Transient regardless of
		 * the path supplied. IsValidUnpackRoot rejects them until that Collection is outered somewhere durable.
		 */
		EMetaHumanCharacterUnpackPathMode UnpackPathMode = EMetaHumanCharacterUnpackPathMode::Absolute;

		/**
		 * Content folder the assembled assets are written to, as a long package path such as /Game/MetaHumans.
		 * The character's name is appended, so assets land in <UnpackFolderPath>/<CharacterName>.
		 *
		 * Required when bUnpackAssets is set. No fallback for an empty path by design; see UnpackPathMode.
		 */
		FString UnpackFolderPath;

		/**
		 * Name the assembled assets and their folder are named after. Empty uses the tool's own CharacterName.
		 *
		 * Per-run rather than tool state so a caller can assemble the same character under a different name
		 * without disturbing the name every other caller gets.
		 */
		FString CharacterNameOverride;
	};

	/**
	 * Assembles the character through the selected pipeline rather than the one the Collection is authored with.
	 *
	 * UMetaHumanCollection::Build always builds through the Collection's own Pipeline, so running a different
	 * one means building a throwaway copy carrying a copy of the selected pipeline. This is what the pipeline's
	 * Begin/EndCharacterEditorAssemble hooks are specified against, and leaves the authored Collection untouched.
	 *
	 * Asynchronous in shape even though current pipelines complete inline: OnComplete may fire after this
	 * returns. No-op (OnComplete fires Failed) if CanRunPipeline is false.
	 */
	UE_API void RunPipeline(const FRunPipelineParams& Params, const FOnRunPipelineComplete& OnComplete);

	/** Whether a RunPipeline call is still in flight. Read-only to callers; RunPipeline and FinishRun own it. */
	UPROPERTY(Transient, NonTransactional)
	bool bIsRunningPipeline = false;

	//~Begin UCharacterEditToolBase interface
	/** Abandons any in-flight run: its Collection copy is host-owned scratch that must not outlive the session. */
	UE_API virtual void Shutdown() override;
	//~End UCharacterEditToolBase interface

protected:
	//~Begin UCharacterEditToolBase interface
	virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

private:
	/**
	 * Whether InClass can be offered as an assembly target: a concrete, current subclass of PipelineBaseClass.
	 * Single source of truth for "offerable", shared by enumeration, selection and instancing.
	 */
	bool IsSelectablePipelineClass(TSubclassOf<UMetaHumanCollectionPipeline> InClass) const;

	/** Returns the existing configured instance for InClass, or creates and stores one. Null on an invalid class. */
	UMetaHumanCollectionPipeline* FindOrCreateConfiguredPipeline(TSubclassOf<UMetaHumanCollectionPipeline> InClass);

	/** Clears the in-flight run state and releases the scratch Collection. */
	void FinishRun();

	/** Outer for configured pipeline instances; see FInitParams::StateOwner. */
	UPROPERTY()
	TObjectPtr<UObject> StateOwner;

	/** The character's authored Collection. Read to seed run copies; never mutated. */
	UPROPERTY()
	TObjectPtr<UMetaHumanCollection> Collection;

	/**
	 * The throwaway Collection copy the in-flight run is building, kept referenced so it survives GC until the
	 * build completes. Null when no run is in flight.
	 */
	UPROPERTY(Transient, NonTransactional)
	TObjectPtr<UMetaHumanCollection> RunningCollection;

	/**
	 * The in-flight run's copy of FRunPipelineParams::BuildInput, kept referenced for the same reason as
	 * RunningCollection. Empty when no run is in flight.
	 */
	UPROPERTY(Transient, NonTransactional)
	FInstancedStruct RunningBuildInput;
};

#undef UE_API

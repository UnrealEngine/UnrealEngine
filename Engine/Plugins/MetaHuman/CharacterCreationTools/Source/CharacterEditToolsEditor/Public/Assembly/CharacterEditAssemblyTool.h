// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Templates/SubclassOf.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/CharacterEditToolBase.h"
#include "Assembly/CharacterEditAssemblyToolState.h"
#include "MetaHumanCharacterEditorPipeline.h"
#include "MetaHumanCollection.h"

#include "CharacterEditAssemblyTool.generated.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class UMetaHumanCollection;
class UMetaHumanCollectionPipeline;

/** What one assembly run produced. */
USTRUCT(BlueprintType)
struct FCharacterAssemblyResult
{
	GENERATED_BODY()

	/** Whether the run assembled the character and wrote its assets. */
	UPROPERTY(BlueprintReadOnly, Category = "CharacterEdit|Assembly")
	bool bSucceeded = false;

	/** Why the run failed, or what it could not do as asked. Empty when everything went as asked. */
	UPROPERTY(BlueprintReadOnly, Category = "CharacterEdit|Assembly")
	TArray<FString> Errors;

	/**
	 * The content folder the run wrote to, <Destination>/<Name>, with Destination resolved by ResolveUnpackFolderPath.
	 * Empty when the run was refused before it started.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CharacterEdit|Assembly")
	FString Folder;

	/** Object path of the character's Blueprint, BP_<Name>, in Folder; empty unless the run succeeded and wrote it. */
	UPROPERTY(BlueprintReadOnly, Category = "CharacterEdit|Assembly")
	FString Blueprint;

	/**
	 * Object paths of the assets the run wrote to Folder, new or overwritten, the Blueprint included, sorted; empty unless the
	 * run succeeded. Assets already in Folder that the run did not write are not listed. The run saves none of them.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "CharacterEdit|Assembly")
	TArray<FString> Assets;
};

/** Async result of an assembly run started from a script; awaiting it gives the run's FCharacterAssemblyResult. */
UCLASS(BlueprintType, MinimalAPI)
class UCharacterAssemblyAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completes the result with InValue. */
	UFUNCTION(BlueprintCallable, Category = "CharacterEdit|Assembly")
	bool SetValue(const FCharacterAssemblyResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FCharacterAssemblyResult(InValue), Value);
	}

	/** What the run produced. */
	UPROPERTY(BlueprintReadOnly, Category = "CharacterEdit|Assembly")
	FCharacterAssemblyResult Value;
};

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
	/** An appearance the host's build input can be made for. */
	struct FAppearanceOption
	{
		/** Identifies the appearance; this is what the host's MakeBuildInput is asked for. */
		FName Key;

		/** Name shown for the appearance. */
		FText DisplayName;

		/** Whether the appearance's materials can be baked. */
		bool bSupportsBaking = false;
	};

	/** What one run asks the host's build input for. */
	struct FBuildInputRequest
	{
		/** One of the host's appearance keys, or NAME_None for the host's own default. */
		FName AppearanceKey;

		/** Assemble with the appearance's materials baked. Only set for an appearance that supports baking. */
		bool bBakeMaterials = false;
	};

	/** The appearances the host can make a build input for. */
	DECLARE_DELEGATE_RetVal(TArray<FAppearanceOption>, FGetAppearanceOptionsDelegate);

	/** Makes the build input for one run; leaves it unset and gives a user-facing reason when it cannot. */
	DECLARE_DELEGATE_RetVal_TwoParams(FInstancedStruct, FMakeBuildInputDelegate, const FBuildInputRequest& /*Request*/, FText& /*OutFailureReason*/);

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

		/** Character name, which GetDefaultCharacterName falls back to when the tool edits no asset. */
		FString CharacterName;

		FName ToolName;

		/** The appearances RunAssembly and SetOptions offer. Unbound offers none, and any appearance is accepted. */
		FGetAppearanceOptionsDelegate GetAppearanceOptions;

		/** Makes RunAssembly's build input. Unbound runs with an empty build input. */
		FMakeBuildInputDelegate MakeBuildInput;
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
	 * Character name given at Initialize, and read-only thereafter. GetDefaultCharacterName falls back to it when the
	 * tool edits no asset.
	 */
	UPROPERTY()
	FString CharacterName;

	/**
	 * The name a run uses when none is given: the edited asset's name as it is now, so that it follows a rename, or
	 * CharacterName when the tool edits no asset. A host's name-override UI seeds itself from it.
	 */
	UE_API FString GetDefaultCharacterName() const;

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
	 * Engine content is refused: /Engine and the content folders of plugins that ship with the engine.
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
		 * Name the assembled assets and their folder are named after. Empty uses GetDefaultCharacterName.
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

	struct FRunAssemblyParams
	{
		/**
		 * Content folder the assets are written to, as a long package path such as /Game/MetaHumans. They land in
		 * <Destination>/<Name>. Required: IsValidUnpackRoot must accept it.
		 */
		FString Destination;

		/** Name the assets and their folder are named after. Empty uses GetDefaultCharacterName. */
		FString Name;

		/**
		 * The appearance for this run only, one of the host's appearance keys; the stored appearance option is left as it
		 * is. NAME_None uses the stored option. Ignored when BuildInput is set: the caller made it for an appearance.
		 */
		FName AppearanceKey;

		/**
		 * A build input the caller made itself, such as a panel from the UCharacterEditAssemblyBuildInputAPI its host
		 * published. Unset asks the host's MakeBuildInput.
		 */
		TOptional<FInstancedStruct> BuildInput;

		/** Why the caller could not make BuildInput, as UCharacterEditAssemblyBuildInputAPI gave it. Non-empty refuses the run with it. */
		FText BuildInputFailureReason;
	};

	DECLARE_DELEGATE_OneParam(FOnRunAssemblyComplete, const FCharacterAssemblyResult& /*Result*/);

	/**
	 * Assembles the one character the tool edits, as the host's assembly panel does: with the stored options, the
	 * items its Instance selected, and its assets written, unsaved, to <Destination>/<Name>. Records no transaction and
	 * does not itself change the character, though the host's MakeBuildInput may change it.
	 *
	 * Refused when the build input cannot be made with a reason, from the caller or from the host's MakeBuildInput:
	 * the pipeline is not run without it.
	 *
	 * OnComplete fires when the run ends, possibly after this returns, with the reasons when the run fails or is refused.
	 * A run that Shutdown abandons may not report.
	 */
	UE_API void RunAssembly(const FRunAssemblyParams& Params, const FOnRunAssemblyComplete& OnComplete);

	/** Whether a RunPipeline call is still in flight. Read-only to callers; RunPipeline and FinishRun own it. */
	UPROPERTY(Transient, NonTransactional)
	bool bIsRunningPipeline = false;

	//~Scripting
	//
	// The options are the pipeline class, the appearance and whether to bake materials, which the asset stores and the panel
	// shows. They are read and set as a property bag; a run takes its destination and name as arguments, and may take an
	// appearance for that run alone.

	/**
	 * For scripts: the stored options, typed, as fields pipeline_class (a class from GetPipelineClasses), appearance (a
	 * name from GetAppearanceNames) and bake_materials. values.get_property_metadata(name, "ToolTip") describes each.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Assembly")
	UE_API FInstancedPropertyBag GetOptions() const;

	/**
	 * For scripts: sets the options Values holds as one undoable edit, which records the tool and the asset. Values may
	 * hold only the options to set, or a whole bag from GetOptions: an option equal to the current one is left as it is.
	 * Returns the options as stored. Raises a script error and changes nothing when an option is unknown or has another
	 * type, when the pipeline class or appearance is not one the tool offers, or when baking is asked for an appearance
	 * that cannot bake.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Assembly")
	UE_API FInstancedPropertyBag SetOptions(const FInstancedPropertyBag& Values);

	/** For scripts: the pipeline classes the pipeline_class option accepts, loaded, sorted by name. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Assembly")
	UE_API TArray<TSubclassOf<UMetaHumanCollectionPipeline>> GetPipelineClasses() const;

	/** For scripts: the appearance keys the appearance option accepts; empty when the host offers none. */
	UFUNCTION(meta = (PythonCallable), Category = "CharacterEdit|Assembly")
	UE_API TArray<FName> GetAppearanceNames() const;

	/**
	 * For scripts: RunAssembly on the next tick, into <Destination>/<Name>, with Appearance (a name from GetAppearanceNames)
	 * for this run alone, or the stored appearance option when it is None; await the result. The character is busy until the
	 * run lands, so other edits to it raise a script error until then. A run is not undoable and saves nothing.
	 * Raises a script error at once when the tool is detached, the character is busy with another operation, the
	 * destination is refused by IsValidUnpackRoot, a run from the editor is in flight, CanRunPipeline refuses, for
	 * example when no pipeline is selected, or Appearance is not one the tool offers.
	 */
	UFUNCTION(meta = (PythonCallable, ScriptName = "RunAssembly"), Category = "CharacterEdit|Assembly")
	UE_API UCharacterAssemblyAsyncResult* ScriptRunAssembly(const FString& Destination, const FString& Name = TEXT(""), FName Appearance = NAME_None);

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

	/** The host's appearance option for InKey; unset when the host offers none by that key. */
	TOptional<FAppearanceOption> FindAppearanceOption(FName InKey) const;

	/** The deferred half of ScriptRunAssembly: runs and completes InResult. */
	void RunPendingScriptAssembly(const FRunAssemblyParams& InParams, TNotNull<UCharacterAssemblyAsyncResult*> InResult);

	/** Fails a script run that has not landed and releases the character. */
	void CancelPendingScriptAssembly();

	FGetAppearanceOptionsDelegate GetAppearanceOptions;

	FMakeBuildInputDelegate MakeBuildInput;

	/** Holds the character from ScriptRunAssembly until its run lands. */
	FCharacterEditOperation PendingScriptRunOperation;

	/** The result ScriptRunAssembly handed out, until its run lands. */
	TWeakObjectPtr<UCharacterAssemblyAsyncResult> PendingScriptRunResult;

	/** Records the packages a RunAssembly run writes, for its result. */
	class FWriteTracker;

	/** The in-flight RunAssembly run's tracker, kept so that Shutdown can stop it. Null when none is in flight. */
	TSharedPtr<FWriteTracker> RunningWriteTracker;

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

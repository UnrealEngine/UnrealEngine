// Copyright Epic Games, Inc. All Rights Reserved.

#include "Assembly/CharacterEditAssemblyTool.h"
#include "Algo/Find.h"
#include "Algo/Transform.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/Set.h"
#include "ContentBrowserDataSubsystem.h"
#include "IContentBrowserDataModule.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Internationalization.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "Engine/Blueprint.h"
#include "CharacterEditToolsLog.h"
#include "Tools/CharacterEditPropertyBag.h"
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

	static const FName PipelineClassOptionName("pipeline_class");
	static const FName AppearanceOptionName("appearance");
	static const FName BakeMaterialsOptionName("bake_materials");

	/** The options a script reads and sets, typed, with InState's values. */
	static FInstancedPropertyBag MakeOptionsBag(const UClass* InPipelineBaseClass, const FCharacterEditAssemblyToolState& InState)
	{
		FPropertyBagPropertyDesc PipelineClassDesc(PipelineClassOptionName, EPropertyBagPropertyType::Class,
			InPipelineBaseClass ? InPipelineBaseClass : UMetaHumanCollectionPipeline::StaticClass());
		FPropertyBagPropertyDesc AppearanceDesc(AppearanceOptionName, EPropertyBagPropertyType::Name);
		FPropertyBagPropertyDesc BakeMaterialsDesc(BakeMaterialsOptionName, EPropertyBagPropertyType::Bool);
#if WITH_EDITORONLY_DATA
		const FName ToolTipKey("ToolTip");
		PipelineClassDesc.MetaData.Emplace(ToolTipKey,
			LOCTEXT("PipelineClassOptionToolTip", "The pipeline that assembles the character. get_pipeline_classes() lists the classes offered.").ToString());
		AppearanceDesc.MetaData.Emplace(ToolTipKey,
			LOCTEXT("AppearanceOptionToolTip", "The appearance the character is assembled with. get_appearance_names() lists the appearances offered.").ToString());
		BakeMaterialsDesc.MetaData.Emplace(ToolTipKey,
			LOCTEXT("BakeMaterialsOptionToolTip", "Assemble with the appearance's materials baked, for an appearance that supports baking.").ToString());
#endif

		FInstancedPropertyBag Bag;
		Bag.AddProperties({ PipelineClassDesc, AppearanceDesc, BakeMaterialsDesc });
		Bag.SetValueClass(PipelineClassOptionName, InState.SelectedPipelineClass.Get());
		Bag.SetValueName(AppearanceOptionName, InState.AppearanceName);
		Bag.SetValueBool(BakeMaterialsOptionName, InState.bBakeMaterials);
		return Bag;
	}

	/** Fills OutResult's assets from those in InPackageNames, on disk or only in memory, and finds the Blueprint among them. */
	static void FindAssembledAssets(const TConstArrayView<FName> InPackageNames, const FString& InCharacterName, FCharacterAssemblyResult& OutResult)
	{
		const IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		const FName BlueprintName(*FString::Printf(TEXT("BP_%s"), *InCharacterName));
		TArray<FAssetData> PackageAssets;
		for (const FName PackageName : InPackageNames)
		{
			PackageAssets.Reset();
			const bool bIncludeOnlyOnDiskAssets = false;
			AssetRegistry.GetAssetsByPackageName(PackageName, PackageAssets, bIncludeOnlyOnDiskAssets);
			for (const FAssetData& Asset : PackageAssets)
			{
				FString ObjectPath = Asset.GetObjectPathString();
				if (Asset.AssetName == BlueprintName && Asset.IsInstanceOf<UBlueprint>())
				{
					OutResult.Blueprint = ObjectPath;
				}
				OutResult.Assets.Add(MoveTemp(ObjectPath));
			}
		}
		OutResult.Assets.Sort();
	}

	/** Names for a script error's list of valid values. */
	static FString JoinNames(const TConstArrayView<FName> InNames)
	{
		return FString::JoinBy(InNames, TEXT(", "), [](const FName Name) { return Name.ToString(); });
	}
}

/**
 * Records the packages under one folder that are marked dirty, or get a new in-memory asset, until Stop: what a run writes
 * there. A package marked dirty again still counts, so assets a run overwrites are recorded, unlike a before-and-after
 * comparison of the folder; assets already in the folder that the run doesn't write are not.
 */
class UCharacterEditAssemblyTool::FWriteTracker
{
public:
	UE_NONCOPYABLE(FWriteTracker);

	explicit FWriteTracker(const FString& InFolder)
		: FolderPrefix(InFolder + TEXT("/"))
	{
		DirtyHandle = UPackage::PackageMarkedDirtyEvent.AddRaw(this, &FWriteTracker::OnPackageMarkedDirty);
		CreatedHandle = IAssetRegistry::GetChecked().OnInMemoryAssetCreated().AddRaw(this, &FWriteTracker::OnInMemoryAssetCreated);
	}

	~FWriteTracker()
	{
		Stop();
	}

	/** Stops recording; what was recorded is kept. */
	void Stop()
	{
		UPackage::PackageMarkedDirtyEvent.Remove(DirtyHandle);
		DirtyHandle.Reset();
		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			AssetRegistry->OnInMemoryAssetCreated().Remove(CreatedHandle);
		}
		CreatedHandle.Reset();
	}

	/** The packages recorded so far. */
	TArray<FName> GetPackageNames() const
	{
		UE::TUniqueLock Lock(PackageNamesMutex);
		return PackageNames.Array();
	}

private:
	void OnPackageMarkedDirty(UPackage* InPackage, bool /*bWasDirty*/)
	{
		Record(InPackage);
	}

	void OnInMemoryAssetCreated(UObject* InAsset)
	{
		Record(InAsset ? InAsset->GetPackage() : nullptr);
	}

	void Record(const UPackage* InPackage)
	{
		if (InPackage && InPackage->GetName().StartsWith(FolderPrefix))
		{
			UE::TUniqueLock Lock(PackageNamesMutex);
			PackageNames.Add(InPackage->GetFName());
		}
	}

	/** The folder, with a trailing slash so that a sibling folder sharing its name as a prefix doesn't match. */
	const FString FolderPrefix;

	/** The asset registry's event is thread-safe, so it may report from another thread. */
	mutable UE::FMutex PackageNamesMutex;

	TSet<FName> PackageNames;

	FDelegateHandle DirtyHandle;

	FDelegateHandle CreatedHandle;
};

void UCharacterEditAssemblyTool::Initialize(const FInitParams& InitParams)
{
	ToolName = InitParams.ToolName;
	AssemblyState = InitParams.InitialState;
	Collection = InitParams.Collection;
	CharacterName = InitParams.CharacterName;
	GetAppearanceOptions = InitParams.GetAppearanceOptions;
	MakeBuildInput = InitParams.MakeBuildInput;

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
	const FString MountPointPath = MountPoint.ToString();
	if (!FPackageName::MountPointExists(MountPointPath))
	{
		OutFailureReason = FText::Format(
			LOCTEXT("UnpackRootFailed_NoMountPoint", "'{0}' is not a content folder. Choose one under a mounted content root, such as your project's or a plugin's content folder."),
			FText::FromString(InFolderPath));
		return false;
	}

	// Engine and engine plugin content is refused here: those mount points are registered as writable, so
	// IsValidLongPackageName below accepts them.
	if (MountPointPath.Equals(TEXT("/Engine/"), ESearchCase::IgnoreCase))
	{
		OutFailureReason = FText::Format(
			LOCTEXT("UnpackRootFailed_EngineContent", "The assembled assets cannot be written to '{0}', because it is engine content, which every project shares. Choose a folder in the project, such as /Game/MetaHumans."),
			FText::FromString(InFolderPath));
		return false;
	}

	const TSharedPtr<IPlugin> MountedPlugin = IPluginManager::Get().FindEnabledPluginFromPath(MountPointPath);
	if (MountedPlugin.IsValid() && MountedPlugin->GetLoadedFrom() == EPluginLoadedFrom::Engine)
	{
		OutFailureReason = FText::Format(
			LOCTEXT("UnpackRootFailed_EnginePluginContent", "The assembled assets cannot be written to '{0}', because it is content of the engine plugin '{1}', which every project shares. Choose a folder in the project, such as /Game/MetaHumans."),
			FText::FromString(InFolderPath),
			FText::FromString(MountedPlugin->GetFriendlyName()));
		return false;
	}

	// Read-only roots excluded: they parse as valid package names but cannot be written to.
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

	const FString EffectiveCharacterName = Params.CharacterNameOverride.IsEmpty() ? GetDefaultCharacterName() : Params.CharacterNameOverride;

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
	CancelPendingScriptAssembly();

	// Abandon the run and release the scratch Collection. Pending weak callbacks may no longer run.
	bIsRunningPipeline = false;
	RunningCollection = nullptr;
	RunningBuildInput.Reset();
	if (RunningWriteTracker)
	{
		RunningWriteTracker->Stop();
		RunningWriteTracker.Reset();
	}

	Super::Shutdown();
}

FString UCharacterEditAssemblyTool::GetDefaultCharacterName() const
{
	const UObject* EditedAsset = GetEditedAsset();
	return EditedAsset ? EditedAsset->GetName() : CharacterName;
}

TOptional<UCharacterEditAssemblyTool::FAppearanceOption> UCharacterEditAssemblyTool::FindAppearanceOption(const FName InKey) const
{
	if (!GetAppearanceOptions.IsBound())
	{
		return TOptional<FAppearanceOption>();
	}
	const TArray<FAppearanceOption> Options = GetAppearanceOptions.Execute();
	const FAppearanceOption* Option = Algo::FindBy(Options, InKey, &FAppearanceOption::Key);
	return Option ? TOptional<FAppearanceOption>(*Option) : TOptional<FAppearanceOption>();
}

void UCharacterEditAssemblyTool::RunAssembly(const FRunAssemblyParams& Params, const FOnRunAssemblyComplete& OnComplete)
{
	FText FailureReason;
	const bool bCanRun = CanRunPipeline(FailureReason)
		&& IsValidUnpackRoot(EMetaHumanCharacterUnpackPathMode::Absolute, Params.Destination, FailureReason);
	if (!bCanRun)
	{
		UE_LOGF(LogCharacterEditTools, Warning, "RunAssembly: %ls", *FailureReason.ToString());
		FCharacterAssemblyResult RefusedResult;
		RefusedResult.Errors.Add(FailureReason.ToString());
		OnComplete.ExecuteIfBound(RefusedResult);
		return;
	}

	const FString EffectiveCharacterName = Params.Name.IsEmpty() ? GetDefaultCharacterName() : Params.Name;

	// The edited character's own selections, written out to the only mode the scratch Collection can resolve (see
	// IsValidUnpackRoot).
	FRunPipelineParams RunParams;
	RunParams.bPinCharacterSelections = true;
	RunParams.bUnpackAssets = true;
	RunParams.UnpackPathMode = EMetaHumanCharacterUnpackPathMode::Absolute;
	RunParams.UnpackFolderPath = Params.Destination;
	RunParams.CharacterNameOverride = EffectiveCharacterName;

	FText BuildInputFailureReason = Params.BuildInputFailureReason;
	if (Params.BuildInput.IsSet())
	{
		RunParams.BuildInput = Params.BuildInput.GetValue();
	}
	else if (MakeBuildInput.IsBound())
	{
		const FName AppearanceKey = Params.AppearanceKey.IsNone() ? AssemblyState.AppearanceName : Params.AppearanceKey;
		const TOptional<FAppearanceOption> Appearance = FindAppearanceOption(AppearanceKey);
		const FBuildInputRequest Request
		{
			.AppearanceKey = AppearanceKey,
			.bBakeMaterials = AssemblyState.bBakeMaterials && Appearance.IsSet() && Appearance->bSupportsBaking,
		};
		RunParams.BuildInput = MakeBuildInput.Execute(Request, BuildInputFailureReason);
	}

	// Refused rather than run without it: the pipeline would only fail for want of it, with a less useful error. A build
	// input that is unset without a reason still runs, for a pipeline that needs none.
	if (!BuildInputFailureReason.IsEmpty())
	{
		UE_LOGF(LogCharacterEditTools, Warning, "RunAssembly: %ls", *BuildInputFailureReason.ToString());
		FCharacterAssemblyResult RefusedResult;
		RefusedResult.Errors.Add(BuildInputFailureReason.ToString());
		OnComplete.ExecuteIfBound(RefusedResult);
		return;
	}

	// Set before RunPipeline, which may complete before it returns; the completion or Shutdown stops it.
	const FString Folder = ResolveUnpackFolderPath(Params.Destination) / EffectiveCharacterName;
	const TSharedRef<FWriteTracker> WriteTracker = MakeShared<FWriteTracker>(Folder);
	RunningWriteTracker = WriteTracker;
	RunPipeline(RunParams, FOnRunPipelineComplete::CreateLambda(
		[WeakThis = TWeakObjectPtr<ThisClass>(this), WriteTracker, Folder, EffectiveCharacterName, OnComplete](EMetaHumanBuildStatus Status)
		{
			WriteTracker->Stop();
			ThisClass* This = WeakThis.Get();
			if (This && This->RunningWriteTracker == WriteTracker)
			{
				This->RunningWriteTracker.Reset();
			}

			FCharacterAssemblyResult Result;
			Result.bSucceeded = Status == EMetaHumanBuildStatus::Succeeded;
			Result.Folder = Folder;
			if (Result.bSucceeded)
			{
				UE::CharacterEditPipelineTools::Private::FindAssembledAssets(WriteTracker->GetPackageNames(), EffectiveCharacterName, Result);
			}
			else
			{
				Result.Errors.Add(LOCTEXT("RunAssemblyFailed_Pipeline", "The pipeline could not assemble the character. See the Output Log for details.").ToString());
			}
			OnComplete.ExecuteIfBound(Result);
		}));
}

FInstancedPropertyBag UCharacterEditAssemblyTool::GetOptions() const
{
	const bool bIsAttached = CheckScriptAttached(TEXT("GetOptions"));
	if (!bIsAttached)
	{
		return FInstancedPropertyBag();
	}
	return UE::CharacterEditPipelineTools::Private::MakeOptionsBag(PipelineBaseClass, AssemblyState);
}

FInstancedPropertyBag UCharacterEditAssemblyTool::SetOptions(const FInstancedPropertyBag& Values)
{
	using namespace UE::CharacterEditPipelineTools::Private;

	const FCharacterEditOperation Operation = BeginScriptOperation(TEXT("SetOptions"));
	if (!Operation.IsAcquired())
	{
		return FInstancedPropertyBag();
	}

	const FInstancedPropertyBag Current = MakeOptionsBag(PipelineBaseClass, AssemblyState);
	FInstancedPropertyBag Edited = Current;
	const TValueOrError<void, FString> Merged = UE::CharacterEditTools::PropertyBag::MergeChangedValues(Values, Current, Edited);
	if (Merged.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetOptions: %s"), *Merged.GetError()));
		return FInstancedPropertyBag();
	}

	// The bag is built here with these three fields, so each read succeeds.
	UClass* const NewPipelineClass = Edited.GetValueClass(PipelineClassOptionName).GetValue();
	const FName NewAppearanceName = Edited.GetValueName(AppearanceOptionName).GetValue();
	const bool bNewBakeMaterials = Edited.GetValueBool(BakeMaterialsOptionName).GetValue();

	const bool bIsPipelineClassChanged = NewPipelineClass != AssemblyState.SelectedPipelineClass.Get();
	const TArray<TSubclassOf<UMetaHumanCollectionPipeline>> PipelineClasses = bIsPipelineClassChanged ? GetPipelineClasses() : TArray<TSubclassOf<UMetaHumanCollectionPipeline>>();
	if (bIsPipelineClassChanged && !PipelineClasses.Contains(NewPipelineClass))
	{
		UKismetSystemLibrary::RaiseScriptError(PipelineClasses.IsEmpty()
			? FString::Printf(TEXT("SetOptions: '%s' is not a pipeline class this character can be assembled with, and none is offered."), *GetPathNameSafe(NewPipelineClass))
			: FString::Printf(TEXT("SetOptions: '%s' is not a pipeline class this character can be assembled with; valid pipeline classes: %s."),
				*GetPathNameSafe(NewPipelineClass),
				*FString::JoinBy(PipelineClasses, TEXT(", "), [](const TSubclassOf<UMetaHumanCollectionPipeline> Class) { return Class->GetPathName(); })));
		return FInstancedPropertyBag();
	}

	const TArray<FName> AppearanceNames = GetAppearanceNames();
	const bool bIsAppearanceChanged = NewAppearanceName != AssemblyState.AppearanceName;
	if (bIsAppearanceChanged && !AppearanceNames.IsEmpty() && !AppearanceNames.Contains(NewAppearanceName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("SetOptions: no appearance named '%s'; valid appearances: %s."),
			*NewAppearanceName.ToString(), *JoinNames(AppearanceNames)));
		return FInstancedPropertyBag();
	}

	const bool bIsBakeMaterialsChanged = bNewBakeMaterials != AssemblyState.bBakeMaterials;
	const TOptional<FAppearanceOption> NewAppearance = FindAppearanceOption(NewAppearanceName);
	if (bIsBakeMaterialsChanged && bNewBakeMaterials && !(NewAppearance.IsSet() && NewAppearance->bSupportsBaking))
	{
		const TArray<FAppearanceOption> Options = GetAppearanceOptions.IsBound() ? GetAppearanceOptions.Execute() : TArray<FAppearanceOption>();
		TArray<FName> BakingAppearanceNames;
		for (const FAppearanceOption& Option : Options)
		{
			if (Option.bSupportsBaking)
			{
				BakingAppearanceNames.Add(Option.Key);
			}
		}
		UKismetSystemLibrary::RaiseScriptError(BakingAppearanceNames.IsEmpty()
			? FString::Printf(TEXT("SetOptions: appearance '%s' cannot bake its materials, and no appearance offered can."), *NewAppearanceName.ToString())
			: FString::Printf(TEXT("SetOptions: appearance '%s' cannot bake its materials; appearances that can: %s."), *NewAppearanceName.ToString(), *JoinNames(BakingAppearanceNames)));
		return FInstancedPropertyBag();
	}

	if (bIsPipelineClassChanged || bIsAppearanceChanged || bIsBakeMaterialsChanged)
	{
		// One undo step around the setters: each records the tool and the asset, and the host mirrors each commit onto
		// the asset inside it.
		const FScopedTransaction Transaction(LOCTEXT("SetOptionsTransaction", "Set Assembly Options"));
		if (bIsPipelineClassChanged)
		{
			SetSelectedPipelineClass(NewPipelineClass);
		}
		if (bIsAppearanceChanged)
		{
			SetAppearanceName(NewAppearanceName);
		}
		if (bIsBakeMaterialsChanged)
		{
			SetBakeMaterials(bNewBakeMaterials);
		}
	}

	return MakeOptionsBag(PipelineBaseClass, AssemblyState);
}

TArray<TSubclassOf<UMetaHumanCollectionPipeline>> UCharacterEditAssemblyTool::GetPipelineClasses() const
{
	TArray<TSubclassOf<UMetaHumanCollectionPipeline>> PipelineClasses;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetPipelineClasses"));
	if (!bIsAttached || !PipelineBaseClass)
	{
		return PipelineClasses;
	}

	// The asset registry also knows the Blueprint pipelines that are not loaded yet, which the panel's class picker offers.
	TArray<UClass*> Candidates;
	GetDerivedClasses(PipelineBaseClass, Candidates);
	TSet<FTopLevelAssetPath> DerivedClassPaths;
	IAssetRegistry::GetChecked().GetDerivedClassNames({ PipelineBaseClass->GetClassPathName() }, TSet<FTopLevelAssetPath>(), DerivedClassPaths);
	for (const FTopLevelAssetPath& DerivedClassPath : DerivedClassPaths)
	{
		if (UClass* DerivedClass = LoadObject<UClass>(nullptr, *DerivedClassPath.ToString()))
		{
			Candidates.AddUnique(DerivedClass);
		}
	}

	for (UClass* Candidate : Candidates)
	{
		// A loaded Blueprint's skeleton class derives from the base too, but is not one to assemble with.
		if (IsSelectablePipelineClass(Candidate) && !FKismetEditorUtilities::IsClassABlueprintSkeleton(Candidate))
		{
			PipelineClasses.Add(Candidate);
		}
	}
	PipelineClasses.Sort([](const TSubclassOf<UMetaHumanCollectionPipeline> A, const TSubclassOf<UMetaHumanCollectionPipeline> B)
	{
		return A->GetName() < B->GetName();
	});
	return PipelineClasses;
}

TArray<FName> UCharacterEditAssemblyTool::GetAppearanceNames() const
{
	TArray<FName> AppearanceNames;
	const bool bIsAttached = CheckScriptAttached(TEXT("GetAppearanceNames"));
	if (!bIsAttached || !GetAppearanceOptions.IsBound())
	{
		return AppearanceNames;
	}
	Algo::Transform(GetAppearanceOptions.Execute(), AppearanceNames, &FAppearanceOption::Key);
	return AppearanceNames;
}

UCharacterAssemblyAsyncResult* UCharacterEditAssemblyTool::ScriptRunAssembly(const FString& Destination, const FString& Name, const FName Appearance)
{
	// Held until the run lands, so other script edits on the character wait for it rather than interleaving.
	FCharacterEditOperation Operation = BeginScriptOperation(TEXT("RunAssembly"));
	if (!Operation.IsAcquired())
	{
		return nullptr;
	}

	FText DestinationFailureReason;
	if (!IsValidUnpackRoot(EMetaHumanCharacterUnpackPathMode::Absolute, Destination, DestinationFailureReason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RunAssembly: %s"), *DestinationFailureReason.ToString()));
		return nullptr;
	}

	if (bIsRunningPipeline)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RunAssembly: '%s' is being assembled from its editor; try again when that run ends."),
			*GetDefaultCharacterName()));
		return nullptr;
	}

	// Checked here as well as by the run, so that a script learns at once that the run can't start, rather than from a
	// result that completes without having assembled anything. The operation held from here on keeps other script edits
	// out until the run starts; a run started from the editor in between is still refused by the run, in its result.
	FText PipelineFailureReason;
	if (!CanRunPipeline(PipelineFailureReason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RunAssembly: %s"), *PipelineFailureReason.ToString()));
		return nullptr;
	}

	// Checked as SetOptions checks the stored option: any appearance is accepted when the host offers none.
	if (!Appearance.IsNone() && GetAppearanceOptions.IsBound())
	{
		TArray<FName> AppearanceNames;
		Algo::Transform(GetAppearanceOptions.Execute(), AppearanceNames, &FAppearanceOption::Key);
		if (!AppearanceNames.IsEmpty() && !AppearanceNames.Contains(Appearance))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("RunAssembly: no appearance named '%s'; valid appearances: %s."),
				*Appearance.ToString(), *UE::CharacterEditPipelineTools::Private::JoinNames(AppearanceNames)));
			return nullptr;
		}
	}

	PendingScriptRunOperation = MoveTemp(Operation);

	const FRunAssemblyParams Params
	{
		.Destination = Destination,
		.Name = Name,
		.AppearanceKey = Appearance,
	};
	UCharacterAssemblyAsyncResult* Result = UE::AsyncFunctionResult::RunOnNextTick<UCharacterAssemblyAsyncResult>(
		[WeakThis = TWeakObjectPtr<ThisClass>(this), Params](const TStrongObjectPtr<UCharacterAssemblyAsyncResult>& InResult)
		{
			ThisClass* This = WeakThis.Get();
			// Canceling has already failed the result; only a tool that went away without canceling leaves it pending.
			if (!This || This->PendingScriptRunResult.Get() != InResult.Get())
			{
				if (!InResult->bIsComplete)
				{
					InResult->SetError(FString::Printf(TEXT("RunAssembly: %s"), *UE::AsyncFunctionResult::CancelError));
				}
				return;
			}
			This->RunPendingScriptAssembly(Params, InResult.Get());
		});
	PendingScriptRunResult = Result;
	return Result;
}

void UCharacterEditAssemblyTool::RunPendingScriptAssembly(const FRunAssemblyParams& InParams, TNotNull<UCharacterAssemblyAsyncResult*> InResult)
{
	if (!GetEditedAsset())
	{
		PendingScriptRunOperation.Release();
		PendingScriptRunResult.Reset();
		InResult->SetError(TEXT("RunAssembly: the tool stopped editing the character before the run started; get the tools again and run it again."));
		return;
	}

	RunAssembly(InParams, FOnRunAssemblyComplete::CreateLambda(
		[WeakThis = TWeakObjectPtr<ThisClass>(this), StrongResult = TStrongObjectPtr<UCharacterAssemblyAsyncResult>(InResult)](const FCharacterAssemblyResult& RunResult)
		{
			// Freed before completing, so a script continuing from the result can edit the character at once.
			ThisClass* This = WeakThis.Get();
			if (This && This->PendingScriptRunResult.Get() == StrongResult.Get())
			{
				This->PendingScriptRunOperation.Release();
				This->PendingScriptRunResult.Reset();
			}
			// Shutdown fails a run it abandons; a late report from that run must not complete the result twice.
			if (!StrongResult->bIsComplete)
			{
				StrongResult->SetValue(RunResult);
			}
		}));
}

void UCharacterEditAssemblyTool::CancelPendingScriptAssembly()
{
	if (UCharacterAssemblyAsyncResult* Result = PendingScriptRunResult.Get())
	{
		Result->SetError(FString::Printf(TEXT("RunAssembly: %s"), *UE::AsyncFunctionResult::CancelError));
	}
	PendingScriptRunResult.Reset();
	PendingScriptRunOperation.Release();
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

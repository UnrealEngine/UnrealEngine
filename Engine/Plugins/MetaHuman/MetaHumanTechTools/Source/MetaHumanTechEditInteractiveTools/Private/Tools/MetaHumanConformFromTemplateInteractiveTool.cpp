// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/MetaHumanConformFromTemplateInteractiveTool.h"
#include "Tools/MetaHumanConformTargetScene.h"
#include "Tools/MetaHumanTargetPreviewLoader.h"
#include "Tools/MetaHumanConformTargetPreviewMaterialConfig.h"

// AssetRegistry
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"

// Core
#include "Misc/NotNull.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"

// Engine
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

// RigLogicModule
#include "DNA.h"

// InteractiveToolsFramework
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"
#include "ToolContextInterfaces.h"

// CharacterEditTools
#include "MetaHumanTechEditInteractiveToolsLog.h"

#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"

// MetaHumanTechEditTools
#include "MetaHumanSkeletalMeshEditTool.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanConformFromTemplateInteractiveTool)

#define LOCTEXT_NAMESPACE "MetaHumanConformFromTemplateInteractiveTool"

namespace UE::MetaHuman::ConformFromTemplate::Private
{
	/**
	 * Reads an asset from the asset registry without loading it.
	 *
	 * Subclasses count, as they do for Cast<>, because the pickers allow derived classes. EResolveClass::No
	 * keeps the no-load promise.
	 */
	FAssetData GetAssetDataWithoutLoading(const FSoftObjectPath& InAssetPath)
	{
		if (!InAssetPath.IsValid())
		{
			return FAssetData();
		}

		return FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"))
			.Get()
			.GetAssetByObjectPath(InAssetPath);
	}

	bool IsAssetDataOfClass(const FAssetData& InAssetData, TNotNull<const UClass*> InClass)
	{
		return InAssetData.IsValid() && InAssetData.IsInstanceOf(InClass, EResolveClass::No);
	}

	bool IsAssetOfClass(const FSoftObjectPath& InAssetPath, TNotNull<const UClass*> InClass)
	{
		return IsAssetDataOfClass(GetAssetDataWithoutLoading(InAssetPath), InClass);
	}

	/** Same as IsAssetOfClass, but one registry lookup for several allowed classes. */
	bool IsAssetOfAnyClass(const FSoftObjectPath& InAssetPath, TConstArrayView<const UClass*> InClasses)
	{
		if (InClasses.IsEmpty())
		{
			return false;
		}

		const FAssetData AssetData = GetAssetDataWithoutLoading(InAssetPath);
		for (const UClass* Class : InClasses)
		{
			if (Class && IsAssetDataOfClass(AssetData, Class))
			{
				return true;
			}
		}

		return false;
	}

	/**
	 * Loads a picked template. A non-empty path that fails to load is recorded in OutFailedToLoad; an empty
	 * selection returns null and is not a failure.
	 */
	UObject* LoadTemplateMesh(const TSoftObjectPtr<UObject>& InTemplate, TArray<FSoftObjectPath>& OutFailedToLoad)
	{
		const FSoftObjectPath TemplatePath = InTemplate.ToSoftObjectPath();
		if (TemplatePath.IsNull())
		{
			return nullptr;
		}

		UObject* LoadedTemplate = InTemplate.LoadSynchronous();
		if (!LoadedTemplate)
		{
			OutFailedToLoad.Add(TemplatePath);
		}

		return LoadedTemplate;
	}

	/** Banner text for selections that could not be loaded; the log names them individually. */
	FText GetFailedToLoadMessageText(const TArray<FSoftObjectPath>& InFailedToLoad)
	{
		return FText::Format(
			LOCTEXT("ConformFailedToLoadTemplate", "Failed to load {0} of the selected template assets. See the Output Log for which."),
			InFailedToLoad.Num());
	}

	/** Logs each unloadable selection. */
	void LogFailedTemplateLoads(const TArray<FSoftObjectPath>& InFailedToLoad)
	{
		for (const FSoftObjectPath& FailedPath : InFailedToLoad)
		{
			UE_LOGF(LogMetaHumanTechEditInteractiveTools, Error,
				"Conform from template: the selected asset '%ls' could not be loaded; it may have been deleted or live in a plugin that is not mounted",
				*FailedPath.ToString());
		}
	}

	/** Which template selections an action consumes, and so which are loaded and reported for it. */
	enum class EConformTemplateScope
	{
		/** Head, body and part templates. */
		HeadBodyAndParts,
		/** Head and part templates; the body pass is suppressed by Isolate Head From Body. */
		HeadAndParts,
		/** Body and head: the head template places the neck seam of the conformed body. */
		BodyWithHead,
		/** Body only. */
		BodyOnly,
	};

	/**
	 * Gathers the panel's selections into the facade's parameter struct, loading only what InScope names.
	 * Built fresh per action rather than cached, because it loads the picked assets.
	 *
	 * OutFailedToLoad must be checked before the params are used: the facade cannot tell an unloadable
	 * selection from a part the user left empty.
	 */
	UMetaHumanSkeletalMeshEditTool::FConformFromTemplateParams MakeConformParams(const UMetaHumanConformFromTemplateInteractiveToolProperties& InProperties, EConformTemplateScope InScope, TArray<FSoftObjectPath>& OutFailedToLoad)
	{
		UMetaHumanSkeletalMeshEditTool::FConformFromTemplateParams Params;

		if (InScope != EConformTemplateScope::BodyOnly)
		{
			Params.HeadMesh = LoadTemplateMesh(InProperties.HeadMesh, OutFailedToLoad);
		}

		// Out of scope for a head-only character or an isolated conform.
		const bool bBodyInScope = InProperties.bHasBodyModel && InScope != EConformTemplateScope::HeadAndParts;
		Params.BodyMesh = bBodyInScope ? LoadTemplateMesh(InProperties.BodyMesh, OutFailedToLoad) : nullptr;

		// A static head needs a template per part, and supplying one is the intent to fit it. A skeletal head
		// already carries its parts, so the only choice is which to take.
		if (InScope == EConformTemplateScope::HeadBodyAndParts || InScope == EConformTemplateScope::HeadAndParts)
		{
			if (InProperties.bHeadIsStaticMesh)
			{
				for (const FMetaHumanConformTemplatePartSlot& PartSlot : InProperties.PartSlots)
				{
					if (UObject* PartMesh = LoadTemplateMesh(PartSlot.Mesh, OutFailedToLoad))
					{
						Params.PartMeshes.Add(PartSlot.PartName, PartMesh);
					}
				}
			}
			else
			{
				for (const FMetaHumanConformTemplatePartSlot& PartSlot : InProperties.PartSlots)
				{
					if (PartSlot.bFit)
					{
						Params.PartsToFit.Add(PartSlot.PartName);
					}
				}
			}
		}

		Params.bMatchVerticesByUVs = InProperties.bMatchVerticesByUVs;
		Params.bIsolateHeadFromBody = InProperties.bIsolateHeadFromBody;
		Params.AlignmentOptions = InProperties.AlignmentOptions;

		Params.bTargetIsInMetaHumanAPose = InProperties.bTargetIsInMetaHumanAPose;
		Params.bEstimateJointsFromMesh = InProperties.bEstimateJointsFromMesh;
		Params.bAutoRigHelperJoints = InProperties.bAutoRigHelperJoints;
		Params.bImportHelperJoints = InProperties.bImportHelperJoints;

		return Params;
	}
}

bool UMetaHumanConformFromTemplateInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	if (const UCharacterEditToolRegistry* Registry =
			SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		return Registry->Contains(ToolName);
	}

	return false;
}

UInteractiveTool* UMetaHumanConformFromTemplateInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UMetaHumanConformFromTemplateInteractiveTool* Tool = NewObject<UMetaHumanConformFromTemplateInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->DisplayName = DisplayName;
	Tool->TargetPreviewMaterialConfig = TargetPreviewMaterialConfig;
	Tool->PreviewMaterialToolName = PreviewMaterialToolName;
	Tool->GrayAppearanceName = GrayAppearanceName;
	return Tool;
}

UMetaHumanSkeletalMeshEditTool* UMetaHumanConformFromTemplateInteractiveTool::GetEditTool() const
{
	// Defined out of line so the header only needs a forward declaration of the model type.
	return EditTool.Get();
}

void UMetaHumanConformFromTemplateInteractiveTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(DisplayName);

	if (const UCharacterEditToolRegistry* Registry =
			GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		EditTool = Registry->Find<UMetaHumanSkeletalMeshEditTool>(ToolName);
		PreviewMaterialTool = Registry->Find<UCharacterPreviewMaterialTool>(PreviewMaterialToolName);
	}

	Properties = NewObject<UMetaHumanConformFromTemplateInteractiveToolProperties>(this);
	AddToolPropertySource(Properties);
	Properties->RestoreProperties(this);
	Properties->bHasGrayAppearance = PreviewMaterialTool.IsValid()
		&& PreviewMaterialTool->HasAppearance(GrayAppearanceName);
	Properties->bUseGrayMaterialOnMetaHuman &= Properties->bHasGrayAppearance;
	if (PreviewMaterialTool.IsValid())
	{
		PreviewAppearanceChangedHandle = PreviewMaterialTool->OnChanged.AddUObject(
			this, &UMetaHumanConformFromTemplateInteractiveTool::HandlePreviewAppearanceChanged);
	}
	UpdateCharacterAppearance();

	// Stamped after the restore so they describe this character, not a cached value from the last one.
	Properties->bHasBodyModel = HasBodyModel();
	RebuildPartSlots();
	RefreshHeadMeshClass();

	const IToolsContextQueriesAPI* ContextQueries = GetToolManager()->GetContextQueriesAPI();
	UWorld* PreviewWorld = ContextQueries ? ContextQueries->GetCurrentEditingWorld() : nullptr;
	if (IsValid(PreviewWorld))
	{
		TargetScene = NewObject<UMetaHumanConformTargetScene>(this);
		TargetScene->Initialize(PreviewWorld);
		UContextObjectStore* Store = GetToolManager()->GetContextObjectStore();
		UMetaHumanTargetPreviewCache* Cache = Store->FindContext<UMetaHumanTargetPreviewCache>();
		if (!Cache)
		{
			Cache = NewObject<UMetaHumanTargetPreviewCache>(Store);
			Store->AddContextObject(Cache);
		}
		TargetPreviewLoader = NewObject<UMetaHumanTargetPreviewLoader>(this);
		TargetPreviewLoader->Initialize(Cache);
		TargetPreviewLoader->OnRemoved.AddWeakLambda(this, [this](FName Slot) { TargetScene->RemoveSlot(Slot); });
		TargetPreviewLoader->OnReady.AddWeakLambda(this, [this](FName Slot, UObject* Asset, UMaterialInterface* Material,
			TSharedPtr<const UE::MetaHuman::TargetPreview::FBuildResult, ESPMode::ThreadSafe> Result)
		{
			TargetScene->ReplaceSlot(Slot, Asset, Material, *Result);
			TargetScene->SetMeshLocation(Properties->TargetMeshOffset);
			UpdateTargetAppearance();
		});
		UpdateTargetScene();
	}
}

void UMetaHumanConformFromTemplateInteractiveTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);
	if (TargetPreviewLoader) { TargetPreviewLoader->Tick(); }
}

bool UMetaHumanConformFromTemplateInteractiveTool::IsTargetPreviewBusy() const
{
	return TargetPreviewLoader && TargetPreviewLoader->IsBusy();
}

FText UMetaHumanConformFromTemplateInteractiveTool::GetTargetPreviewStatus() const
{
	return TargetPreviewLoader ? TargetPreviewLoader->GetStatus() : FText::GetEmpty();
}

void UMetaHumanConformFromTemplateInteractiveTool::CancelTargetPreview()
{
	if (TargetPreviewLoader) { TargetPreviewLoader->Cancel(); }
}

void UMetaHumanConformFromTemplateInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (TargetPreviewLoader)
	{
		TargetPreviewLoader->Shutdown();
		TargetPreviewLoader = nullptr;
	}
	if (TargetScene)
	{
		TargetScene->Shutdown();
		TargetScene = nullptr;
	}

	if (IsValid(Properties))
	{
		Properties->SaveProperties(this);
	}
	Properties = nullptr;
	if (PreviewMaterialTool.IsValid())
	{
		PreviewMaterialTool->OnChanged.Remove(PreviewAppearanceChangedHandle);
		if (PreviewMaterialTool->GetPreviewAppearance() == GrayAppearanceName)
		{
			PreviewMaterialTool->ClearPreviewAppearance();
		}
	}
	PreviewAppearanceChangedHandle.Reset();
	PreviewMaterialTool.Reset();

	EditTool.Reset();

	Super::Shutdown(ShutdownType);
}

void UMetaHumanConformFromTemplateInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (PropertySet != Properties || !Property)
	{
		return;
	}
	if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, bUseGrayMaterialOnMetaHuman)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, MetaHumanMeshColor)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, MetaHumanOpacity))
	{
		UpdateCharacterAppearance();
		if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, bUseGrayMaterialOnMetaHuman))
		{
			UpdateTargetAppearance();
		}
		return;
	}

	// Head/body class change which templates mesh extraction can run on, and so which UV row to show.
	if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, HeadMesh)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, BodyMesh))
	{
		RefreshHeadMeshClass();
	}

	if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, HeadMesh)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, BodyMesh)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, PartSlots)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(FMetaHumanConformTemplatePartSlot, Mesh))
	{
		UpdateTargetScene();
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, TargetMeshOffset))
	{
		if (TargetScene)
		{
			TargetScene->SetMeshLocation(Properties->TargetMeshOffset);
		}
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, bUsePreviewMaterial)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, TargetMeshOpacity)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, TargetMeshColor)
		|| Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, Overlay))
	{
		UpdateTargetAppearance();
	}
}

void UMetaHumanConformFromTemplateInteractiveTool::UpdateTargetScene()
{
	if (!TargetScene || !IsValid(Properties))
	{
		return;
	}

	TArray<FMetaHumanTargetPreviewSelection> Selections;
	auto AddSelection = [this, &Selections](const TSoftObjectPtr<UObject>& Selection, FName Slot)
	{
		if (!Selection.IsNull())
		{
			Selections.Add({Slot, Selection.ToSoftObjectPath(), TargetPreviewMaterialConfig
				? TargetPreviewMaterialConfig->FindMaterialPath(Slot) : FSoftObjectPath()});
		}
	};

	AddSelection(Properties->HeadMesh, TEXT("Head"));
	if (Properties->bHasBodyModel)
	{
		AddSelection(Properties->BodyMesh, TEXT("Body"));
	}
	if (Properties->bHeadIsStaticMesh)
	{
		for (const FMetaHumanConformTemplatePartSlot& PartSlot : Properties->PartSlots)
		{
			AddSelection(PartSlot.Mesh, PartSlot.PartName);
		}
	}
	TargetPreviewLoader->SetSelections(MoveTemp(Selections));
	TargetScene->SetMeshLocation(Properties->TargetMeshOffset);
	UpdateTargetAppearance();
}

void UMetaHumanConformFromTemplateInteractiveTool::UpdateTargetAppearance()
{
	if (!TargetScene || !IsValid(Properties))
	{
		return;
	}

	if (!Properties->bUsePreviewMaterial)
	{
		TargetScene->SetTargetMaterialsFromMeshes();
		return;
	}

	if (!TargetScene->SetTargetTranslucentMaterial())
	{
		TargetScene->SetTargetMaterialsFromMeshes();
		UE_LOGF(LogMetaHumanTechEditInteractiveTools, Warning,
			"The conform target preview material could not be loaded; source materials remain in use");
		return;
	}

	TargetScene->SetMaterialOpacity(Properties->TargetMeshOpacity);
	TargetScene->SetMaterialColor(Properties->TargetMeshColor);
	constexpr float OverlayOffset = 100.0f;
	if (!Properties->bUseGrayMaterialOnMetaHuman)
	{
		TargetScene->SetMeshDepthOffset(0.0f);
		return;
	}
	switch (Properties->Overlay)
	{
	case EMetaHumanConformTargetOverlay::OverlayTarget:
		TargetScene->SetMeshDepthOffset(-OverlayOffset);
		break;
	case EMetaHumanConformTargetOverlay::OverlayCharacter:
		TargetScene->SetMeshDepthOffset(OverlayOffset);
		break;
	case EMetaHumanConformTargetOverlay::NoOverlay:
	default:
		TargetScene->SetMeshDepthOffset(0.0f);
		break;
	}
}

void UMetaHumanConformFromTemplateInteractiveTool::UpdateCharacterAppearance()
{
	if (!PreviewMaterialTool.IsValid() || !IsValid(Properties))
	{
		return;
	}
	if (Properties->bUseGrayMaterialOnMetaHuman)
	{
		// Seed parameters before activating so observers see only the final material instances.
		PreviewMaterialTool->SetPreviewMaterialParameters(GrayAppearanceName, Properties->MetaHumanMeshColor,
			Properties->MetaHumanOpacity);
		if (PreviewMaterialTool->GetPreviewAppearance() != GrayAppearanceName)
		{
			if (!PreviewMaterialTool->SetPreviewAppearance(GrayAppearanceName))
			{
				Properties->bUseGrayMaterialOnMetaHuman = false;
				OnPropertyModifiedDirectlyByTool.Broadcast(Properties);
			}
		}
	}
	else if (PreviewMaterialTool->GetPreviewAppearance() == GrayAppearanceName)
	{
		PreviewMaterialTool->ClearPreviewAppearance();
	}
}

void UMetaHumanConformFromTemplateInteractiveTool::HandlePreviewAppearanceChanged()
{
	if (IsValid(Properties) && PreviewMaterialTool.IsValid())
	{
		const bool bIsGray = PreviewMaterialTool->GetPreviewAppearance() == GrayAppearanceName;
		if (Properties->bUseGrayMaterialOnMetaHuman != bIsGray)
		{
			Properties->bUseGrayMaterialOnMetaHuman = bIsGray;
			OnPropertyModifiedDirectlyByTool.Broadcast(Properties);
			UpdateTargetAppearance();
		}
	}
}

void UMetaHumanConformFromTemplateInteractiveTool::RefreshHeadMeshClass()
{
	using namespace UE::MetaHuman::ConformFromTemplate::Private;

	if (!IsValid(Properties))
	{
		return;
	}

	const FSoftObjectPath HeadPath = Properties->HeadMesh.ToSoftObjectPath();
	const FSoftObjectPath BodyPath = Properties->BodyMesh.ToSoftObjectPath();

	const FAssetData HeadAsset = GetAssetDataWithoutLoading(HeadPath);
	const bool bHeadIsStaticMesh = IsAssetDataOfClass(HeadAsset, UStaticMesh::StaticClass());
	const bool bHeadIsDna = IsAssetDataOfClass(HeadAsset, UDNA::StaticClass());

	// Body is in scope for UV matching whenever this character has a body model and a body is selected.
	// Isolate Head From Body only skips the body on Conform; Import Mesh still extracts it with this flag.
	const bool bBodySlotInScope = Properties->bHasBodyModel && BodyPath.IsValid();
	const bool bBodyIsDna = bBodySlotInScope && IsAssetDataOfClass(GetAssetDataWithoutLoading(BodyPath), UDNA::StaticClass());

	// UV matching is mesh-only. Hide the row when every in-scope slot is DNA; empty/out-of-scope slots
	// do not count. Nothing in scope keeps the row visible.
	const bool bAnyTemplateInScope = HeadPath.IsValid() || bBodySlotInScope;
	const bool bAnyMeshTemplate =
		(HeadPath.IsValid() && !bHeadIsDna)
		|| (bBodySlotInScope && !bBodyIsDna);
	const bool bMatchVerticesByUVsApplies = !bAnyTemplateInScope || bAnyMeshTemplate;

	const bool bChanged = bHeadIsStaticMesh != Properties->bHeadIsStaticMesh
		|| bMatchVerticesByUVsApplies != Properties->bMatchVerticesByUVsApplies;
	if (!bChanged)
	{
		return;
	}

	Properties->bHeadIsStaticMesh = bHeadIsStaticMesh;
	Properties->bMatchVerticesByUVsApplies = bMatchVerticesByUVsApplies;

	// Mirrored into every slot: a struct's EditCondition resolves against the struct's own members, so it
	// cannot see the owning property set's flag.
	for (FMetaHumanConformTemplatePartSlot& PartSlot : Properties->PartSlots)
	{
		PartSlot.bHeadIsStaticMesh = bHeadIsStaticMesh;
	}

	// Rebuilds the details view: an EditCondition change needs new row widgets, not a repaint.
	NotifyOfPropertyChangeByTool(Properties);
}

bool UMetaHumanConformFromTemplateInteractiveTool::HasBodyModel() const
{
	const UMetaHumanSkeletalMeshEditTool* HostTool = EditTool.Get();
	return HostTool && HostTool->IsBodyModelValid();
}

void UMetaHumanConformFromTemplateInteractiveTool::RebuildPartSlots()
{
	const UMetaHumanSkeletalMeshEditTool* HostTool = EditTool.Get();
	if (!HostTool)
	{
		Properties->PartSlots.Reset();
		return;
	}

	// Carry over selections for parts that still exist.
	TMap<FName, FMetaHumanConformTemplatePartSlot> Existing;
	for (const FMetaHumanConformTemplatePartSlot& PartSlot : Properties->PartSlots)
	{
		Existing.Add(PartSlot.PartName, PartSlot);
	}

	Properties->PartSlots.Reset();
	for (const FName PartName : HostTool->GetOptionalHeadFitPartNames())
	{
		if (const FMetaHumanConformTemplatePartSlot* Previous = Existing.Find(PartName))
		{
			Properties->PartSlots.Add(*Previous);
			continue;
		}

		FMetaHumanConformTemplatePartSlot PartSlot;
		PartSlot.PartName = PartName;
		Properties->PartSlots.Add(MoveTemp(PartSlot));
	}

	// Seeded here too: RefreshHeadMeshClass early-returns when the head class has not changed.
	for (FMetaHumanConformTemplatePartSlot& PartSlot : Properties->PartSlots)
	{
		PartSlot.bHeadIsStaticMesh = Properties->bHeadIsStaticMesh;
	}
}

bool UMetaHumanConformFromTemplateInteractiveTool::CanConform(FText& OutDisabledReason) const
{
	if (!EditTool.IsValid() || !IsValid(Properties))
	{
		OutDisabledReason = LOCTEXT("CannotConform_NoTool", "The character's editing tool is no longer available.");
		return false;
	}

	// Selection only - runs from Tick, so no loading here. The actions catch load failures.
	//
	// A body selection counts only when the body pass can run: not on a head-only character, and not when
	// isolate is set.
	const bool bBodyPassPossible = HasBodyModel() && !Properties->bIsolateHeadFromBody;
	const bool bHasUsableBody = bBodyPassPossible && Properties->BodyMesh.ToSoftObjectPath().IsValid();
	if (!Properties->HeadMesh.ToSoftObjectPath().IsValid() && !bHasUsableBody)
	{
		if (HasBodyModel() && Properties->bIsolateHeadFromBody)
		{
			OutDisabledReason = LOCTEXT("CannotConform_IsolatedWithoutHead", "Isolate Head From Body conforms the head only, so select a head template or clear that option.");
		}
		else if (HasBodyModel())
		{
			OutDisabledReason = LOCTEXT("CannotConform_NoTemplate", "Select a head or body template to conform to.");
		}
		else
		{
			OutDisabledReason = LOCTEXT("CannotConform_NoHeadTemplate", "Select a head template to conform to.");
		}
		return false;
	}

	OutDisabledReason = FText::GetEmpty();
	return true;
}

bool UMetaHumanConformFromTemplateInteractiveTool::CanImportBodyMesh(FText& OutDisabledReason) const
{
	if (!EditTool.IsValid() || !IsValid(Properties))
	{
		OutDisabledReason = LOCTEXT("CannotImportBodyMesh_NoTool", "The character's editing tool is no longer available.");
		return false;
	}

	if (!HasBodyModel())
	{
		OutDisabledReason = LOCTEXT("CannotImportBodyMesh_NoBodyModel", "This character's body is a fixed mesh, so it has no body shape to import into.");
		return false;
	}

	if (!Properties->BodyMesh.ToSoftObjectPath().IsValid())
	{
		OutDisabledReason = LOCTEXT("CannotImportBodyMesh_NoTemplate", "Select a body template to import the mesh from.");
		return false;
	}

	OutDisabledReason = FText::GetEmpty();
	return true;
}

bool UMetaHumanConformFromTemplateInteractiveTool::CanImportBodyJoints(FText& OutDisabledReason) const
{
	using namespace UE::MetaHuman::ConformFromTemplate::Private;

	if (!CanImportBodyMesh(OutDisabledReason))
	{
		return false;
	}

	// Joints come from the template's skeleton or rig, so a static-mesh body has none to offer.
	const UClass* BodyJointClasses[] = { USkeletalMesh::StaticClass(), UDNA::StaticClass() };
	const bool bBodyHasJoints = IsAssetOfAnyClass(Properties->BodyMesh.ToSoftObjectPath(), BodyJointClasses);
	if (!bBodyHasJoints)
	{
		OutDisabledReason = LOCTEXT("CannotImportBodyJoints_NotSkeletal", "Select a skeletal mesh or DNA body template to import joints from.");
		return false;
	}

	OutDisabledReason = FText::GetEmpty();
	return true;
}

void UMetaHumanConformFromTemplateInteractiveTool::Conform()
{
	using namespace UE::MetaHuman::ConformFromTemplate::Private;

	FText DisabledReason;
	if (!CanConform(DisabledReason))
	{
		return;
	}

	UMetaHumanSkeletalMeshEditTool* HostTool = EditTool.Get();

	FScopedSlowTask SlowTask(1.0f, LOCTEXT("ConformProgress", "Conforming to template..."));
	SlowTask.MakeDialog();
	SlowTask.EnterProgressFrame(1.0f);

	// Isolate suppresses the body pass, so the body template is out of scope.
	const EConformTemplateScope Scope = Properties->bIsolateHeadFromBody
		? EConformTemplateScope::HeadAndParts
		: EConformTemplateScope::HeadBodyAndParts;

	// Refused as a whole: proceeding would apply and commit only the parts that loaded.
	TArray<FSoftObjectPath> FailedToLoad;
	const UMetaHumanSkeletalMeshEditTool::FConformFromTemplateParams Params = MakeConformParams(*Properties, Scope, FailedToLoad);
	if (!FailedToLoad.IsEmpty())
	{
		LogFailedTemplateLoads(FailedToLoad);
		GetToolManager()->DisplayMessage(GetFailedToLoadMessageText(FailedToLoad), EToolMessageLevel::UserError);
		return;
	}

	const UMetaHumanSkeletalMeshEditTool::FConformFromTemplateResult Result = HostTool->ConformFromTemplate(Params);

	FText ErrorMessage;
	if (Result.bHeadAttempted && Result.HeadStatus != UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
	{
		ErrorMessage = UMetaHumanSkeletalMeshEditTool::GetImportErrorText(Result.HeadStatus);
	}
	else if (Result.bBodyAttempted && Result.BodyStatus != UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
	{
		ErrorMessage = UMetaHumanSkeletalMeshEditTool::GetImportErrorText(Result.BodyStatus);
	}

	// Committed even alongside a failure of the other part: the applied half is already live.
	if (Result.bAnyChangeApplied)
	{
		HostTool->Commit(LOCTEXT("ConformTransaction", "Conform From Template"));
	}

	GetToolManager()->DisplayMessage(ErrorMessage, EToolMessageLevel::UserError);
}

void UMetaHumanConformFromTemplateInteractiveTool::ImportBodyMesh()
{
	using namespace UE::MetaHuman::ConformFromTemplate::Private;

	FText DisabledReason;
	if (!CanImportBodyMesh(DisabledReason))
	{
		return;
	}

	UMetaHumanSkeletalMeshEditTool* HostTool = EditTool.Get();

	FScopedSlowTask SlowTask(1.0f, LOCTEXT("ImportBodyMeshProgress", "Importing body mesh from template..."));
	SlowTask.MakeDialog();
	SlowTask.EnterProgressFrame(1.0f);

	// The head template is in scope here: it participates in the body conform, placing the neck seam.
	TArray<FSoftObjectPath> FailedToLoad;
	const UMetaHumanSkeletalMeshEditTool::FConformFromTemplateParams Params = MakeConformParams(*Properties, EConformTemplateScope::BodyWithHead, FailedToLoad);
	if (!FailedToLoad.IsEmpty())
	{
		LogFailedTemplateLoads(FailedToLoad);
		GetToolManager()->DisplayMessage(GetFailedToLoadMessageText(FailedToLoad), EToolMessageLevel::UserError);
		return;
	}

	const UMetaHumanSkeletalMeshEditTool::EImportErrorCode ErrorCode = HostTool->ImportBodyMeshFromTemplate(Params);

	if (ErrorCode == UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
	{
		HostTool->Commit(LOCTEXT("ImportBodyMeshTransaction", "Import Body Mesh From Template"));

		GetToolManager()->DisplayMessage(FText::GetEmpty(), EToolMessageLevel::UserError);
		return;
	}

	GetToolManager()->DisplayMessage(UMetaHumanSkeletalMeshEditTool::GetImportErrorText(ErrorCode), EToolMessageLevel::UserError);
}

void UMetaHumanConformFromTemplateInteractiveTool::ImportBodyJoints()
{
	using namespace UE::MetaHuman::ConformFromTemplate::Private;

	FText DisabledReason;
	if (!CanImportBodyJoints(DisabledReason))
	{
		return;
	}

	UMetaHumanSkeletalMeshEditTool* HostTool = EditTool.Get();

	FScopedSlowTask SlowTask(1.0f, LOCTEXT("ImportBodyJointsProgress", "Importing body joints from template..."));
	SlowTask.MakeDialog();
	SlowTask.EnterProgressFrame(1.0f);

	// Joints come from the body template's skeleton alone.
	TArray<FSoftObjectPath> FailedToLoad;
	const UMetaHumanSkeletalMeshEditTool::FConformFromTemplateParams Params = MakeConformParams(*Properties, EConformTemplateScope::BodyOnly, FailedToLoad);
	if (!FailedToLoad.IsEmpty())
	{
		LogFailedTemplateLoads(FailedToLoad);
		GetToolManager()->DisplayMessage(GetFailedToLoadMessageText(FailedToLoad), EToolMessageLevel::UserError);
		return;
	}

	const UMetaHumanSkeletalMeshEditTool::EImportErrorCode ErrorCode = HostTool->ImportBodyJointsFromTemplate(Params);

	if (ErrorCode == UMetaHumanSkeletalMeshEditTool::EImportErrorCode::Success)
	{
		HostTool->Commit(LOCTEXT("ImportBodyJointsTransaction", "Import Body Joints From Template"));

		GetToolManager()->DisplayMessage(FText::GetEmpty(), EToolMessageLevel::UserError);
		return;
	}

	GetToolManager()->DisplayMessage(UMetaHumanSkeletalMeshEditTool::GetImportErrorText(ErrorCode), EToolMessageLevel::UserError);
}

#undef LOCTEXT_NAMESPACE

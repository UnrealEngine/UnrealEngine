// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/Assembly/CharacterEditAssemblyInteractiveTool.h"

#include "Tools/Assembly/CharacterEditAssemblyBuildInputAPI.h"

#include "Algo/Transform.h"
#include "Algo/Contains.h"
#include "Algo/Find.h"
#include "IContentBrowserSingleton.h"
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"
#include "CharacterEditToolsLog.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Modules/ModuleManager.h"
#include "Misc/SlowTask.h"
#include "Templates/SharedPointer.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Assembly/CharacterEditAssemblyTool.h"
#include "MetaHumanCollectionPipeline.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditAssemblyInteractiveTool)

#define LOCTEXT_NAMESPACE "CharacterEditAssemblyInteractiveTool"

namespace UE::CharacterEditPipelineTools::Private
{
	/** Mirrors host-owned assembly settings into the tool's details panel properties without rebuilding the view. */
	void SyncAssemblySettingsFromHost(
		UCharacterEditAssemblyToolProperties& InProperties,
		const UCharacterEditAssemblyTool& InHostTool,
		TFunctionRef<bool()> InCanBakeAppearance)
	{
		InProperties.PipelineClass = InHostTool.AssemblyState.SelectedPipelineClass;
		InProperties.Appearance = InHostTool.AssemblyState.AppearanceName;
		InProperties.bBakeMaterials = InHostTool.AssemblyState.bBakeMaterials;
		// Evaluated after Appearance is updated because CanBakeAppearance reads Properties->Appearance.
		InProperties.bCanBakeAppearance = InCanBakeAppearance();
		InProperties.UnpackFolderPath.Path = InHostTool.AssemblyState.UnpackFolderPath.IsEmpty()
			? GetDefault<UCharacterEditAssemblyToolProperties>()->UnpackFolderPath.Path
			: InHostTool.AssemblyState.UnpackFolderPath;
	}

	/** Reports RunAssembly's outcome as a toast, with a link to the destination folder on success. */
	void ShowRunAssemblyNotification(bool bSucceeded, const FText& CharacterName, const FString& DestinationFolder)
	{
		FNotificationInfo Info(bSucceeded
			? FText::Format(LOCTEXT("RunAssemblySucceeded", "Assembled character '{0}'."), CharacterName)
			: FText::Format(LOCTEXT("RunAssemblyFailed", "Failed to assemble character '{0}'. See the Output Log for details."), CharacterName));

		Info.ExpireDuration = 5.0f;
		Info.bFireAndForget = true;
		Info.bUseSuccessFailIcons = true;

		// Only on success: a failed run may not have written the folder, and pointing at a missing path
		// does nothing.
		if (bSucceeded)
		{
			Info.HyperlinkText = LOCTEXT("RunAssemblyShowInContentBrowser", "Show in Content Browser");
			Info.Hyperlink = FSimpleDelegate::CreateLambda(
				[DestinationFolder]()
				{
					IContentBrowserSingleton::Get().SyncBrowserToFolders({ DestinationFolder });
				});
		}

		if (const TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Notification->SetCompletionState(bSucceeded ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}
}

TArray<UClass*> UCharacterEditAssemblyToolProperties::GetAllowedPipelineClasses() const
{
	TArray<UClass*> AllowedPipelines;

	const UCharacterEditAssemblyInteractiveTool* Tool = OwningTool.Get();
	if (!IsValid(Tool))
	{
		return AllowedPipelines;
	}

	const UCharacterEditAssemblyTool* AssemblyTool = Tool->HostTool.Get();
	if (!IsValid(AssemblyTool))
	{
		return AllowedPipelines;
	}

	const TSubclassOf<UMetaHumanCollectionPipeline> PipelineBaseClass = AssemblyTool->PipelineBaseClass;
	
	if (PipelineBaseClass)
	{
		AllowedPipelines.Add(PipelineBaseClass);
	}

	return AllowedPipelines;
}

TArray<FPropertyTextFName> UCharacterEditAssemblyToolProperties::GetAppearanceOptions() const
{
	TArray<FPropertyTextFName> AppearanceOptions;

	const UCharacterEditAssemblyInteractiveTool* Tool = OwningTool.Get();
	if (!IsValid(Tool))
	{
		return AppearanceOptions;
	}

	const UCharacterEditAssemblyBuildInputAPI* BuildInputAPI = Tool->BuildInputAPI.Get();
	if (!IsValid(BuildInputAPI))
	{
		return AppearanceOptions;
	}

	const TArray<UCharacterEditAssemblyBuildInputAPI::FAppearanceOption> Appearances = BuildInputAPI->GetAppearanceOptions();

	// FPropertyTextFName, not a plain FName: GetOptions drops the display name for a TArray<FName>, and
	// only the paired form lets the combobox show one and store the other.
	AppearanceOptions.Reserve(Appearances.Num());
	Algo::Transform(Appearances, AppearanceOptions,
		[](const UCharacterEditAssemblyBuildInputAPI::FAppearanceOption& Appearance)
		{
			return FPropertyTextFName
			{ 
				.ValueString = Appearance.Key,
				.DisplayName = Appearance.DisplayName
			};
		});

	return AppearanceOptions;
}

bool UCharacterEditAssemblyInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	if (!IsValid(SceneState.ToolManager))
	{
		return false;
	}

	// Buildable only after the host publishes the named tool to the registry.
	UContextObjectStore* ContextObjectStore = SceneState.ToolManager->GetContextObjectStore();

	if (!IsValid(ContextObjectStore))
	{
		return false;
	}

	if (const UCharacterEditToolRegistry* Registry = ContextObjectStore->FindContext<UCharacterEditToolRegistry>())
	{
		return Registry->Contains(ToolName);
	}

	return false;
}

UInteractiveTool* UCharacterEditAssemblyInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UCharacterEditAssemblyInteractiveTool* Tool = NewObject<UCharacterEditAssemblyInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->DisplayName = DisplayName;
	return Tool;
}

void UCharacterEditAssemblyInteractiveTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(DisplayName);

	if (!IsValid(GetToolManager()))
	{
		return;
	}

	UContextObjectStore* ContextObjectStore = GetToolManager()->GetContextObjectStore();

	if (!IsValid(ContextObjectStore))
	{
		return;
	}

	// Resolves the host-owned assembly model from the registry by ToolName.
	if (const UCharacterEditToolRegistry* Registry = ContextObjectStore->FindContext<UCharacterEditToolRegistry>())
	{
		HostTool = Registry->Find<UCharacterEditAssemblyTool>(ToolName);
	}

	// Optional, unlike the host tool: a host publishes one only if it has a build input to supply.
	// Resolved once here, not per run -- the store's contents are fixed for the mode's lifetime, and it
	// is the input the API produces that is per-run, not the API itself.
	BuildInputAPI = ContextObjectStore->FindContext<UCharacterEditAssemblyBuildInputAPI>();

	Properties = NewObject<UCharacterEditAssemblyToolProperties>(this);
	Properties->OwningTool = this;
	AddToolPropertySource(Properties);

	RefreshPropertiesFromHost();

	// The host's selection can change under the panel: re-seeded from the asset, or restored by undo. Only a changed
	// pipeline instance refreshes it, since the host also notifies as a run starts and ends, and a refresh rebuilds the
	// details rows, losing a field the user is typing in. The other rows show a new value without one.
	if (IsValid(HostTool))
	{
		HostTool->OnChanged.AddWeakLambda(this, [this](FConstStructView)
		{
			if (!IsValid(Properties) || !IsValid(HostTool))
			{
				return;
			}
			if (Properties->Pipeline != HostTool->GetSelectedPipelineInstance())
			{
				RefreshPropertiesFromHost();
				return;
			}
			UE::CharacterEditPipelineTools::Private::SyncAssemblySettingsFromHost(
				*Properties, *HostTool, [this]() { return CanBakeAppearance(); });
		});
	}
}

void UCharacterEditAssemblyInteractiveTool::RefreshPropertiesFromHost()
{
	if (!IsValid(Properties) || !IsValid(HostTool))
	{
		return;
	}

	UE::CharacterEditPipelineTools::Private::SyncAssemblySettingsFromHost(
		*Properties, *HostTool, [this]() { return CanBakeAppearance(); });

	// Seeded only when unset, unlike the fields above: this one is the user's to edit and nothing pushes
	// it back to the host, so overwriting it on every refresh would discard their choice.
	if (Properties->CharacterName.IsNone())
	{
		Properties->CharacterName = FName{ *HostTool->CharacterName };
	}

	// The host owns the instance; this only points at it. Pipeline has no edit specifier, so there is no
	// panel row to keep in sync -- this is only for code that reads Properties->Pipeline directly.
	Properties->Pipeline = HostTool->GetSelectedPipelineInstance();

	// PipelineClass and Appearance are read back after a rejected pick too, so the panel must re-show
	// them even when nothing changed. The widget force-refreshes its details view off this delegate.
	NotifyOfPropertyChangeByTool(Properties);
}

void UCharacterEditAssemblyInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	Super::OnPropertyModified(PropertySet, Property);

	if (PropertySet != Properties || !Property || !IsValid(HostTool))
	{
		return;
	}

	const FName PropertyName = Property->GetFName();

	// Push persistent state back to the host. The pipeline's own properties already mutate the host's
	// instance in place.
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UCharacterEditAssemblyToolProperties, PipelineClass))
	{
		HostTool->SetSelectedPipelineClass(Properties->PipelineClass);

		// Re-read rather than assume the set took: the host rejects classes it does not offer, and creates
		// the configured instance the panel now has to show.
		RefreshPropertiesFromHost();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCharacterEditAssemblyToolProperties, Appearance))
	{
		// No refresh: the host takes the key unvalidated. The Bake Materials row's visibility follows bCanBakeAppearance
		// without rebuilding the panel.
		HostTool->SetAppearanceName(Properties->Appearance);
		Properties->bCanBakeAppearance = CanBakeAppearance();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCharacterEditAssemblyToolProperties, bBakeMaterials))
	{
		HostTool->SetBakeMaterials(Properties->bBakeMaterials);
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(UCharacterEditAssemblyToolProperties, UnpackFolderPath)
		|| PropertyName == GET_MEMBER_NAME_CHECKED(FDirectoryPath, Path))
	{
		HostTool->SetUnpackFolderPath(Properties->UnpackFolderPath.Path);
	}
}

bool UCharacterEditAssemblyInteractiveTool::IsAppearanceValid() const
{
	if (!IsValid(HostTool) || !IsValid(BuildInputAPI))
	{
		return true;
	}

	const TArray<UCharacterEditAssemblyBuildInputAPI::FAppearanceOption> Options = BuildInputAPI->GetAppearanceOptions();

	// None is only a legitimate pick when there is nothing to pick from. Once the API offers options, an
	// explicit selection is required like any other -- MakeBuildInput's own fallback for None is not
	// what a caller here wants.
	if (Options.IsEmpty())
	{
		return true;
	}

	// Read from the host, which holds the selection: listeners to the host's OnChanged can ask before this tool's
	// own listener has copied a changed appearance onto Properties.
	return Algo::ContainsBy(Options, HostTool->AssemblyState.AppearanceName, &UCharacterEditAssemblyBuildInputAPI::FAppearanceOption::Key);
}

bool UCharacterEditAssemblyInteractiveTool::CanBakeAppearance() const
{
	if (!Properties || !BuildInputAPI)
	{
		return false;
	}

	const TArray<UCharacterEditAssemblyBuildInputAPI::FAppearanceOption> Options = BuildInputAPI->GetAppearanceOptions();
	const UCharacterEditAssemblyBuildInputAPI::FAppearanceOption* Option = Algo::FindBy(Options, Properties->Appearance, &UCharacterEditAssemblyBuildInputAPI::FAppearanceOption::Key);
	return Option && Option->bSupportsBaking;
}

void UCharacterEditAssemblyInteractiveTool::RunAssembly()
{
	if (!IsValid(HostTool) || !IsValid(Properties))
	{
		return;
	}

	// bUnpackAssets and UnpackPathMode are not user choices: this shell always writes the character out,
	// and Absolute is the only mode the transient scratch Collection can resolve (see IsValidUnpackRoot).
	// Only the destination is left for the user to pick.
	//
	// bPinCharacterSelections likewise: this shell assembles the one open character, so only the items
	// its Instance selected belong in the output. A caller wanting the whole wardrobe can leave it clear.
	UCharacterEditAssemblyTool::FRunPipelineParams RunParams;
	RunParams.bPinCharacterSelections = true;
	RunParams.bUnpackAssets = true;
	RunParams.UnpackPathMode = EMetaHumanCharacterUnpackPathMode::Absolute;
	RunParams.UnpackFolderPath = Properties->UnpackFolderPath.Path;

	// Left empty when the user cleared the field; the host resolves that back to the character's own name.
	RunParams.CharacterNameOverride = Properties->CharacterName.IsNone() ? FString() : Properties->CharacterName.ToString();

	// Asks the host for the build input rather than assembling one here: the struct is pipeline-specific
	// and comes from the host's asset, neither of which this shell can see. Left unset when no host
	// published an API -- fine for a pipeline that needs none, and Build's own problem otherwise.
	if (IsValid(BuildInputAPI))
	{
		const UCharacterEditAssemblyBuildInputAPI::FBuildInputRequest Request =
		{
			.AppearanceKey = Properties->Appearance,
			.bBakeMaterials = Properties->bBakeMaterials && CanBakeAppearance(),
		};
		RunParams.BuildInput = BuildInputAPI->MakeBuildInput(Request);
	}
	else
	{
		UE_LOGF(LogCharacterEditTools, Display,
			"RunAssembly: no build-input API published for ToolName '%ls'; running with an empty build input",
			*ToolName.ToString());
	}

	// Mirrors RunPipeline's own fallback: an empty override means the host's character name, not a
	// nameless one.
	const FString DisplayedCharacterName = RunParams.CharacterNameOverride.IsEmpty() ? HostTool->CharacterName : RunParams.CharacterNameOverride;
	const FText CharacterNameText = FText::FromString(DisplayedCharacterName);

	// Recomputed rather than read back from the run: RunPipeline appends the character name on a
	// throwaway Collection that is gone by the time completion fires. Keep in step with its UnpackFolderPath.
	const FString DestinationFolder = UCharacterEditAssemblyTool::ResolveUnpackFolderPath(RunParams.UnpackFolderPath) / DisplayedCharacterName;

	// Shared, and torn down by an explicit Destroy, not by this handle dying: a delegate copies its functor,
	// so several copies exist and none going away alone reaches a zero refcount. FSlowTask has no
	// destructor, so this relies on the run always reporting completion.
	const FText SlowTaskMessage = FText::Format(LOCTEXT("RunAssemblyProgress", "Assembling character '{0}'..."), CharacterNameText);
	const TSharedRef<FSlowTask> SlowTask = MakeShared<FSlowTask>(1.f, SlowTaskMessage);
	SlowTask->Initialize();

	// Delayed, not immediate: the run is fast today, and a dialog for a sub-second operation would just
	// flash on screen. This starts showing on its own once assembly is slow enough to warrant it.
	SlowTask->MakeDialogDelayed(1.f);
	SlowTask->EnterProgressFrame(1.f);

	HostTool->RunPipeline(RunParams, UCharacterEditAssemblyTool::FOnRunPipelineComplete::CreateLambda(
		[SlowTask, CharacterNameText, DestinationFolder](EMetaHumanBuildStatus Status)
		{
			// Closes the dialog before the notification, so the toast doesn't surface behind it.
			SlowTask->Destroy();

			const bool bSucceeded = Status == EMetaHumanBuildStatus::Succeeded;
			
			UE::CharacterEditPipelineTools::Private::ShowRunAssemblyNotification(bSucceeded, CharacterNameText, DestinationFolder);
		}));
}

void UCharacterEditAssemblyInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (IsValid(Properties))
	{
		// OwningTool is weak and does not need clearing for GC; nulled anyway so a late call hits nullptr
		// instead of a shutting-down tool. Pipeline is a strong reference and does need clearing, so this
		// tool does not keep the host's instance alive once the panel is gone.
		Properties->OwningTool = nullptr;
		Properties->Pipeline = nullptr;
	}
	Properties = nullptr;

	if (IsValid(HostTool))
	{
		HostTool->OnChanged.RemoveAll(this);
	}
	HostTool = nullptr;
	BuildInputAPI = nullptr;

	Super::Shutdown(ShutdownType);
}

#undef LOCTEXT_NAMESPACE

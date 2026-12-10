// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SBuildSelectionBeta.h"
#include "DesktopPlatformModule.h"
#include "Dialog/DialogCommands.h"
#include "Dialog/SCustomDialog.h"
#include "Experimental/ZenServerInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/Timespan.h"
#include "Misc/UProjectInfo.h"
#include "Modules/BuildVersion.h"
#include "BuildDownloadSpaceEstimator.h"
#include "SBuildDownloadPreview.h"
#include "SBuildTransferFilters.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Tasks/Task.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "SBuildArtifactContentsViewer.h"
#include "SBuildArtifactMetadataViewer.h"
#include "ZenBuildUtils.h"
#include "ZenWidgetTasks.h"

#define LOCTEXT_NAMESPACE "BuildSelectionBeta"

namespace
{
	namespace FBetaBuildGroupIds
	{
		const FName ColCheck = TEXT("Check");
		const FName ColName = TEXT("Name");
		const FName ColCommit = TEXT("Commit");
		const FName ColCategory = TEXT("Category");
		const FName ColCreated = TEXT("Created");
	}

	TSharedRef<SWidget> MakeMissingFromSomeBuildsIndicator()
	{
		return SNew(SImage)
			.Image(FAppStyle::Get().GetBrush("Icons.ErrorWithColor"))
			.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
			.ToolTipText(LOCTEXT("MissingArtifactTooltip", "Warning: not all builds selected contain this"));
	}

	FText FormatRelativeTime(const FDateTime& InTime)
	{
		const FTimespan Elapsed = FDateTime::UtcNow() - InTime;
		const double TotalMinutes = Elapsed.GetTotalMinutes();
		const double TotalHours = Elapsed.GetTotalHours();
		const double TotalDays = Elapsed.GetTotalDays();

		if (TotalMinutes < 1.0)
		{
			return LOCTEXT("RelativeTime_LessThanAMinute", "less than a minute ago");
		}
		else if (TotalMinutes < 60.0)
		{
			const int32 Minutes = FMath::FloorToInt32(TotalMinutes);
			return FText::Format(LOCTEXT("RelativeTime_MinutesAgo", "{0} {0}|plural(one=minute,other=minutes) ago"), Minutes);
		}
		else if (TotalHours < 24.0)
		{
			const int32 Hours = FMath::FloorToInt32(TotalHours);
			return FText::Format(LOCTEXT("RelativeTime_HoursAgo", "{0} {0}|plural(one=hour,other=hours) ago"), Hours);
		}
		else if (TotalDays < 14.0)
		{
			const int32 Days = FMath::FloorToInt32(TotalDays);
			return FText::Format(LOCTEXT("RelativeTime_DaysAgo", "{0} {0}|plural(one=day,other=days) ago"), Days);
		}
		else
		{
			const int32 Weeks = FMath::FloorToInt32(TotalDays / 7.0);
			return FText::Format(LOCTEXT("RelativeTime_WeeksAgo", "{0} {0}|plural(one=week,other=weeks) ago"), Weeks);
		}
	}

	bool IsDefaultBuildPart(FStringView PartName)
	{
		return PartName.Equals(TEXTVIEW("default"), ESearchCase::IgnoreCase);
	}

	// The default part plus the selected parts that are available
	TArray<FString> SelectBuildPartsToDownload(TConstArrayView<FString> AvailablePartNames, const TSet<FString>& SelectedPartNames)
	{
		TArray<FString> PartNames;
		for (const FString& PartName : AvailablePartNames)
		{
			if (IsDefaultBuildPart(PartName) || SelectedPartNames.Contains(PartName))
			{
				PartNames.Add(PartName);
			}
		}
		return PartNames;
	}

	// Folder or oplog name for a build: its cook platform, falling back to the artifact name
	FString GetBuildDestinationPlatformName(const UE::Zen::Build::FBuildServiceInstance::FBuildRecord& BuildRecord, const FString& ArtifactName)
	{
		if (FCbFieldView CookPlatformField = BuildRecord.Metadata["cookPlatform"]; CookPlatformField.HasValue() && !CookPlatformField.HasError())
		{
			return FString(WriteToString<64>(CookPlatformField.AsString()));
		}
		return ArtifactName;
	}
}

class SBuildGroupBetaTableRow : public SMultiColumnTableRow<FBuildSelectionBuildGroupPtr>
{
public:
	SLATE_BEGIN_ARGS(SBuildGroupBetaTableRow) {}
		SLATE_ARGUMENT(const TSet<FBuildSelectionBuildGroupPtr>*, CheckedSet)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView, FBuildSelectionBuildGroupPtr InBuildGroup,
		SBuildSelectionBeta* InOwner)
	{
		BuildGroup = InBuildGroup;
		CheckedSet = InArgs._CheckedSet;
		Owner = InOwner;
		SMultiColumnTableRow<FBuildSelectionBuildGroupPtr>::Construct(FSuperRowType::FArguments(), InOwnerTableView);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		if (ColumnName == FBetaBuildGroupIds::ColCheck)
		{
			return SNew(SBox)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]()
					{
						return (CheckedSet && CheckedSet->Contains(BuildGroup))
							? ECheckBoxState::Checked
							: ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
					{
						if (Owner)
						{
							Owner->OnBuildGroupCheckStateChanged(NewState, BuildGroup);
						}
					})
				];
		}
		else if (ColumnName == FBetaBuildGroupIds::ColName)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.Padding(1.f, 1.f)
				[
					SNew(STextBlock).Text(FText::FromString(BuildGroup->DisplayName))
				];
		}
		else if (ColumnName == FBetaBuildGroupIds::ColCommit)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.Padding(1.f, 1.f)
				[
					SNew(STextBlock).Text(FText::FromString(BuildGroup->CommitIdentifier))
				];
		}
		else if (ColumnName == FBetaBuildGroupIds::ColCategory)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.Padding(1.f, 1.f)
				[
					SNew(STextBlock).Text(FText::FromString(BuildGroup->Category))
				];
		}
		else if (ColumnName == FBetaBuildGroupIds::ColCreated)
		{
			if (BuildGroup->CreatedAt.GetTicks() != 0)
			{
				FText RelativeTime = FormatRelativeTime(BuildGroup->CreatedAt);
				FText AbsoluteTime = FText::AsDateTime(BuildGroup->CreatedAt, EDateTimeStyle::Short, EDateTimeStyle::Short, FString(), FInternationalization::Get().GetCulture(FPlatformMisc::GetDefaultLocale()));
				return SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.Padding(1.f, 1.f)
					[
						SNew(STextBlock).Text(FText::Format(LOCTEXT("BuildGroupCreatedFmt", "{0} ({1})"), RelativeTime, AbsoluteTime))
					];
			}
		}

		return SNullWidget::NullWidget;
	}

private:
	FBuildSelectionBuildGroupPtr BuildGroup;
	const TSet<FBuildSelectionBuildGroupPtr>* CheckedSet = nullptr;
	SBuildSelectionBeta* Owner = nullptr;
};

TPair<FRegexPattern, SBuildSelectionBeta::FKnownBuildType> SBuildSelectionBeta::MakeKnownBuildTypePattern(const FStringView InPattern, EBuildType Type, FText&& InText, int InDefaultSelectionOrdering)
{
	FString Pattern(InPattern);
	return TPair<FRegexPattern, FKnownBuildType>(Pattern, FKnownBuildType{Type, MoveTemp(InText), InDefaultSelectionOrdering});
}

SBuildSelectionBeta::EBuildType SBuildSelectionBeta::GetSelectedBuildType() const
{
	if (!SelectedBuildType)
	{
		return EBuildType::Unknown;
	}
	for (const TPair<FRegexPattern, FKnownBuildType>& KnownBuildTypeItem : KnownBuildTypePatterns)
	{
		FRegexMatcher Matcher(KnownBuildTypeItem.Key, *SelectedBuildType);
		if (Matcher.FindNext())
		{
			return KnownBuildTypeItem.Value.Type;
		}
	}
	return EBuildType::Unknown;
}

FText SBuildSelectionBeta::ConvertBuildTypeToText(const FString& InBuildType)
{
	for (const TPair<FRegexPattern, FKnownBuildType>& KnownBuildTypeItem : KnownBuildTypePatterns)
	{
		FRegexMatcher Matcher(KnownBuildTypeItem.Key, InBuildType);
		if (Matcher.FindNext())
		{
			FString OptionalCaptureGroupString = Matcher.GetCaptureGroup(1);
			if (OptionalCaptureGroupString.IsEmpty())
			{
				return KnownBuildTypeItem.Value.UserText;
			}
			return FText::Format(LOCTEXT("KnownBuildTypeWithCaptureGroupFormat", "{0} ({1})"), KnownBuildTypeItem.Value.UserText, FText::FromString(OptionalCaptureGroupString));
		}
	}
	return FText::FromString(InBuildType);
}

int SBuildSelectionBeta::ConvertBuildTypeToDefaultSelectionOrdering(const FString& InBuildType)
{
	for (const TPair<FRegexPattern, FKnownBuildType>& KnownBuildTypeItem : KnownBuildTypePatterns)
	{
		FRegexMatcher Matcher(KnownBuildTypeItem.Key, InBuildType);
		if (Matcher.FindNext())
		{
			return KnownBuildTypeItem.Value.DefaultSelectionOrdering;
		}
	}
	return 0;
}

void SBuildSelectionBeta::OnSupportLinkClicked(const FSlateHyperlinkRun::FMetadata& Metadata)
{
	if (const FString* Url = Metadata.Find(TEXT("href")))
	{
		FPlatformProcess::LaunchURL(**Url, nullptr, nullptr);
	}
}

bool SBuildSelectionBeta::HasConnectionFailure() const
{
	// A user-instigated Refresh() after a failed connection should read as loading, not as the stale failure,
	// until its completion flips bHasCompletedInitialRefresh and the footer shows the real result.
	if (bHasCompletedInitialRefresh.load(std::memory_order_relaxed) || bUserRefreshInFlight.load(std::memory_order_relaxed))
	{
		return false;
	}
	const TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = ConnectionStateSource.Pin();
	return ServiceInstance.IsValid() && ServiceInstance->GetConnectionState() == UE::Zen::Build::FBuildServiceInstance::EConnectionState::ConnectionFailed;
}

void SBuildSelectionBeta::SetUserSelectedDestination(const FStringView InDestination)
{
	using namespace UE::BuildSelection::Internal;
	EBuildType BuildType = GetSelectedBuildType();
	int BuildTypeIndex = (int)BuildType;
	UserSelectedDestinations[BuildTypeIndex] = InDestination;

	if (BuildType != EBuildType::Oplog)
	{
		for (const TPair<FString, FString>& EngineInstallation : EngineInstallations)
		{
			if (FPaths::IsUnderDirectory(UserSelectedDestinations[BuildTypeIndex], EngineInstallation.Value))
			{
				WriteSetting(TEXT("UserSelectedEngineInstallation"), EngineInstallation.Key);
				SetUserSelectedProjectDictionaryRoot(EngineInstallation.Value);
				break;
			}
		}
	}

	WriteSetting(LexToString(BuildType), TEXT("UserSelectedDestination"), InDestination);
}

FString SBuildSelectionBeta::GetUserSelectedDestination() const
{
	return GetUserSelectedDestination(GetSelectedBuildType());
}

FString SBuildSelectionBeta::GetUserSelectedDestination(EBuildType BuildType) const
{
	int BuildTypeIndex = (int)BuildType;
	return BuildType == EBuildType::Oplog ? SanitizeForZenId(UserSelectedDestinations[BuildTypeIndex]) : SanitizeForPath(UserSelectedDestinations[BuildTypeIndex]);
}

FString SBuildSelectionBeta::GetDefaultDestination() const
{
	return GetDefaultDestination(GetSelectedBuildType(), SelectedProject.IsValid() ? *SelectedProject : FString());
}

FString SBuildSelectionBeta::GetDefaultDestination(EBuildType BuildType, const FString& Project) const
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	FString ProjectFilename;
	if (!Project.IsEmpty())
	{
		ProjectFilename = FUProjectDictionary::GetDefault().GetProjectPathForGame(*Project);

		if (ProjectFilename.IsEmpty() && UserSelectedProjectDictionary)
		{
			ProjectFilename = UserSelectedProjectDictionary->GetProjectPathForGame(*Project);
		}

		if (ProjectFilename.IsEmpty() && FallbackProjectDictionary)
		{
			ProjectFilename = FallbackProjectDictionary->GetProjectPathForGame(*Project);
		}
	}

	if (ProjectFilename.IsEmpty())
	{
		if (BuildType == EBuildType::Oplog)
		{
			if (!Project.IsEmpty())
			{
				return Project;
			}
			else
			{
				return TEXT("DownloadedBuilds");
			}
		}

		FString DownloadBase;
		if (!UserSelectedProjectDictionaryRootDir.IsEmpty())
		{
			DownloadBase = UserSelectedProjectDictionaryRootDir;
		}
		else if (!FallbackProjectDictionaryRootDir.IsEmpty())
		{
			DownloadBase = FallbackProjectDictionaryRootDir;
		}
		else
		{
			DownloadBase = FPaths::EngineSavedDir();
		}

		return PlatformFile.ConvertToAbsolutePathForExternalAppForRead(
				*FPaths::Combine(DownloadBase, TEXT("DownloadedBuilds"))
			);
	}

	return ComputeDestinationForProjectFile(BuildType, ProjectFilename);
}

FString SBuildSelectionBeta::ComputeDestinationForProjectFile(EBuildType BuildType, const FString& ProjectFilename)
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	switch (BuildType)
	{
	case EBuildType::StagedBuild:
		return PlatformFile.ConvertToAbsolutePathForExternalAppForRead(
				*FPaths::Combine(FPaths::GetPath(ProjectFilename), TEXT("Saved"), TEXT("StagedBuilds"))
			);
	case EBuildType::PackagedBuild:
		return PlatformFile.ConvertToAbsolutePathForExternalAppForRead(
				*FPaths::Combine(FPaths::GetPath(ProjectFilename), TEXT("Saved"), TEXT("Packages"))
			);
	case EBuildType::Oplog:
		return FApp::GetZenStoreProjectIdForProject(ProjectFilename);
	}
	return PlatformFile.ConvertToAbsolutePathForExternalAppForRead(
				*FPaths::Combine(FPaths::GetPath(ProjectFilename), TEXT("Saved"), TEXT("DownloadedBuilds"))
			);
}

FString SBuildSelectionBeta::GetEffectiveDestination() const
{
	return GetEffectiveDestination(GetSelectedBuildType(), SelectedProject.IsValid() ? *SelectedProject : FString());
}

FString SBuildSelectionBeta::GetEffectiveDestination(EBuildType BuildType, const FString& Project) const
{
	FString UserSelectedDestination = GetUserSelectedDestination(BuildType);
	return UserSelectedDestination.IsEmpty() ? GetDefaultDestination(BuildType, Project) : UserSelectedDestination;
}

TArray<TPair<FString, FString>> SBuildSelectionBeta::GetOplogDestinationPresets() const
{
	TArray<TPair<FString, FString>> Presets;

	if (!SelectedProject.IsValid() || SelectedProject->IsEmpty())
	{
		return Presets;
	}

	TSharedPtr<UE::Zen::FZenServiceInstance> ServiceInstance = ZenServiceInstance.Get();
	if (!ServiceInstance.IsValid())
	{
		return Presets;
	}

	const FString& SelectedGame = *SelectedProject;
	TSet<FString> SeenValues;

	// 1) Oplog project ids that already exist on the local zenserver and match the selected project.
	TArray<UE::Zen::FZenProject> Projects;
	if (ServiceInstance->GetProjects(Projects))
	{
		for (const UE::Zen::FZenProject& Project : Projects)
		{
			if (Project.Id.IsEmpty())
			{
				continue;
			}

			// "Matches the currently selected project": compare the game name derived from the
			// project's .uproject file name to the selected project (case-insensitive).
			const FString GameName = FPaths::GetBaseFilename(Project.ProjectFilePath);
			if (!GameName.Equals(SelectedGame, ESearchCase::IgnoreCase))
			{
				continue;
			}

			bool bAlreadyAdded = false;
			SeenValues.Add(Project.Id, &bAlreadyAdded);
			if (bAlreadyAdded)
			{
				continue;
			}

			// key = zenserver project id, value = associated root dir
			Presets.Emplace(Project.Id, Project.RootDir);
		}
	}

	// 2) Potential oplog project ids for the selected project in the known workspaces, even when no
	// oplog exists there yet. The id is computed with the same logic used for the default oplog name
	// (FApp::GetZenStoreProjectIdForProject), so any project already enumerated above dedupes by id.
	CollectWorkspaceProjectPresets(EBuildType::Oplog, SeenValues, Presets);

	Presets.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B)
	{
		return A.Key < B.Key;
	});

	return Presets;
}

TArray<TPair<FString, FString>> SBuildSelectionBeta::GetNonOplogDestinationPresets() const
{
	TArray<TPair<FString, FString>> Presets;
	TSet<FString> SeenValues;

	CollectWorkspaceProjectPresets(GetSelectedBuildType(), SeenValues, Presets);

	Presets.Sort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B)
	{
		return A.Key < B.Key;
	});

	return Presets;
}

void SBuildSelectionBeta::CollectWorkspaceProjectPresets(EBuildType BuildType, TSet<FString>& SeenValues, TArray<TPair<FString, FString>>& OutPresets) const
{
	if (!SelectedProject.IsValid() || SelectedProject->IsEmpty())
	{
		return;
	}

	const FString& SelectedGame = *SelectedProject;

	// Scan a project root for a .uproject matching the selected project. FUProjectDictionary
	// maps a game short-name to its .uproject under the given root, which is exactly the lookup
	// the widget already uses for its other project dictionaries (see GetDefaultDestination).
	auto AddPresetForRoot = [this, BuildType, &SelectedGame, &SeenValues, &OutPresets](const FString& RootDir)
	{
		if (RootDir.IsEmpty())
		{
			return;
		}

		FUProjectDictionary Dictionary(RootDir);
		FString UProjectPath = Dictionary.GetProjectPathForGame(*SelectedGame);
		if (UProjectPath.IsEmpty())
		{
			return;
		}

		// value = computed destination for that root's project (per build type): a download
		// folder for non-oplogs, or the (potential) oplog project id for oplogs.
		FString Value = ComputeDestinationForProjectFile(BuildType, UProjectPath);
		if (Value.IsEmpty())
		{
			return;
		}

		bool bAlreadyAdded = false;
		SeenValues.Add(Value, &bAlreadyAdded);
		if (bAlreadyAdded)
		{
			return;
		}

		OutPresets.Emplace(Value, RootDir);
	};

	// The tool's notion of "workspaces": the discovered engine installations (EnumerateEngineInstallations
	// plus any -WorkspaceRoot), together with the user-selected and fallback dictionary roots. These are
	// the distinct trees in which the selected project may exist. Deduped so each root is scanned once.
	TSet<FString> Roots;
	for (const TPair<FString, FString>& EngineInstallation : EngineInstallations)
	{
		if (!EngineInstallation.Value.IsEmpty())
		{
			Roots.Add(EngineInstallation.Value);
		}
	}
	if (!UserSelectedProjectDictionaryRootDir.IsEmpty())
	{
		Roots.Add(UserSelectedProjectDictionaryRootDir);
	}
	if (!FallbackProjectDictionaryRootDir.IsEmpty())
	{
		Roots.Add(FallbackProjectDictionaryRootDir);
	}

	for (const FString& Root : Roots)
	{
		AddPresetForRoot(Root);
	}
}

TSharedRef<SWidget> SBuildSelectionBeta::MakeDestinationPresetMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	TArray<TPair<FString, FString>> Presets = GetSelectedBuildType() == EBuildType::Oplog
		? GetOplogDestinationPresets()
		: GetNonOplogDestinationPresets();

	// Auto-selection entry (clears user destination to use default)
	MenuBuilder.AddMenuEntry(
		LOCTEXT("DestPresetAuto", "Auto-selection"),
		FText::Format(LOCTEXT("DestPresetAutoTooltip", "Use default: {0}"), FText::FromString(GetDefaultDestination())),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]()
			{
				SetUserSelectedDestination(FStringView());
				RefreshMergedArtifactPanel();
			})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	if (!Presets.IsEmpty())
	{
		MenuBuilder.AddMenuSeparator();

		for (const TPair<FString, FString>& Preset : Presets)
		{
			FString PresetValue = Preset.Key;
			FText Label = FText::FromString(Preset.Key);
			FText Tooltip = Preset.Value.IsEmpty() ? FText() : FText::FromString(Preset.Value);

			MenuBuilder.AddMenuEntry(
				Label,
				Tooltip,
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateLambda([this, PresetValue]()
					{
						SetUserSelectedDestination(PresetValue);
						RefreshMergedArtifactPanel();
					})
				),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}
	}

	return MenuBuilder.MakeWidget();
}

void SBuildSelectionBeta::SetUserSelectedAppendBuildNameToDestination(bool bAppendBuildNameToDestination)
{
	using namespace UE::BuildSelection::Internal;
	EBuildType BuildType = GetSelectedBuildType();
	int BuildTypeIndex = (int)BuildType;
	bAppendBuildNameToDestinations[BuildTypeIndex] = bAppendBuildNameToDestination;

	WriteSetting(LexToString(BuildType), TEXT("UserSelectedAppendBuildNameToDestination"), ::LexToString(bAppendBuildNameToDestination));
}

void SBuildSelectionBeta::SetUserSelectedTransferFilter(const FStringView InIncludeFilter, const FStringView InExcludeFilter)
{
	using namespace UE::BuildSelection::Internal;
	EBuildType BuildType = GetSelectedBuildType();
	int BuildTypeIndex = (int)BuildType;
	UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter = InIncludeFilter;
	UserSelectedTransferFilters[BuildTypeIndex].ExcludeFilter = InExcludeFilter;

	WriteSetting(LexToString(BuildType), TEXT("UserSelectedIncludeFilter"), InIncludeFilter);
	WriteSetting(LexToString(BuildType), TEXT("UserSelectedExcludeFilter"), InExcludeFilter);
}

void SBuildSelectionBeta::OnChooseTransferFilterClicked()
{
	if (!FDialogCommands::IsRegistered())
	{
		FDialogCommands::Register();
	}

	EBuildType BuildType = GetSelectedBuildType();
	int BuildTypeIndex = (int)BuildType;

	TSharedRef<SBuildTransferFilters> TransferFilters = SNew(SBuildTransferFilters)
		.IncludeFilter(MakeShared<FString>(UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter))
		.ExcludeFilter(MakeShared<FString>(UserSelectedTransferFilters[BuildTypeIndex].ExcludeFilter));

	TSharedRef<SCustomDialog> TransferFilterDialog = SNew(SCustomDialog)
		.Title(FText(LOCTEXT("BuildTransferFiltersHeader", "Build Transfer Filter")))
		.Content()
		[
			TransferFilters
		]
		.Buttons({
			SCustomDialog::FButton(LOCTEXT("OK", "OK")),
			SCustomDialog::FButton(LOCTEXT("Cancel", "Cancel"))
		});

	if (TransferFilterDialog->ShowModal() == 0)
	{
		SetUserSelectedTransferFilter(TransferFilters->GetIncludeFilter(), TransferFilters->GetExcludeFilter());
		RefreshMergedArtifactPanel();
	}
}

FReply SBuildSelectionBeta::ExploreDestination_OnClicked()
{
	if (GetSelectedBuildType() == EBuildType::Oplog)
	{
		// Read widget state on the game thread before background Ensure; serialize clicks to avoid duplicate tabs.
		static std::atomic<bool> bOpenInFlight{false};
		if (!bOpenInFlight.exchange(true))
		{
			UE::Zen::TrackWidgetTask(UE::Tasks::Launch(TEXT("BuildSelectionBetaOpenProjectUrl"),
				[Destination = GetEffectiveDestination()]()
				{
					// Missing context permits the seeded endpoint; failed Ensure may have rejected that port's identity.
					UE::Zen::FZenLocalServiceRunContext RunContext;
					uint16 LocalPort = 8558;
					// Queued work must not launch after teardown begins.
					auto IsTearingDown = []() { return IsEngineExitRequested() || UE::Zen::IsWidgetModuleShuttingDown(); };
					const bool bEnsureFailed = !IsTearingDown() && UE::Zen::TryGetLocalServiceRunContext(RunContext)
						&& !UE::Zen::EnsureLocalServiceRunning(RunContext, LocalPort, IsTearingDown);
					bOpenInFlight.store(false);
					// Teardown abandonment is cancellation, not launch failure.
					if (IsTearingDown())
					{
						return;
					}
					if (bEnsureFailed)
					{
						UE_LOGF(LogBuildSelection, Warning, "Could not ensure a local zen server is running; not opening the dashboard URL");
						return;
					}
					UE::Zen::OpenUrlOnGameThread(FString::Printf(TEXT("http://localhost:%d/dashboard/?page=project&project=%s"), LocalPort, *Destination));
				},
				UE::Tasks::ETaskPriority::BackgroundNormal));
		}
		else
		{
			UE_LOGF(LogBuildSelection, Display, "A dashboard URL is already being opened; ignoring this request until it completes");
		}
	}
	else
	{
		FPlatformProcess::ExploreFolder(*GetEffectiveDestination());
	}
	return FReply::Handled();
}

void SBuildSelectionBeta::SetUserSelectedProjectDictionaryRoot(const FStringView InRoot)
{
	if (InRoot.IsEmpty())
	{
		UserSelectedProjectDictionaryRootDir.Empty();
		UserSelectedProjectDictionary.Reset();
		return;
	}
	FString Root(InRoot);
	FString FullRoot = FPaths::ConvertRelativePathToFull(Root);
	if (!FPaths::IsSamePath(FullRoot, UserSelectedProjectDictionaryRootDir))
	{
		UserSelectedProjectDictionaryRootDir = FullRoot;
		UserSelectedProjectDictionary = MakeUnique<FUProjectDictionary>(UserSelectedProjectDictionaryRootDir);
	}
}

void SBuildSelectionBeta::SetFallbackProjectDictionaryRoot(const FStringView InRoot)
{
	if (InRoot.IsEmpty())
	{
		FallbackProjectDictionaryRootDir.Empty();
		FallbackProjectDictionary.Reset();
		return;
	}
	FString Root(InRoot);
	FString FullRoot = FPaths::ConvertRelativePathToFull(Root);
	if (!FPaths::IsSamePath(FullRoot, FallbackProjectDictionaryRootDir))
	{
		FallbackProjectDictionaryRootDir = FullRoot;
		FallbackProjectDictionary = MakeUnique<FUProjectDictionary>(FallbackProjectDictionaryRootDir);
	}
}

FString SBuildSelectionBeta::SanitizeForPath(const FString& InString)
{
	// TODO: Had to remove path sanitization as the engine only provides validation
	return InString;
}

FString SBuildSelectionBeta::SanitizeForZenId(const FString& InString)
{
	FString OutString = InString;
	for (int32 Index = 0; Index < OutString.Len(); ++Index)
	{
		if (!FChar::IsIdentifier(OutString[Index]) && OutString[Index] != TCHAR('.'))
		{
			OutString[Index] = TCHAR('_');
		}
	}

	// Trim leading and trailing underscores
	FString OutStringPreTrim = OutString;
	bool bCharsWereRemoved;
	do
	{
		OutString.TrimCharInline(TCHAR('_'), &bCharsWereRemoved);
	} while (bCharsWereRemoved);

	return OutString.IsEmpty() ? OutStringPreTrim : OutString;
}

FString SBuildSelectionBeta::SanitizeBranch(const FString& InString)
{
	FString OutString(InString);
	OutString.ReplaceCharInline(TCHAR('.'), TCHAR('-'));
	return SanitizeBucket(OutString);
}

FString SBuildSelectionBeta::SanitizeBucket(const FString& InString)
{
	TStringBuilder<64> OutputBuilder;
	for (int32 CharIndex = 0; CharIndex < InString.Len(); ++CharIndex)
	{
		TCHAR Character = FChar::ToLower(InString[CharIndex]);

		if (Character == TCHAR('.'))
		{
			if (OutputBuilder.Len() > 0)
			{
				if (OutputBuilder.LastChar() == TCHAR('-'))
				{
					OutputBuilder.RemoveSuffix(1);
				}
				OutputBuilder.AppendChar(Character);
			}
		}
		else if (FChar::IsIdentifier(Character))
		{
			OutputBuilder.AppendChar(Character);
		}
		else if (OutputBuilder.Len() > 0 &&
			OutputBuilder.LastChar() != TCHAR('-'))
		{
			OutputBuilder.AppendChar(TCHAR('-'));
		}
	}

	FString OutString = OutputBuilder.ToString();

	// Trim leading and trailing dashes
	bool bCharsWereRemoved;
	do
	{
		OutString.TrimCharInline(TEXT('-'), &bCharsWereRemoved);
	} while (bCharsWereRemoved);

	return OutString;
}

const TCHAR* SBuildSelectionBeta::LexToString(EBuildType BuildType)
{
	static const TCHAR* Strings[] =
	{
		TEXT("Oplog"),
		TEXT("StagedBuild"),
		TEXT("PackagedBuild"),
		TEXT("EditorPreCompiledBinary"),
		TEXT("EditorInstalledBuild"),
		TEXT("Unknown")
	};
	static_assert((int32)(EBuildType::Count) == UE_ARRAY_COUNT(Strings), "SBuildSelectionBeta::LexToString must contain a string for each member of EBuildType");

	return Strings[(int32)BuildType];
}

void SBuildSelectionBeta::EnforceTargetedBuildActionOnGroup()
{
	using namespace UE::BuildSelection::Internal;

	SBuildSelection::EBuildArtifactAction Action;
	FCbObjectId BuildId;
	{
		FReadScopeLock ReadLock(TargetedBuildIdLock);
		Action = TargetedBuildIdAction;
		BuildId = TargetedBuildId;
	}

	if (Action == SBuildSelection::EBuildArtifactAction::None)
	{
		return;
	}

	for (FBuildSelectionBuildGroupPtr BuildGroup : BuildGroups)
	{
		for (const TPair<FString, FArtifact>& NamedArtifact : BuildGroup->NamedArtifacts)
		{
			if (NamedArtifact.Value.BuildRecord.BuildId == BuildId)
			{
				BuildGroupListView->ClearSelection();
				BuildGroupListView->SetItemSelection(BuildGroup, true);
				BuildGroupListView->RequestScrollIntoView(BuildGroup);

				// Also check the build group so it participates in multi-select downloads
				CheckedBuildGroups.Add(BuildGroup);

				if (Action == SBuildSelection::EBuildArtifactAction::HighlightAndDownload)
				{
					DownloadItem(*BuildGroup, NamedArtifact.Key, NamedArtifact.Value, GetSelectedBuildType(), SelectedProject.IsValid() ? *SelectedProject : FString(), GetActiveBuildGroups().Num() > 1);
				}

				{
					FWriteScopeLock WriteLock(TargetedBuildIdLock);
					TargetedBuildIdAction = SBuildSelection::EBuildArtifactAction::None;
				}
				return;
			}
		}
	}
}

void SBuildSelectionBeta::SetSelectedConfiguration(const TSharedPtr<FString> InSelectedConfiguration)
{
	SelectedConfiguration = InSelectedConfiguration;
	RefreshMergedArtifactPanel();
}

void SBuildSelectionBeta::SetIncludePreflights(bool bInIncludePreflights)
{
	using namespace UE::BuildSelection::Internal;
	bIncludePreflights = bInIncludePreflights;
	WriteSetting(TEXT("IncludePreflights"), bIncludePreflights ? TEXT("True") : TEXT("False"));
	PostViewFilterChange();
}

TSharedPtr<SWidget> SBuildSelectionBeta::OnGetBuildGroupContextMenuContent() const
{
	TArray<FBuildSelectionBuildGroupPtr> SelectedItems = BuildGroupListView->GetSelectedItems();

	if (SelectedItems.IsEmpty())
	{
		return nullptr;
	}

	const bool bCloseAfterSelection = true;
	const bool bCloseSelfOnly = false;
	const bool bSearchable = false;
	const bool bRecursivelySearchable = false;
	FMenuBuilder MenuBuilder(bCloseAfterSelection,
		nullptr,
		TSharedPtr<FExtender>(),
		bCloseSelfOnly,
		&FCoreStyle::Get(),
		bSearchable,
		NAME_None,
		bRecursivelySearchable);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyName", "Copy name"),
		LOCTEXT("CopyName_ToolTip", "Copies the name of the build group"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]
				{
					TArray<FBuildSelectionBuildGroupPtr> Items = BuildGroupListView->GetSelectedItems();
					if (Items.Num() == 1)
					{
						FPlatformApplicationMisc::ClipboardCopy(*Items[0]->DisplayName);
					}
				})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyCommit", "Copy commit"),
		LOCTEXT("CopyCommit_ToolTip", "Copies the commit or changelist number of the build group"),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]
				{
					TArray<FBuildSelectionBuildGroupPtr> Items = BuildGroupListView->GetSelectedItems();
					if (Items.Num() == 1)
					{
						FPlatformApplicationMisc::ClipboardCopy(*Items[0]->CommitIdentifier);
					}
				})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}


// Defined out of line so the TUniquePtr<FUProjectDictionary> members need the complete type only in this file.
SBuildSelectionBeta::SBuildSelectionBeta() = default;
SBuildSelectionBeta::~SBuildSelectionBeta() = default;

void SBuildSelectionBeta::Construct(const FArguments& InArgs)
{
	using namespace UE::BuildSelection::Internal;

	ZenServiceInstance = InArgs._ZenServiceInstance;
	BuildServiceInstance = InArgs._BuildServiceInstance;
	PreBuildTransfer = InArgs._PreBuildTransfer;
	PreOplogBuildTransfer = InArgs._PreOplogBuildTransfer;
	OnBuildTransferStarted = InArgs._OnBuildTransferStarted;
	FailureSupportMessage = InArgs._FailureSupportMessage;
	bIsActive = InArgs._IsActive;

	BuildGroupSortByColumn = FBetaBuildGroupIds::ColCreated;
	BuildGroupSortMode = EColumnSortMode::Descending;

	KnownBuildTypePatterns = {
		// These should be made more constinent and perhaps specified in INI
		MakeKnownBuildTypePattern(TEXT(".*oplog-?(.*)"), EBuildType::Oplog, LOCTEXT("BuildType_Oplog", "Cook Snapshot")),
		MakeKnownBuildTypePattern(TEXT(".*packaged-?(.*?)-?build-?(.*)"), EBuildType::PackagedBuild, LOCTEXT("BuildType_PackagedBuild", "Packaged Build"), 1),
		MakeKnownBuildTypePattern(TEXT(".*staged-?(.*?)-?build.*"), EBuildType::StagedBuild, LOCTEXT("BuildType_StagedBuild", "Staged Build"), 2),
		MakeKnownBuildTypePattern(TEXT(".*ugs-?pcb-?(.*)"), EBuildType::EditorPreCompiledBinary, LOCTEXT("BuildType_PreCompiledBinary", "Editor Pre-compiled Binary")),
		MakeKnownBuildTypePattern(TEXT(".*installed-?build-?(.*)"), EBuildType::EditorPreCompiledBinary, LOCTEXT("BuildType_PreCompiledBinary2", "Editor Pre-compiled Binary"))
	};

	// Discover engine installations
	if (IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get())
	{
		DesktopPlatform->EnumerateEngineInstallations(EngineInstallations);
	}

	// If the tool was launched with an explicit workspace root directory, use it to set the engine installation directory
	// and ensure that it is considered as an installation directory even if is not one of the items found by EnumerateEngineInstallations.
	// This can happen when an engine installation hasn't had the editor run in it yet, and hasn't yet registered itself in a way that is
	// discoverable by EnumerateEngineInstallations.
	FString WorkspaceRoot;
	if (FParse::Value(FCommandLine::Get(), TEXT("-WorkspaceRoot"), WorkspaceRoot))
	{
		WorkspaceRoot.TrimStartAndEndInline();
		WorkspaceRoot.TrimQuotesInline();
		FPaths::NormalizeDirectoryName(WorkspaceRoot);
		bool bFoundExisting = false;
		for (const TPair<FString, FString>& EngineInstallation : EngineInstallations)
		{
			if (FPaths::IsSamePath(WorkspaceRoot, EngineInstallation.Value))
			{
				bFoundExisting = true;
				WriteSetting(TEXT("UserSelectedEngineInstallation"), EngineInstallation.Key);
				SetUserSelectedProjectDictionaryRoot(EngineInstallation.Value);
				break;
			}
		}
		if (!bFoundExisting)
		{
			EngineInstallations.Add(FString(), WorkspaceRoot);
			WriteSetting(TEXT("UserSelectedEngineInstallation"), FString());
			SetUserSelectedProjectDictionaryRoot(WorkspaceRoot);
		}
	}

	// If the tool was launched with an explicit project file, use it to set the engine installation directory and the project
	// regardless of past settings.  These values should then persist as new settings.
	FString ProjectFile;
	if (FParse::Value(FCommandLine::Get(), TEXT("-ProjectFile"), ProjectFile))
	{
		ProjectFile.TrimStartAndEndInline();
		ProjectFile.TrimQuotesInline();
		if (IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get())
		{
			for (const TPair<FString, FString>& EngineInstallation : EngineInstallations)
			{
				if (FPaths::IsUnderDirectory(ProjectFile, EngineInstallation.Value))
				{
					WriteSetting(TEXT("UserSelectedEngineInstallation"), EngineInstallation.Key);
					SetUserSelectedProjectDictionaryRoot(EngineInstallation.Value);
					break;
				}
			}
		}
		SetSelectedProject(MakeShared<FString>(FPaths::GetBaseFilename(ProjectFile).ToLower()));
	}

	// Restore user-selected engine installation
	FString UserSelectedEngineInstallation;
	if (ReadSetting(TEXT("UserSelectedEngineInstallation"), UserSelectedEngineInstallation))
	{
		if (IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get())
		{
			FString UserSelectedRootDir;
			if (DesktopPlatform->GetEngineRootDirFromIdentifier(UserSelectedEngineInstallation, UserSelectedRootDir))
			{
				SetUserSelectedProjectDictionaryRoot(UserSelectedRootDir);
			}
		}
	}

	// Initialize per-build-type arrays
	for (bool& bAppendBuildNameToDestination : bAppendBuildNameToDestinations)
	{
		bAppendBuildNameToDestination = false;
	}
	for (bool& bCleanDestination : bCleanDestinations)
	{
		bCleanDestination = false;
	}

	// Read per-build-type settings
	for (int32 BuildTypeIndex = 0; BuildTypeIndex < (int32)EBuildType::Count; ++BuildTypeIndex)
	{
		ReadSetting(LexToString((EBuildType)BuildTypeIndex), TEXT("UserSelectedDestination"), UserSelectedDestinations[BuildTypeIndex]);
		FString AppendBuildNameToDestinationString;
		ReadSetting(LexToString((EBuildType)BuildTypeIndex), TEXT("UserSelectedAppendBuildNameToDestination"), AppendBuildNameToDestinationString);
		bAppendBuildNameToDestinations[BuildTypeIndex] = FCString::ToBool(*AppendBuildNameToDestinationString);
		ReadSetting(LexToString((EBuildType)BuildTypeIndex), TEXT("UserSelectedIncludeFilter"), UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter);
		ReadSetting(LexToString((EBuildType)BuildTypeIndex), TEXT("UserSelectedExcludeFilter"), UserSelectedTransferFilters[BuildTypeIndex].ExcludeFilter);
		FString CleanDestinationString;
		ReadSetting(LexToString((EBuildType)BuildTypeIndex), TEXT("UserSelectedCleanDestination"), CleanDestinationString);
		bCleanDestinations[BuildTypeIndex] = FCString::ToBool(*CleanDestinationString);
	}

	// Set fallback project dictionary from the first known engine installation
	if (const TPair<FString, FString>* EngineInstallation = EngineInstallations.FindArbitraryElement())
	{
		SetFallbackProjectDictionaryRoot(EngineInstallation->Value);
	}

	// Read branch info (same logic as basic view)
	FBuildVersion CurrentBuildVersion;
	if (FBuildVersion::TryRead(FBuildVersion::GetDefaultFileName(), CurrentBuildVersion))
	{
		BuiltFromBranch = SanitizeBranch(CurrentBuildVersion.BranchName);
	}

	// Precedence: an explicit -Branch on the command line, then the stream the user picked last time, and only on a
	// first run the branch this tool was built from. Seeding from the build version first would ignore the saved
	// selection on every launch, since the tool nearly always ships with a branch name. RebuildLists() falls back
	// to BuiltFromBranch again if the chosen name is not among the streams the service offers.
	if (FParse::Value(FCommandLine::Get(), TEXT("-Branch"), BranchName))
	{
		BranchName = SanitizeBranch(BranchName);
	}
	else if (!ReadSetting(TEXT("Branch"), BranchName) || BranchName.IsEmpty())
	{
		BranchName = BuiltFromBranch;
	}

	// Read saved selections
	if (!SelectedProject)
	{
		if (FString PastProject; ReadSetting(TEXT("Project"), PastProject))
		{
			SelectedProject = MakeShared<FString>(MoveTemp(PastProject));
		}
	}

	FString IncludePreflightsString;
	if (ReadSetting(TEXT("IncludePreflights"), IncludePreflightsString))
	{
		bIncludePreflights = FCString::ToBool(*IncludePreflightsString);
	}

	if (TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get())
	{
		ConnectionStateSource = ServiceInstance;
		ServiceInstance->OnRefreshNamespacesAndBucketsComplete().AddSPLambda(this, [WeakThis = TWeakPtr<SBuildSelectionBeta>(SharedThis(this))](const FIoStatus& Status)
		{
			FText FailureMessage = Status.IsOk()
				? FText()
				: FText::Format(LOCTEXT("NamespacesRefreshFailed", "Failed to retrieve namespaces and buckets: {0}"), FText::FromString(Status.ToString()));
			ExecuteOnGameThread(UE_SOURCE_LOCATION,
				[WeakThis, FailureMessage = MoveTemp(FailureMessage)]() mutable
				{
					TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
					if (!This)
					{
						return;
					}
					This->NamespacesRefreshFailureMessage = MoveTemp(FailureMessage);
					This->bHasCompletedInitialRefresh.store(true, std::memory_order_relaxed);
					This->RebuildLists();
				});
		});
	}

	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow)
		+ SHeaderRow::Column(FBetaBuildGroupIds::ColCheck)
			.FixedWidth(30.0f)
			.DefaultLabel(FText())
		+ SHeaderRow::Column(FBetaBuildGroupIds::ColName)
			.FillWidth(0.4f)
			.DefaultLabel(LOCTEXT("ColName", "Name"))
			.SortMode(this, &SBuildSelectionBeta::GetColumnSortMode, FBetaBuildGroupIds::ColName)
			.OnSort(this, &SBuildSelectionBeta::OnColumnSortModeChanged)
		+ SHeaderRow::Column(FBetaBuildGroupIds::ColCommit)
			.FillWidth(0.10f)
			.DefaultLabel(LOCTEXT("ColCommit", "Commit"))
			.SortMode(this, &SBuildSelectionBeta::GetColumnSortMode, FBetaBuildGroupIds::ColCommit)
			.OnSort(this, &SBuildSelectionBeta::OnColumnSortModeChanged)
		+ SHeaderRow::Column(FBetaBuildGroupIds::ColCategory)
			.FillWidth(0.25f)
			.DefaultLabel(LOCTEXT("ColCategory", "Category"))
			.SortMode(this, &SBuildSelectionBeta::GetColumnSortMode, FBetaBuildGroupIds::ColCategory)
			.OnSort(this, &SBuildSelectionBeta::OnColumnSortModeChanged)
		+ SHeaderRow::Column(FBetaBuildGroupIds::ColCreated)
			.FillWidth(0.25f)
			.DefaultLabel(LOCTEXT("ColCreated", "Created"))
			.SortMode(this, &SBuildSelectionBeta::GetColumnSortMode, FBetaBuildGroupIds::ColCreated)
			.OnSort(this, &SBuildSelectionBeta::OnColumnSortModeChanged);

	this->ChildSlot
	[
		SNew(SVerticalBox)

		// Filter bar
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(5.0f, 0.0f)
		[
			MakeFilterBar()
		]

		// Resizable divider between the build list (top) and the artifact panel (bottom)
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)
			+ SSplitter::Slot()
			.Value(0.65f)
			[
				SNew(SVerticalBox)

				// Builds label
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(5.0f, 10.0f, 5.0f, 2.0f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.Text(LOCTEXT("BuildsLabel", "Builds"))
				]

				// Build list (disabled while loading)
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(5.0f, 0.0f)
				[
					SNew(SBox)
					.IsEnabled_Lambda([this]
					{
						if (TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get())
						{
							return ServiceInstance->GetConnectionState() == UE::Zen::Build::FBuildServiceInstance::EConnectionState::ConnectionSucceeded
								&& !ServiceInstance->GetNamespacesAndBuckets().IsEmpty();
						}
						return false;
					})
					[
						SAssignNew(BuildGroupListView, SListView<FBuildSelectionBuildGroupPtr>)
						.ListItemsSource(&PresentedBuildGroups)
						.OnGenerateRow(this, &SBuildSelectionBeta::GenerateBuildGroupRow)
						.OnSelectionChanged(this, &SBuildSelectionBeta::BuildGroupSelectionChanged)
						.OnContextMenuOpening(this, &SBuildSelectionBeta::OnGetBuildGroupContextMenuContent)
						.SelectionMode(ESelectionMode::Single)
						.IsEnabled_Lambda([this]
						{
							return !BuildListRefreshesInProgress;
						})
						.HeaderRow(HeaderRow)
					]
				]

				// Status footer
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Bottom)
				.Padding(10, 3, 10, 0)
				[
					SNew(SHorizontalBox)

					// Spinner shown only while loading (namespace/bucket fetch or build-list query).
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0, 0, 6, 0)
					[
						SNew(SCircularThrobber)
							.Radius(8.0f)
							.Visibility_Lambda([this]()
							{
								const bool bHasFailure = !NamespacesRefreshFailureMessage.IsEmpty() || !BuildListFailureMessage.IsEmpty() || HasConnectionFailure();
								const bool bLoading = !bHasFailure && (IsRefreshing() || BuildListRefreshesInProgress);
								return bLoading ? EVisibility::Visible : EVisibility::Collapsed;
							})
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
							.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
							.AutoWrapText(true)
							.ColorAndOpacity_Lambda([this]() -> FSlateColor
							{
								const bool bHasFailure = !NamespacesRefreshFailureMessage.IsEmpty() || !BuildListFailureMessage.IsEmpty() || HasConnectionFailure();
								return bHasFailure ? FSlateColor(FStyleColors::Error) : FSlateColor::UseForeground();
							})
							.Text_Lambda([this]() -> FText
							{
								// Precedence: a failed namespace/bucket refresh is the most fundamental
								// failure (without buckets no build list can be retrieved), then a failed
								// build-list query, then the in-progress states, then the result count.
								if (!NamespacesRefreshFailureMessage.IsEmpty())
								{
									return NamespacesRefreshFailureMessage;
								}
								if (!BuildListFailureMessage.IsEmpty())
								{
									return BuildListFailureMessage;
								}
								if (HasConnectionFailure())
								{
									return LOCTEXT("NotConnected", "Not connected. Use the connect link above to sign in and load builds.");
								}
								// IsRefreshing() covers the initial namespace/bucket fetch (and user-
								// instigated refreshes); BuildListRefreshesInProgress covers the build-
								// list query that follows. Either means we're still loading.
								if (IsRefreshing() || BuildListRefreshesInProgress)
								{
									return LOCTEXT("ResultLoading", "Loading...");
								}
								return FText::Format(LOCTEXT("ResultDescription", "{0} {0}|plural(one=item,other=items)"), FText::AsNumber(PresentedBuildGroups.Num()));
							})
					]

					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(10, 0, 0, 0)
					[
						SNew(STextBlock)
							.Font(FAppStyle::Get().GetFontStyle("SmallFont"))
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							.Text(LOCTEXT("InterfaceIndicator", "Interface: beta"))
					]
				]

				// Config-driven support message (may contain a hyperlink to a support channel),
				// shown beneath the failure status only while a failure is current and a message
				// has been configured by the host.
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Bottom)
				.Padding(10, 0, 10, 3)
				[
					SNew(SRichTextBlock)
						.Text(FailureSupportMessage)
						.AutoWrapText(true)
						.Visibility_Lambda([this]()
						{
							const bool bHasFailure = !NamespacesRefreshFailureMessage.IsEmpty() || !BuildListFailureMessage.IsEmpty() || HasConnectionFailure();
							return (bHasFailure && !FailureSupportMessage.IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
						})
						+ SRichTextBlock::HyperlinkDecorator(TEXT("browser"), FSlateHyperlinkRun::FOnClick::CreateStatic(&SBuildSelectionBeta::OnSupportLinkClicked))
				]
			]

			// Artifact panel
			+ SSplitter::Slot()
			.Value(0.35f)
			[
				SNew(SBox)
				.Padding(5.0f, 5.0f)
				.Visibility_Lambda([this]()
				{
					TArray<FBuildSelectionBuildGroupPtr> Selected = BuildGroupListView->GetSelectedItems();
					return (!CheckedBuildGroups.IsEmpty() || !Selected.IsEmpty() || !DownloadQueue.IsEmpty())
						? EVisibility::Visible
						: EVisibility::Collapsed;
				})
				[
					SAssignNew(MergedArtifactPanel, SHorizontalBox)
				]
			]
		]
	];
}

TSharedRef<SWidget> SBuildSelectionBeta::MakeFilterBar()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 10.0f, 0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("StreamLabel", "Stream"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SBuildSelectionBeta::MakeStreamMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return SelectedStream.IsValid()
							? FText::FromString(*SelectedStream)
							: LOCTEXT("StreamNone", "Stream");
					})
				]
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 10.0f, 0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("ProjectLabel", "Project"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SBuildSelectionBeta::MakeProjectMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						return SelectedProject.IsValid()
							? FText::FromString(*SelectedProject)
							: LOCTEXT("ProjectNone", "Project");
					})
				]
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 10.0f, 0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("BuildTypeLabel", "Build Type"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SBuildSelectionBeta::MakeBuildTypeMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						if (SelectedBuildType.IsValid())
						{
							return ConvertBuildTypeToText(*SelectedBuildType);
						}
						return LOCTEXT("BuildTypeNone", "Build Type");
					})
				]
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 10.0f, 0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("PlatformLabel", "Platform"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SBuildSelectionBeta::MakePlatformMenu)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						if (ActivePlatformFilters.IsEmpty() || ActivePlatformFilters.Num() == PlatformList.Num())
						{
							return LOCTEXT("PlatformAll", "All Platforms");
						}
						return FText::FromString(FString::Join(ActivePlatformFilters, TEXT(", ")));
					})
				]
			]
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 10.0f, 0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("FilterLabel", "Filter"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("FilterHint", "Filter builds..."))
				.OnTextChanged_Lambda([this](const FText& NewText)
				{
					SelectedTextFilter = NewText.ToString();
					PostViewFilterChange();
				})
			]
		]

		// Preflights toggle
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("PreflightsLabel", "Preflights"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this]
				{
					return bIncludePreflights ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this](ECheckBoxState InNewState)
				{
					SetIncludePreflights(InNewState == ECheckBoxState::Checked);
				})
			]
		];
}

TSharedRef<SWidget> SBuildSelectionBeta::MakeStreamMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	for (const TSharedPtr<FString>& Stream : StreamList)
	{
		MenuBuilder.AddMenuEntry(
			FText::FromString(*Stream),
			FText(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBuildSelectionBeta::SetSelectedStream, Stream),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, Stream]() { return SelectedStream.IsValid() && *SelectedStream == *Stream; })
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}
	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SBuildSelectionBeta::MakeProjectMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	for (const TSharedPtr<FString>& Project : ProjectList)
	{
		MenuBuilder.AddMenuEntry(
			FText::FromString(*Project),
			FText(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBuildSelectionBeta::SetSelectedProject, Project),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, Project]() { return SelectedProject.IsValid() && *SelectedProject == *Project; })
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}
	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SBuildSelectionBeta::MakeBuildTypeMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	for (const TSharedPtr<FString>& BuildType : BuildTypeList)
	{
		MenuBuilder.AddMenuEntry(
			ConvertBuildTypeToText(*BuildType),
			FText(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBuildSelectionBeta::SetSelectedBuildType, BuildType),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, BuildType]() { return SelectedBuildType.IsValid() && *SelectedBuildType == *BuildType; })
			),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}
	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SBuildSelectionBeta::MakePlatformMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	// "All" option
	MenuBuilder.AddMenuEntry(
		LOCTEXT("PlatformAll", "All Platforms"),
		FText(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]()
			{
				ActivePlatformFilters.Empty();
				PostViewFilterChange();
			}),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return ActivePlatformFilters.IsEmpty(); })
		),
		NAME_None,
		EUserInterfaceActionType::RadioButton
	);

	MenuBuilder.AddMenuSeparator();

	for (const TSharedPtr<FString>& Platform : PlatformList)
	{
		MenuBuilder.AddMenuEntry(
			FText::FromString(*Platform),
			FText(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this, Platform]()
				{
					if (ActivePlatformFilters.Contains(*Platform))
					{
						ActivePlatformFilters.Remove(*Platform);
					}
					else
					{
						ActivePlatformFilters.Add(*Platform);
					}
					PostViewFilterChange();
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, Platform]() { return ActivePlatformFilters.Contains(*Platform); })
			),
			NAME_None,
			EUserInterfaceActionType::Check
		);
	}
	return MenuBuilder.MakeWidget();
}

void SBuildSelectionBeta::ClearSelectedBuilds()
{
	CheckedBuildGroups.Empty();
	SelectedArtifacts.Empty();
	SelectedBuildParts.Empty();
	if (BuildGroupListView.IsValid())
	{
		BuildGroupListView->ClearSelection();
	}
}

void SBuildSelectionBeta::SetSelectedStream(const TSharedPtr<FString> InSelectedStream)
{
	using namespace UE::BuildSelection::Internal;
	if (!SelectedStream || !InSelectedStream || *SelectedStream != *InSelectedStream)
	{
		ClearSelectedBuilds();
	}
	SelectedStream = InSelectedStream;
	if (SelectedStream)
	{
		WriteSetting(TEXT("Branch"), *SelectedStream);
	}
	RebuildLists();
}

void SBuildSelectionBeta::SetSelectedProject(const TSharedPtr<FString> InSelectedProject)
{
	using namespace UE::BuildSelection::Internal;
	if (!SelectedProject || !InSelectedProject || *SelectedProject != *InSelectedProject)
	{
		ClearSelectedBuilds();
	}
	SelectedProject = InSelectedProject;
	if (SelectedProject)
	{
		WriteSetting(TEXT("Project"), *SelectedProject);
	}
	RebuildLists();
}

void SBuildSelectionBeta::SetSelectedBuildType(const TSharedPtr<FString> InBuildType)
{
	using namespace UE::BuildSelection::Internal;
	if (!SelectedBuildType || !InBuildType || *SelectedBuildType != *InBuildType)
	{
		ClearSelectedBuilds();
	}
	SelectedBuildType = InBuildType;
	if (SelectedBuildType)
	{
		WriteSetting(TEXT("BuildType"), *SelectedBuildType);
	}
	RebuildLists();
}

TSharedRef<ITableRow> SBuildSelectionBeta::GenerateBuildGroupRow(FBuildSelectionBuildGroupPtr InItem, const TSharedRef<STableViewBase>& InOwningTable)
{
	return SNew(SBuildGroupBetaTableRow, InOwningTable, InItem, this)
		.CheckedSet(&CheckedBuildGroups);
}

void SBuildSelectionBeta::OnBuildGroupCheckStateChanged(ECheckBoxState NewState, FBuildSelectionBuildGroupPtr BuildGroup)
{
	if (NewState == ECheckBoxState::Checked)
	{
		CheckedBuildGroups.Add(BuildGroup);
	}
	else
	{
		CheckedBuildGroups.Remove(BuildGroup);
	}
	RefreshMergedArtifactPanel();
}

void SBuildSelectionBeta::BuildGroupSelectionChanged(FBuildSelectionBuildGroupPtr Item, ESelectInfo::Type SelectInfo)
{
	RefreshMergedArtifactPanel();
}

TSharedRef<SWidget> SBuildSelectionBeta::CreateArtifactContextMenu(const FString& ArtifactName, const TArray<FBuildSelectionBuildGroupPtr>& ActiveGroups)
{
	using namespace UE::BuildSelection::Internal;

	// Find the first active group that contains this artifact
	const SBuildSelection::FBuildGroup* FoundGroup = nullptr;
	const FArtifact* FoundArtifact = nullptr;
	for (const FBuildSelectionBuildGroupPtr& Group : ActiveGroups)
	{
		if (const FArtifact* Artifact = Group->NamedArtifacts.Find(ArtifactName))
		{
			FoundGroup = Group.Get();
			FoundArtifact = Artifact;
			break;
		}
	}

	const bool bCloseAfterSelection = true;
	const bool bCloseSelfOnly = false;
	const bool bSearchable = false;
	const bool bRecursivelySearchable = false;

	FMenuBuilder MenuBuilder(bCloseAfterSelection,
		nullptr,
		TSharedPtr<FExtender>(),
		bCloseSelfOnly,
		&FCoreStyle::Get(),
		bSearchable,
		NAME_None,
		bRecursivelySearchable);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("BetaArtifactBrowseUrl", "Browse Build URL"),
		FText(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([FoundArtifact]
				{
					if (FoundArtifact)
					{
						if (FCbFieldView BuildUrlField = FoundArtifact->BuildRecord.Metadata["buildurl"]; BuildUrlField.HasValue() && !BuildUrlField.HasError())
						{
							FString Url(FUTF8ToTCHAR(BuildUrlField.AsString()));
							FPlatformProcess::LaunchURL(*Url, nullptr, nullptr);
						}
					}
				})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("BetaCopyDownloadUrl", "Copy Download URL"),
		FText(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, FoundGroup, FoundArtifact]
				{
					if (FoundArtifact && FoundGroup)
					{
						TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get();
						if (ServiceInstance)
						{
							FString Url = FString::Printf(TEXT("%s/api/v2/builds/%s/%s/%s"),
								*FString(ServiceInstance->GetEffectiveDomain()),
								*FoundGroup->Namespace,
								*FoundArtifact->BuildRecord.BucketId,
								*FString(WriteToString<64>(FoundArtifact->BuildRecord.BuildId)));
							FPlatformApplicationMisc::ClipboardCopy(*Url);
						}
					}
				})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("BetaViewMetadata", "View Metadata"),
		FText(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([FoundArtifact, FoundGroup, ArtifactName]
				{
					if (FoundArtifact)
					{
						static const FName MetadataTabId(TEXT("BuildArtifactMetadata"));
						static TArray<TWeakPtr<SDockTab>> MetadataTabs;
						static TSharedPtr<SDockTab> PendingTab;

						if (!FGlobalTabmanager::Get()->HasTabSpawner(MetadataTabId))
						{
							FGlobalTabmanager::Get()->RegisterNomadTabSpawner(MetadataTabId,
								FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&) -> TSharedRef<SDockTab>
								{
									return PendingTab.ToSharedRef();
								}))
								.SetMenuType(ETabSpawnerMenuType::Hidden);
						}

						FString FullDisplayName = ArtifactName;
						if (FoundGroup)
						{
							FullDisplayName = FString::Printf(TEXT("%s - %s"), *FoundGroup->DisplayName, *ArtifactName);
						}

						TSharedRef<SDockTab> NewTab = SNew(SDockTab)
							.TabRole(ETabRole::DocumentTab)
							.Label(FText::FromString(FullDisplayName))
							[
								SNew(SBuildArtifactMetadataViewer)
								.Metadata(FoundArtifact->BuildRecord.Metadata)
								.ArtifactName(FullDisplayName)
								.BuildId(FoundArtifact->BuildRecord.BuildId)
							];

						TSharedPtr<SDockTab> ExistingTab;
						for (int32 i = MetadataTabs.Num() - 1; i >= 0; --i)
						{
							if (TSharedPtr<SDockTab> Tab = MetadataTabs[i].Pin())
							{
								ExistingTab = Tab;
							}
							else
							{
								MetadataTabs.RemoveAt(i);
							}
						}

						if (ExistingTab.IsValid())
						{
							FGlobalTabmanager::Get()->InsertNewDocumentTab(
								MetadataTabId, FTabManager::FLiveTabSearch(), NewTab);
						}
						else
						{
							PendingTab = NewTab;
							FGlobalTabmanager::Get()->TryInvokeTab(MetadataTabId);
							PendingTab.Reset();
						}

						MetadataTabs.Add(NewTab);
					}
				})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	MenuBuilder.AddMenuEntry(
		LOCTEXT("BetaViewContents", "View Contents"),
		FText(),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this, FoundArtifact, FoundGroup, ArtifactName]
				{
					TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get();
					if (!ServiceInstance || !FoundArtifact || !FoundGroup)
					{
						return;
					}

					FString FullDisplayName = FString::Printf(TEXT("%s - %s"), *FoundGroup->DisplayName, *ArtifactName);

					FString CapturedNamespace = FoundGroup->Namespace;
					FString CapturedBucketId = FoundArtifact->BuildRecord.BucketId;
					FCbObjectId CapturedBuildId = FoundArtifact->BuildRecord.BuildId;

					TSharedRef<SBuildArtifactContentsViewer> Viewer =
						SNew(SBuildArtifactContentsViewer)
						.ArtifactName(FullDisplayName)
						.OnStartFileDownload_Lambda(
							[ServiceInstance, CapturedBuildId, CapturedNamespace, CapturedBucketId, FullDisplayName]
							(FString&& DownloadSpec) -> UE::Zen::Build::FBuildServiceInstance::FBuildTransfer
						{
							FString DestFolder = FPaths::Combine(
								FPlatformProcess::UserTempDir(),
								TEXT("BuildStorageTool"),
								TEXT("Scratch"),
								FullDisplayName);

							return ServiceInstance->StartBuildTransfer(
								CapturedBuildId,
								TEXT("Open"),
								DestFolder,
								CapturedNamespace,
								CapturedBucketId,
								FString(),
								FString(),
								MoveTemp(DownloadSpec),
								TArray<FString>(),
								TArray<FString>(),
								UE::Zen::Build::EBuildTransferRequestFlags::Append);
						});

					FString BuildIdString = FString(WriteToString<64>(CapturedBuildId));
					TWeakPtr<SBuildArtifactContentsViewer> WeakViewer = Viewer;
					ServiceInstance->ListBuildContents(CapturedNamespace, CapturedBucketId, BuildIdString,
						[WeakViewer, BuildIdString](TIoStatusOr<UE::Zen::Build::FBuildServiceInstance::FListBuildContentsResult>&& Result)
						{
							if (!Result.IsOk())
							{
								UE_LOGF(LogBuildSelection, Warning, "Failed to list build contents for build '%ls': %ls", *BuildIdString, *Result.Status().ToString());
							}
							UE::Zen::Build::FBuildServiceInstance::FListBuildContentsResult Data = Result.IsOk() ? Result.ConsumeValueOrDie() : UE::Zen::Build::FBuildServiceInstance::FListBuildContentsResult{};

							if (TSharedPtr<SBuildArtifactContentsViewer> PinnedViewer = WeakViewer.Pin())
							{
								PinnedViewer->QueueContents(MoveTemp(Data.BuildContents));
							}
						});

					if (!FDialogCommands::IsRegistered())
					{
						FDialogCommands::Register();
					}

					TSharedPtr<SBuildArtifactContentsViewer> ViewerPtr = Viewer;
					FString CapturedArtifactName = ArtifactName;
					const SBuildSelection::FBuildGroup* CapturedGroup = FoundGroup;
					const FArtifact* CapturedArtifact = FoundArtifact;
					TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
						.Title(FText::Format(LOCTEXT("BetaViewContentsTitle", "Build Contents: {0}"), FText::FromString(FullDisplayName)))
						.ClientSize(FVector2D(800, 600))
						.UseScrollBox(false)
						.HAlignContent(HAlign_Fill)
						.VAlignContent(VAlign_Fill)
						.Content()
						[
							Viewer
						]
						.Buttons({
							SCustomDialog::FButton(LOCTEXT("BetaDownloadMarked", "Download Marked"))
								.SetIsEnabled(TAttribute<bool>::CreateLambda([ViewerPtr]()
								{
									return ViewerPtr.IsValid() && ViewerPtr->HasMarkedFiles();
								})),
							SCustomDialog::FButton(LOCTEXT("BetaClose", "Close"))
						});

					int32 ButtonIndex = Dialog->ShowModal();
					if (ButtonIndex == 0 && ViewerPtr->HasMarkedFiles())
					{
						FDownloadSpec Spec = ViewerPtr->ComposeDownloadSpec();
						DownloadItem(*CapturedGroup, CapturedArtifactName, *CapturedArtifact, GetSelectedBuildType(), SelectedProject.IsValid() ? *SelectedProject : FString(), GetActiveBuildGroups().Num() > 1, MoveTemp(Spec.SpecJSON), MoveTemp(Spec.FullyMarkedPartNames));
					}
				})
		),
		NAME_None,
		EUserInterfaceActionType::Button
	);

	return MenuBuilder.MakeWidget();
}

TArray<FBuildSelectionBuildGroupPtr> SBuildSelectionBeta::GetActiveBuildGroups() const
{
	// Union of checked + list-selected
	TArray<FBuildSelectionBuildGroupPtr> ActiveGroups;
	for (const FBuildSelectionBuildGroupPtr& Group : CheckedBuildGroups)
	{
		ActiveGroups.AddUnique(Group);
	}
	TArray<FBuildSelectionBuildGroupPtr> Selected = BuildGroupListView->GetSelectedItems();
	for (const FBuildSelectionBuildGroupPtr& Group : Selected)
	{
		ActiveGroups.AddUnique(Group);
	}
	return ActiveGroups;
}

void SBuildSelectionBeta::RefreshMergedArtifactPanel()
{
	if (!MergedArtifactPanel.IsValid())
	{
		return;
	}
	MergedArtifactPanel->ClearChildren();
	BuildPartListBox.Reset();
	BuildPartGrid.Reset();
	BuildPartRows.Reset();

	TArray<FBuildSelectionBuildGroupPtr> ActiveGroups = GetActiveBuildGroups();
	if (ActiveGroups.IsEmpty())
	{
		// Keep the queue reachable after a stream, project or build type change cleared the selection
		MergedArtifactPanel->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Top)
			.Padding(0.0f, 4.0f, 0.0f, 0.0f)
			[
				MakeDownloadQueueBar()
			];
		return;
	}

	// Count how many groups contain each artifact
	TMap<FString, int32> ArtifactPresenceCount;
	for (const FBuildSelectionBuildGroupPtr& Group : ActiveGroups)
	{
		for (const auto& Pair : Group->NamedArtifacts)
		{
			ArtifactPresenceCount.FindOrAdd(Pair.Key, 0)++;
		}
	}

	const int32 TotalGroups = ActiveGroups.Num();

	// Configuration dropdown data (if configurations exist)
	if (!ArtifactConfigurationSet.IsEmpty())
	{
		ArtifactConfigurationList.Empty();
		ArtifactConfigurationList.Add(MakeShared<FString>(TEXT("All")));
		TArray<FString> SortedConfigs = ArtifactConfigurationSet.Array();
		SortedConfigs.Sort();
		for (FString& Config : SortedConfigs)
		{
			ArtifactConfigurationList.Add(MakeShared<FString>(MoveTemp(Config)));
		}

		if (!SelectedConfiguration)
		{
			SelectedConfiguration = ArtifactConfigurationList[0];
		}
	}

	// Config filter
	FName SelectedConfigurationName(NAME_None);
	if (!ArtifactConfigurationSet.IsEmpty() && SelectedConfiguration && *SelectedConfiguration != TEXT("All"))
	{
		SelectedConfigurationName = FName(*SelectedConfiguration);
	}

	// Artifact grid
	TArray<FString> SortedArtifactNames;
	ArtifactPresenceCount.GetKeys(SortedArtifactNames);
	SortedArtifactNames.Sort();

	// Filter artifacts by selected configuration
	if (SelectedConfigurationName != NAME_None)
	{
		SortedArtifactNames.RemoveAll([&](const FString& ArtifactName)
		{
			// Keep the artifact if ANY active group has it with the selected config
			for (const FBuildSelectionBuildGroupPtr& Group : ActiveGroups)
			{
				if (const UE::BuildSelection::Internal::FArtifact* Artifact = Group->NamedArtifacts.Find(ArtifactName))
				{
					if (Artifact->Configurations.Contains(SelectedConfigurationName))
					{
						return false; // Keep
					}
				}
			}
			return true; // Remove
		});
	}

	// Left panel: title, config selector, artifact checkboxes
	TSharedRef<SVerticalBox> LeftPanel = SNew(SVerticalBox)

		// Title
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			SNew(STextBlock)
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.Text(FText::Format(LOCTEXT("AvailableBuildsTitle", "Available Builds ({0} {0}|plural(one=group,other=groups) selected)"), TotalGroups))
		];

	// Configuration dropdown (if configurations exist)
	if (!ArtifactConfigurationSet.IsEmpty())
	{
		LeftPanel->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 2.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
					.Text(LOCTEXT("ConfigLabel", "Configuration:"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SComboButton)
					.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
					{
						FMenuBuilder MenuBuilder(true, nullptr);
						for (const TSharedPtr<FString>& Config : ArtifactConfigurationList)
						{
							TSharedPtr<FString> CapturedConfig = Config;
							MenuBuilder.AddMenuEntry(
								FText::FromString(*Config),
								FText(),
								FSlateIcon(),
								FUIAction(
									FExecuteAction::CreateLambda([this, CapturedConfig]()
									{
										SetSelectedConfiguration(CapturedConfig);
									}),
									FCanExecuteAction(),
									FIsActionChecked::CreateLambda([this, CapturedConfig]()
									{
										return SelectedConfiguration.IsValid() && *SelectedConfiguration == *CapturedConfig;
									})
								),
								NAME_None,
								EUserInterfaceActionType::RadioButton
							);
						}
						return MenuBuilder.MakeWidget();
					})
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text_Lambda([this]()
						{
							return SelectedConfiguration.IsValid()
								? FText::FromString(*SelectedConfiguration)
								: LOCTEXT("ConfigAll", "All");
						})
					]
				]
			];
	}

	// Right panel: build part checkboxes, destination section, download button
	TSharedRef<SVerticalBox> RightPanel = SNew(SVerticalBox);

	// Build artifact checkboxes (simple vertical list)
	TSharedRef<SVerticalBox> ArtifactList = SNew(SVerticalBox);
	for (const FString& ArtifactName : SortedArtifactNames)
	{
		const int32 Count = ArtifactPresenceCount.FindRef(ArtifactName);
		const bool bMissingSomewhere = (Count < TotalGroups);

		FString CapturedArtifactName = ArtifactName;

		TSharedRef<SHorizontalBox> ArtifactRow = SNew(SHorizontalBox);

		if (bMissingSomewhere)
		{
			ArtifactRow->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeMissingFromSomeBuildsIndicator()
				];
		}

		ArtifactRow->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, CapturedArtifactName]()
				{
					return SelectedArtifacts.Contains(CapturedArtifactName)
						? ECheckBoxState::Checked
						: ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, CapturedArtifactName](ECheckBoxState NewState)
				{
					if (NewState == ECheckBoxState::Checked)
					{
						SelectedArtifacts.Add(CapturedArtifactName);
					}
					else
					{
						SelectedArtifacts.Remove(CapturedArtifactName);
					}
					RefreshBuildPartList();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(ArtifactName))
				]
			];

		// Three-dots context menu
		ArtifactRow->AddSlot()
			.AutoWidth()
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(0, 0, 8, 0)
			[
				SNew(SComboButton)
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("Artifact.SmallContext"))
				.ForegroundColor(FSlateColor::UseStyle())
				.OnGetMenuContent_Lambda([this, CapturedArtifactName, ActiveGroups]
					{
						return CreateArtifactContextMenu(CapturedArtifactName, ActiveGroups);
					})
				.HasDownArrow(true)
			];

		ArtifactList->AddSlot()
			.AutoHeight()
			.Padding(4.0f, 1.0f)
			[
				SNew(SBox)
				.Visibility_Lambda([this, CapturedArtifactName]()
				{
					return ArtifactTextFilter.IsEmpty() || CapturedArtifactName.Contains(ArtifactTextFilter) || SelectedArtifacts.Contains(CapturedArtifactName)
						? EVisibility::Visible
						: EVisibility::Collapsed;
				})
				[
					SNew(SBorder)
					.BorderImage(FStyleDefaults::GetNoBrush())
					.Padding(0.0f)
					.OnMouseButtonUp_Lambda([this, CapturedArtifactName, ActiveGroups](const FGeometry& Geometry, const FPointerEvent& MouseEvent)
					{
						if (MouseEvent.GetEffectingButton() != EKeys::RightMouseButton)
						{
							return FReply::Unhandled();
						}
						// Right-click opens the same menu as the three-dots button
						FSlateApplication::Get().PushMenu(
							AsShared(),
							MouseEvent.GetEventPath() ? *MouseEvent.GetEventPath() : FWidgetPath(),
							CreateArtifactContextMenu(CapturedArtifactName, ActiveGroups),
							MouseEvent.GetScreenSpacePosition(),
							FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));
						return FReply::Handled();
					})
					[
						ArtifactRow
					]
				]
			];
	}

	LeftPanel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 2.0f, 8.0f, 2.0f)
		[
			SNew(SEditableTextBox)
			.HintText(LOCTEXT("ArtifactFilterHint", "Filter available builds..."))
			.Text_Lambda([this]() { return FText::FromString(ArtifactTextFilter); })
			.OnTextChanged_Lambda([this](const FText& NewText)
			{
				ArtifactTextFilter = NewText.ToString();
			})
		];

	LeftPanel->AddSlot()
		.FillHeight(1.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				ArtifactList
			]
		];

	RightPanel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("BuildPartsLabel", "Build Parts"))
				.ToolTipText(LOCTEXT("BuildPartsLabelTooltip", "Check additional build parts to download. The default build part is always downloaded."))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SCircularThrobber)
				.Radius(6.0f)
				.ToolTipText(LOCTEXT("BuildPartsLoading", "Loading build parts..."))
				.Visibility_Lambda([this]()
				{
					return bBuildPartsLoading ? EVisibility::Visible : EVisibility::Collapsed;
				})
			]
		];

	RightPanel->AddSlot()
		.FillHeight(1.0f)
		[
			SAssignNew(BuildPartListBox, SBox)
			[
				SNew(SScrollBox)
				.Orientation(Orient_Horizontal)
				+ SScrollBox::Slot()
				[
					SAssignNew(BuildPartGrid, SGridPanel)
				]
			]
		];

	// Destination header with explore button
	RightPanel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 8.0f, 0.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.Text(LOCTEXT("DestinationLabel", "Destination"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
				.ToolTipText(LOCTEXT("DestinationExploreTooltip", "Explore the destination"))
				.OnClicked(this, &SBuildSelectionBeta::ExploreDestination_OnClicked)
				[
					SNew(SImage)
					.Image_Lambda([this]
					{
						return GetSelectedBuildType() == EBuildType::Oplog ? FAppStyle::Get().GetBrush("Zen.BrowserView") : FAppStyle::Get().GetBrush("Zen.FolderView");
					})
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];

	// Destination field with presets dropdown, browse button, and filter button
	RightPanel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 0.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SEditableTextBox)
				.HintText_Lambda([this]() { return FText::FromString(GetDefaultDestination()); })
				.Text_Lambda([this]() { return FText::FromString(GetUserSelectedDestination()); })
				.OnTextCommitted_Lambda([this](const FText& NewText, ETextCommit::Type)
				{
					SetUserSelectedDestination(NewText.ToString());
				})
			]
			// Destination presets dropdown
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &SBuildSelectionBeta::MakeDestinationPresetMenu)
				.HasDownArrow(true)
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("PresetsButton", "Presets"))
				]
			]
			// Browse button (non-oplog only)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.Text(LOCTEXT("BrowseButton", "Browse"))
				.Visibility_Lambda([this]()
				{
					return GetSelectedBuildType() != EBuildType::Oplog ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([this]()
				{
					if (IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get())
					{
						FString SelectedDir;
						if (DesktopPlatform->OpenDirectoryDialog(
							FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),
							LOCTEXT("BrowseDestTitle", "Select Download Destination").ToString(),
							GetEffectiveDestination(),
							SelectedDir))
						{
							SetUserSelectedDestination(SelectedDir);
							RefreshMergedArtifactPanel();
						}
					}
					return FReply::Handled();
				})
			]
			// Transfer filter button (non-oplog only)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("ChooseTransferFilterTooltip", "Change what gets downloaded within builds."))
				.Visibility_Lambda([this]()
				{
					return GetSelectedBuildType() != EBuildType::Oplog ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([this]()
				{
					OnChooseTransferFilterClicked();
					return FReply::Handled();
				})
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Zen.Filter"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		];

	// Transfer filter display (non-oplog, read-only summary)
	EBuildType CurrentBuildType = GetSelectedBuildType();
	if (CurrentBuildType != EBuildType::Oplog)
	{
		int CurrentBuildTypeIndex = (int)CurrentBuildType;
		RightPanel->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 2.0f, 0.0f, 0.0f)
			[
				SNew(SEditableTextBox)
				.OverflowPolicy(ETextOverflowPolicy::MiddleEllipsis)
				.IsReadOnly(true)
				.Text_Lambda([this]()
				{
					EBuildType BuildType = GetSelectedBuildType();
					int BuildTypeIndex = (int)BuildType;
					if (!UserSelectedTransferFilters[BuildTypeIndex].ExcludeFilter.IsEmpty())
					{
						return FText::Format(LOCTEXT("TransferFilter_IncludeAndExcludeFormat", "Incl: {0}, Excl: {1}"),
							FText::FromString(UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter),
							FText::FromString(UserSelectedTransferFilters[BuildTypeIndex].ExcludeFilter));
					}
					if (!UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter.IsEmpty())
					{
						return FText::FromString(UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter);
					}
					return LOCTEXT("TransferFilter_DownloadAllFiles", "<All files>");
				})
			];
	}

	// Append build name checkbox
	RightPanel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 4.0f, 0.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsChecked_Lambda([this]
			{
				EBuildType BuildType = GetSelectedBuildType();
				int BuildTypeIndex = (int)BuildType;
				return bAppendBuildNameToDestinations[BuildTypeIndex] ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([this](ECheckBoxState InNewState)
			{
				SetUserSelectedAppendBuildNameToDestination(InNewState == ECheckBoxState::Checked);
			})
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AppendBuildName", "Append build name"))
			]
		];

	RightPanel->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 4.0f, 0.0f, 0.0f)
		[
			MakeDownloadQueueBar()
		];

	// Assemble horizontal layout with resizable splitter
	MergedArtifactPanel->AddSlot()
		.FillWidth(1.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			+ SSplitter::Slot()
			.Value(0.5f)
			[
				SNew(SBox)
				.Padding(FMargin(0.0f, 0.0f, 4.0f, 0.0f))
				[
					LeftPanel
				]
			]
			+ SSplitter::Slot()
			.Value(0.5f)
			[
				SNew(SBox)
				.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
				[
					RightPanel
				]
			]
		];

	RefreshBuildPartList();
}

void SBuildSelectionBeta::RefreshBuildPartList()
{
	using namespace UE::Zen::Build;
	using namespace UE::BuildSelection::Internal;

	if (!BuildPartGrid.IsValid())
	{
		return;
	}
	BuildPartRows.Reset();
	bBuildPartsLoading = false;
	ON_SCOPE_EXIT
	{
		LayoutBuildPartGrid();
	};

	auto AddMessage = [this](const FText& Message)
	{
		BuildPartRows.Add(
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text(Message));
	};

	if (GetSelectedBuildType() == EBuildType::Oplog)
	{
		AddMessage(LOCTEXT("BuildPartsUnavailableForOplog", "Build parts are not selectable for cook snapshots."));
		return;
	}

	FName SelectedConfigurationName(NAME_None);
	if (!ArtifactConfigurationSet.IsEmpty() && SelectedConfiguration && *SelectedConfiguration != TEXT("All"))
	{
		SelectedConfigurationName = FName(*SelectedConfiguration);
	}

	// Each checked artifact within each active group is a build that will be downloaded
	TSharedPtr<FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get();
	TMap<FString, int32> PartPresenceCount;
	int32 NumBuilds = 0;
	int32 NumLoadedBuilds = 0;
	for (const FBuildSelectionBuildGroupPtr& Group : GetActiveBuildGroups())
	{
		for (const FString& ArtifactName : SelectedArtifacts)
		{
			const FArtifact* Artifact = Group->NamedArtifacts.Find(ArtifactName);
			if (!Artifact || (SelectedConfigurationName != NAME_None && !Artifact->Configurations.Contains(SelectedConfigurationName)))
			{
				continue;
			}

			++NumBuilds;
			const FCbObjectId& BuildId = Artifact->BuildRecord.BuildId;
			if (const TArray<FString>* PartNames = BuildPartNamesCache.Find(BuildId))
			{
				++NumLoadedBuilds;
				for (const FString& PartName : *PartNames)
				{
					// The default part is always downloaded so it isn't offered as a choice
					if (!IsDefaultBuildPart(PartName))
					{
						PartPresenceCount.FindOrAdd(PartName, 0)++;
					}
				}
			}
			else if (ServiceInstance && !PendingBuildPartQueries.Contains(BuildId))
			{
				PendingBuildPartQueries.Add(BuildId);
				FString BuildIdString(WriteToString<64>(BuildId));
				TWeakPtr<SBuildSelectionBeta> WeakThis = SharedThis(this);
				ServiceInstance->ListBuildContents(Group->Namespace, Artifact->BuildRecord.BucketId, BuildIdString,
					[WeakThis, BuildId, BuildIdString](TIoStatusOr<FBuildServiceInstance::FListBuildContentsResult>&& Result)
					{
						TArray<FString> PartNames;
						if (Result.IsOk())
						{
							Result.ConsumeValueOrDie().BuildContents.GetKeys(PartNames);
						}
						else
						{
							UE_LOGF(LogBuildSelection, Warning, "Failed to list build parts for build '%ls': %ls", *BuildIdString, *Result.Status().ToString());
						}

						ExecuteOnGameThread(UE_SOURCE_LOCATION,
							[WeakThis, BuildId, PartNames = MoveTemp(PartNames)]() mutable
							{
								if (TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin())
								{
									This->OnBuildPartsRetrieved(BuildId, MoveTemp(PartNames));
								}
							});
					});
			}
		}
	}

	bBuildPartsLoading = NumLoadedBuilds < NumBuilds;

	if (NumBuilds == 0)
	{
		AddMessage(LOCTEXT("BuildPartsNoBuildsSelected", "Select builds to see their parts."));
		return;
	}

	TArray<FString> SortedPartNames;
	PartPresenceCount.GetKeys(SortedPartNames);
	SortedPartNames.Sort();

	// Drop checked parts that no longer belong to any selected build
	if (NumLoadedBuilds == NumBuilds)
	{
		for (auto It = SelectedBuildParts.CreateIterator(); It; ++It)
		{
			if (!PartPresenceCount.Contains(*It))
			{
				It.RemoveCurrent();
			}
		}
	}

	for (const FString& PartName : SortedPartNames)
	{
		TSharedRef<SHorizontalBox> PartRow = SNew(SHorizontalBox);

		if (PartPresenceCount.FindRef(PartName) < NumLoadedBuilds)
		{
			PartRow->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					MakeMissingFromSomeBuildsIndicator()
				];
		}

		PartRow->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, PartName]()
				{
					return SelectedBuildParts.Contains(PartName)
						? ECheckBoxState::Checked
						: ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([this, PartName](ECheckBoxState NewState)
				{
					if (NewState == ECheckBoxState::Checked)
					{
						SelectedBuildParts.Add(PartName);
					}
					else
					{
						SelectedBuildParts.Remove(PartName);
					}
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(PartName))
				]
			];

		BuildPartRows.Add(PartRow);
	}

	if (!bBuildPartsLoading && SortedPartNames.IsEmpty())
	{
		AddMessage(LOCTEXT("BuildPartsNoneFound", "No additional build parts found."));
	}
}

void SBuildSelectionBeta::LayoutBuildPartGrid()
{
	if (!BuildPartGrid.IsValid() || !BuildPartListBox.IsValid())
	{
		return;
	}
	BuildPartGrid->ClearChildren();

	const FVector2f AvailableSize = BuildPartListBox->GetTickSpaceGeometry().GetLocalSize();
	BuildPartGridLayoutSize = AvailableSize;

	const int32 NumItems = BuildPartRows.Num();
	if (NumItems == 0)
	{
		return;
	}

	const FMargin CellPadding(4.0f, 1.0f, 12.0f, 1.0f);
	FVector2f CellSize = FVector2f::ZeroVector;
	for (const TSharedRef<SWidget>& Row : BuildPartRows)
	{
		Row->SlatePrepass();
		CellSize = FVector2f::Max(CellSize, FVector2f(Row->GetDesiredSize()));
	}
	CellSize += FVector2f(CellPadding.GetDesiredSize());

	// Use as many rows as fit vertically, then spread the parts evenly across the resulting columns
	auto ComputeNumColumns = [NumItems, CellSize](float AvailableHeight)
	{
		const int32 MaxRows = FMath::Max(1, FMath::FloorToInt32(AvailableHeight / CellSize.Y));
		return FMath::DivideAndRoundUp(NumItems, MaxRows);
	};

	int32 NumColumns = 1;
	if (AvailableSize.Y > 0.0f)
	{
		NumColumns = ComputeNumColumns(AvailableSize.Y);
		if (static_cast<float>(NumColumns) * CellSize.X > AvailableSize.X)
		{
			// Columns overflow horizontally; leave room for the horizontal scroll bar
			const float ScrollBarAllowance = 16.0f;
			NumColumns = ComputeNumColumns(AvailableSize.Y - ScrollBarAllowance);
		}
	}
	const int32 NumRows = FMath::DivideAndRoundUp(NumItems, NumColumns);

	for (int32 Index = 0; Index < NumItems; ++Index)
	{
		BuildPartGrid->AddSlot(Index / NumRows, Index % NumRows)
			.Padding(CellPadding)
			[
				BuildPartRows[Index]
			];
	}
}

void SBuildSelectionBeta::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (BuildPartListBox.IsValid())
	{
		const FVector2f AvailableSize = BuildPartListBox->GetTickSpaceGeometry().GetLocalSize();
		if (!AvailableSize.Equals(BuildPartGridLayoutSize, 1.0f))
		{
			LayoutBuildPartGrid();
		}
	}
}

void SBuildSelectionBeta::OnBuildPartsRetrieved(const FCbObjectId& BuildId, TArray<FString>&& PartNames)
{
	PendingBuildPartQueries.Remove(BuildId);
	PartNames.Sort();
	BuildPartNamesCache.Add(BuildId, MoveTemp(PartNames));
	RefreshBuildPartList();
}

TSharedRef<SWidget> SBuildSelectionBeta::MakeDownloadQueueBar()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 8.0f, 0.0f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text_Lambda([this]()
			{
				return FText::Format(LOCTEXT("QueuedCountFormat", "Queued: {0}"), FText::AsNumber(DownloadQueue.Num()));
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("AddToQueueButton", "Add to Queue"))
			.ToolTipText(LOCTEXT("AddToQueueButtonTooltip", "Add the current selection to the download queue. The queue is kept when you change stream, project or build type."))
			.IsEnabled(this, &SBuildSelectionBeta::HasPlannedDownloads)
			.OnClicked_Lambda([this]()
			{
				AddPlannedDownloadsToQueue();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("PreviewButton", "Preview"))
			.ToolTipText(LOCTEXT("PreviewButtonTooltip", "Show the builds, build parts and destinations that will be downloaded"))
			.IsEnabled(this, &SBuildSelectionBeta::CanDownloadCheckedArtifacts)
			.OnClicked_Lambda([this]()
			{
				ShowDownloadPreview();
				return FReply::Handled();
			})
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("PrimaryButton"))
			.Text(LOCTEXT("DownloadButton", "Download"))
			.IsEnabled(this, &SBuildSelectionBeta::CanDownloadCheckedArtifacts)
			.OnClicked_Lambda([this]()
			{
				DownloadCheckedArtifacts();
				return FReply::Handled();
			})
		];
}

bool SBuildSelectionBeta::HasPlannedDownloads() const
{
	return !SelectedArtifacts.IsEmpty() && !GetEffectiveDestination().IsEmpty() && !bBuildPartsLoading && !GatherPlannedDownloads().IsEmpty();
}

bool SBuildSelectionBeta::CanDownloadCheckedArtifacts() const
{
	return !bDownloadPreparing && (!DownloadQueue.IsEmpty() || HasPlannedDownloads());
}

TArray<SBuildSelectionBeta::FPlannedDownload> SBuildSelectionBeta::GatherPlannedDownloads() const
{
	using namespace UE::BuildSelection::Internal;

	FName SelectedConfigurationName(NAME_None);
	if (!ArtifactConfigurationSet.IsEmpty() && SelectedConfiguration && *SelectedConfiguration != TEXT("All"))
	{
		SelectedConfigurationName = FName(*SelectedConfiguration);
	}

	const bool bSelectParts = GetSelectedBuildType() != EBuildType::Oplog;
	TArray<FString> SortedArtifactNames = SelectedArtifacts.Array();
	SortedArtifactNames.Sort();

	TArray<FPlannedDownload> PlannedDownloads;
	for (const FBuildSelectionBuildGroupPtr& Group : GetActiveBuildGroups())
	{
		for (const FString& ArtifactName : SortedArtifactNames)
		{
			const FArtifact* Artifact = Group->NamedArtifacts.Find(ArtifactName);
			if (!Artifact || (SelectedConfigurationName != NAME_None && !Artifact->Configurations.Contains(SelectedConfigurationName)))
			{
				continue;
			}

			// Only the default part and the checked parts are downloaded; builds with none of them (or whose parts are unknown) are skipped
			TArray<FString> PartNames;
			if (bSelectParts)
			{
				if (const TArray<FString>* AvailablePartNames = BuildPartNamesCache.Find(Artifact->BuildRecord.BuildId))
				{
					PartNames = SelectBuildPartsToDownload(*AvailablePartNames, SelectedBuildParts);
				}
				if (PartNames.IsEmpty())
				{
					continue;
				}
			}

			FPlannedDownload& Download = PlannedDownloads.AddDefaulted_GetRef();
			Download.Group = Group;
			Download.ArtifactName = ArtifactName;
			Download.Artifact = Artifact;
			Download.PartNames = MoveTemp(PartNames);
		}
	}
	return PlannedDownloads;
}

bool SBuildSelectionBeta::IsAlreadyQueued(const FQueuedDownload& Candidate) const
{
	return DownloadQueue.ContainsByPredicate([&Candidate](const FQueuedDownload& Existing)
	{
		return Existing.BuildId == Candidate.BuildId
			&& Existing.ArtifactName == Candidate.ArtifactName
			&& Existing.BuildType == Candidate.BuildType
			&& Existing.PartNames == Candidate.PartNames;
	});
}

SBuildSelectionBeta::FQueuedDownload SBuildSelectionBeta::MakeQueuedDownload(FPlannedDownload&& Planned) const
{
	FQueuedDownload Entry;
	Entry.Group = Planned.Group;
	Entry.ArtifactName = MoveTemp(Planned.ArtifactName);
	Entry.BuildId = Planned.Artifact->BuildRecord.BuildId;
	Entry.PartNames = MoveTemp(Planned.PartNames);
	Entry.BuildType = GetSelectedBuildType();
	Entry.Stream = SelectedStream ? *SelectedStream : FString();
	Entry.Project = SelectedProject ? *SelectedProject : FString();
	return Entry;
}

int32 SBuildSelectionBeta::AddPlannedDownloadsToQueue()
{
	int32 NumAdded = 0;
	for (FPlannedDownload& Planned : GatherPlannedDownloads())
	{
		FQueuedDownload Entry = MakeQueuedDownload(MoveTemp(Planned));
		if (!IsAlreadyQueued(Entry))
		{
			DownloadQueue.Add(MoveTemp(Entry));
			++NumAdded;
		}
	}
	return NumAdded;
}

void SBuildSelectionBeta::ShowDownloadPreview()
{
	if (!SpaceEstimator)
	{
		SpaceEstimator = MakeShared<FBuildDownloadSpaceEstimator>();
	}

	TWeakPtr<SBuildSelectionBeta> WeakThis = StaticCastSharedRef<SBuildSelectionBeta>(AsShared());

	if (!FDialogCommands::IsRegistered())
	{
		FDialogCommands::Register();
	}

	TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
		.Title(LOCTEXT("PreviewTitle", "Download Preview"))
		.ClientSize(FVector2D(800, 560))
		.UseScrollBox(false)
		.HAlignContent(HAlign_Fill)
		.VAlignContent(VAlign_Fill)
		.Content()
		[
			SNew(SBuildDownloadPreview)
			.SpaceEstimator(SpaceEstimator)
			.BuildServiceInstance(BuildServiceInstance.Get())
			.OnGatherRows_Lambda([WeakThis]()
			{
				TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
				return This ? This->GatherDownloadPreviewRows() : TArray<FBuildDownloadPreviewRow>();
			})
			.CanRemoveRows_Lambda([WeakThis]()
			{
				// The queue is being downloaded, so it can no longer be edited
				TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
				return This && !This->bDownloadPreparing;
			})
			.DestinationHintText_Lambda([WeakThis]() { TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin(); return This ? FText::FromString(This->GetDefaultDestination()) : FText(); })
			.DestinationText_Lambda([WeakThis]() { TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin(); return This ? FText::FromString(This->GetUserSelectedDestination()) : FText(); })
			.OnDestinationCommitted_Lambda([WeakThis](const FText& NewText, ETextCommit::Type)
			{
				TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
				if (This && This->GetUserSelectedDestination() != NewText.ToString())
				{
					This->SetUserSelectedDestination(NewText.ToString());
				}
			})
			.BrowseVisibility_Lambda([WeakThis]()
			{
				TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
				return This && This->GetSelectedBuildType() != EBuildType::Oplog ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.OnBrowse_Lambda([WeakThis]()
			{
				TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
				IDesktopPlatform* DesktopPlatform = FDesktopPlatformModule::Get();
				if (This && DesktopPlatform)
				{
					FString SelectedDir;
					if (DesktopPlatform->OpenDirectoryDialog(
						FSlateApplication::Get().FindBestParentWindowHandleForDialogs(This.ToSharedRef()),
						LOCTEXT("BrowseDestTitle", "Select Download Destination").ToString(),
						This->GetEffectiveDestination(),
						SelectedDir))
					{
						This->SetUserSelectedDestination(SelectedDir);
						This->RefreshMergedArtifactPanel();
					}
				}
			})
		]
		.Buttons({
			SCustomDialog::FButton(LOCTEXT("PreviewClose", "Close"))
		});

	Dialog->Show();
}

TArray<FBuildDownloadPreviewRow> SBuildSelectionBeta::GatherDownloadPreviewRows()
{
	// The queue first, then the selected builds that have not been queued
	TArray<FQueuedDownload> Downloads = DownloadQueue;
	const int32 NumQueued = Downloads.Num();
	for (FPlannedDownload& Planned : GatherPlannedDownloads())
	{
		FQueuedDownload Entry = MakeQueuedDownload(MoveTemp(Planned));
		if (!IsAlreadyQueued(Entry))
		{
			Downloads.Add(MoveTemp(Entry));
		}
	}

	TSet<const SBuildSelection::FBuildGroup*> Groups;
	for (const FQueuedDownload& Download : Downloads)
	{
		Groups.Add(Download.Group.Get());
	}
	const bool bSeparateGroups = Groups.Num() > 1;

	TWeakPtr<SBuildSelectionBeta> WeakThis = StaticCastSharedRef<SBuildSelectionBeta>(AsShared());

	TArray<FBuildDownloadPreviewRow> Rows;
	Rows.Reserve(Downloads.Num());
	for (int32 Index = 0; Index < Downloads.Num(); ++Index)
	{
		const FQueuedDownload& Download = Downloads[Index];
		const bool bIsOplog = Download.BuildType == EBuildType::Oplog;
		const UE::BuildSelection::Internal::FArtifact* Artifact = Download.Group->NamedArtifacts.Find(Download.ArtifactName);

		FString Destination;
		FString OplogId;
		if (Artifact)
		{
			GetDownloadDestination(*Download.Group, Download.ArtifactName, *Artifact, Download.BuildType, Download.Project, bSeparateGroups, Destination, OplogId);
		}

		FBuildDownloadPreviewRow& Row = Rows.AddDefaulted_GetRef();
		Row.Title = FText::Format(LOCTEXT("PreviewBuildName", "{0} - {1}"), FText::FromString(Download.Group->DisplayName), FText::FromString(Download.ArtifactName));
		if (bIsOplog)
		{
			Row.PartsText = LOCTEXT("PreviewPartsOplog", "Not applicable to cook snapshots");
		}
		else if (Download.PartNames.IsEmpty())
		{
			Row.PartsText = LOCTEXT("PreviewPartsAll", "All parts");
		}
		else
		{
			Row.PartsText = FText::FromString(FString::Join(Download.PartNames, TEXT(", ")));
		}
		Row.DestinationText = bIsOplog
			? FText::Format(LOCTEXT("PreviewOplogDestination", "Zen project '{0}', oplog '{1}'"), FText::FromString(Destination), FText::FromString(OplogId))
			: FText::FromString(Destination);
		Row.DestinationPath = bIsOplog ? FString() : Destination;
		Row.bIsOplog = bIsOplog;
		Row.bIsAvailable = Artifact != nullptr;
		Row.Namespace = Download.Group->Namespace;
		Row.Bucket = Artifact ? Artifact->BuildRecord.BucketId : FString();
		Row.BuildId = Download.BuildId;
		Row.PartNames = Download.PartNames;

		if (Index < NumQueued)
		{
			Row.RemoveFromQueue = [WeakThis, RowKey = Download]()
			{
				if (TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin())
				{
					This->DownloadQueue.RemoveAll([&RowKey](const FQueuedDownload& Queued)
					{
						return Queued.BuildId == RowKey.BuildId
							&& Queued.ArtifactName == RowKey.ArtifactName
							&& Queued.BuildType == RowKey.BuildType
							&& Queued.PartNames == RowKey.PartNames;
					});
				}
			};
		}
	}
	return Rows;
}

void SBuildSelectionBeta::DownloadCheckedArtifacts()
{
	if (bDownloadPreparing || !BuildServiceInstance.Get())
	{
		return;
	}

	// The queue is what gets downloaded; selected builds that were never queued are offered separately
	TArray<FQueuedDownload> Entries = DownloadQueue;
	TArray<FQueuedDownload> Unqueued;
	if (HasPlannedDownloads())
	{
		for (FPlannedDownload& Planned : GatherPlannedDownloads())
		{
			FQueuedDownload Entry = MakeQueuedDownload(MoveTemp(Planned));
			if (!IsAlreadyQueued(Entry))
			{
				Unqueued.Add(MoveTemp(Entry));
			}
		}
	}

	if (!Unqueued.IsEmpty())
	{
		if (!FDialogCommands::IsRegistered())
		{
			FDialogCommands::Register();
		}

		TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(LOCTEXT("UnqueuedTitle", "Selected Builds Not Queued"))
			.Content()
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text(FText::Format(LOCTEXT("UnqueuedMessage", "{0} selected {0}|plural(one=build is,other=builds are) not in the download queue. Add {0}|plural(one=it,other=them) to the queue and download, or download only the {1} already queued?"), Unqueued.Num(), DownloadQueue.Num()))
			]
			.Buttons({
				SCustomDialog::FButton(LOCTEXT("UnqueuedAdd", "Add and Download")).SetPrimary(true),
				SCustomDialog::FButton(LOCTEXT("UnqueuedSkip", "Skip Them")).SetIsEnabled(!DownloadQueue.IsEmpty()),
				SCustomDialog::FButton(LOCTEXT("UnqueuedCancel", "Cancel"), FSimpleDelegate(), SCustomDialog::EButtonRole::Cancel)
			});

		const int32 Choice = Dialog->ShowModal();
		if (Choice == 0)
		{
			for (const FQueuedDownload& Entry : Unqueued)
			{
				DownloadQueue.Add(Entry);
			}
			Entries.Append(MoveTemp(Unqueued));
		}
		else if (Choice != 1)
		{
			return;
		}
	}

	if (Entries.IsEmpty())
	{
		return;
	}

	CheckSpaceAndDownloadQueue(MoveTemp(Entries));
}

void SBuildSelectionBeta::CheckSpaceAndDownloadQueue(TArray<FQueuedDownload>&& Entries)
{
	using namespace UE::Zen::Build;

	TSharedPtr<FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get();
	if (!ServiceInstance)
	{
		return;
	}
	if (!SpaceEstimator)
	{
		SpaceEstimator = MakeShared<FBuildDownloadSpaceEstimator>();
	}

	// Shared by the per-entry estimate callbacks, which all run on the game thread
	struct FEstimateState
	{
		TArray<FQueuedDownload> Entries;
		TArray<uint64> Sizes;
		int32 NumPending = 0;
		int32 NumFailed = 0;
	};
	TSharedRef<FEstimateState> State = MakeShared<FEstimateState>();
	State->Entries = MoveTemp(Entries);
	State->Sizes.SetNumZeroed(State->Entries.Num());
	State->NumPending = State->Entries.Num();

	// Blocks a second Download until this one has started its downloads or been cancelled
	bDownloadPreparing = true;

	TWeakPtr<SBuildSelectionBeta> WeakThis = StaticCastSharedRef<SBuildSelectionBeta>(AsShared());

	auto OnAllEstimated = [WeakThis, State]()
	{
		TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
		if (!This)
		{
			return;
		}
		ON_SCOPE_EXIT { This->bDownloadPreparing = false; };

		TSet<const SBuildSelection::FBuildGroup*> Groups;
		for (const FQueuedDownload& Entry : State->Entries)
		{
			Groups.Add(Entry.Group.Get());
		}
		const bool bSeparateGroups = Groups.Num() > 1;

		// Expected bytes per destination volume. Oplogs are not sized, so they are left out.
		struct FVolumeNeed
		{
			uint64 ExpectedBytes = 0;
			uint64 FreeBytes = 0;
		};
		TMap<FString, FVolumeNeed> VolumeNeeds;
		for (int32 Index = 0; Index < State->Entries.Num(); ++Index)
		{
			const FQueuedDownload& Entry = State->Entries[Index];
			const UE::BuildSelection::Internal::FArtifact* Artifact = Entry.Group->NamedArtifacts.Find(Entry.ArtifactName);
			if (!Artifact || Entry.BuildType == EBuildType::Oplog)
			{
				continue;
			}

			FString Destination;
			FString OplogId;
			This->GetDownloadDestination(*Entry.Group, Entry.ArtifactName, *Artifact, Entry.BuildType, Entry.Project, bSeparateGroups, Destination, OplogId);

			FDestinationDiskSpace Space;
			if (!FBuildDownloadSpaceEstimator::GetDestinationDiskSpace(Destination, Space))
			{
				continue;
			}
			FVolumeNeed& Need = VolumeNeeds.FindOrAdd(FBuildDownloadSpaceEstimator::GetVolumeKey(Space.ResolvedPath));
			Need.ExpectedBytes += State->Sizes[Index];
			Need.FreeBytes = Space.FreeBytes;
		}

		TArray<FString> ShortageLines;
		for (const TPair<FString, FVolumeNeed>& Volume : VolumeNeeds)
		{
			if (Volume.Value.ExpectedBytes > Volume.Value.FreeBytes)
			{
				ShortageLines.Add(FText::Format(LOCTEXT("SpaceShortageLine", "{0}  -  {1} free, about {2} needed"),
					FText::FromString(Volume.Key),
					FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(Volume.Value.FreeBytes)),
					FText::FromString(FBuildDownloadSpaceEstimator::FormatSize(Volume.Value.ExpectedBytes))).ToString());
			}
		}

		if (!ShortageLines.IsEmpty())
		{
			if (!FDialogCommands::IsRegistered())
			{
				FDialogCommands::Register();
			}

			FText Message = FText::Format(LOCTEXT("SpaceShortageMessage", "There may not be enough free disk space for this download:\n\n{0}\n\nDownloads can reuse files that are already on disk, so the real requirement may be lower."),
				FText::FromString(FString::Join(ShortageLines, TEXT("\n"))));
			if (State->NumFailed > 0)
			{
				Message = FText::Format(LOCTEXT("SpaceShortageWithFailures", "{0}\n\nThe size of {1} {1}|plural(one=build,other=builds) could not be determined and is not included."), Message, State->NumFailed);
			}

			TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
				.Title(LOCTEXT("SpaceShortageTitle", "Low Disk Space"))
				.Icon(FAppStyle::Get().GetBrush("Icons.WarningWithColor"))
				.Content()
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text(Message)
				]
				.Buttons({
					SCustomDialog::FButton(LOCTEXT("SpaceShortageContinue", "Download Anyway")),
					SCustomDialog::FButton(LOCTEXT("SpaceShortageCancel", "Cancel"), FSimpleDelegate(), SCustomDialog::EButtonRole::Cancel).SetPrimary(true)
				});
			if (Dialog->ShowModal() != 0)
			{
				return;
			}
		}

		TArray<FQueuedDownload> Failed;
		const TArray<FQueuedDownload> StartedEntries = This->StartQueuedDownloads(State->Entries, Failed);

		// Only what was started is no longer pending; the rest stays queued
		This->DownloadQueue.RemoveAll([&StartedEntries](const FQueuedDownload& Queued)
		{
			return StartedEntries.ContainsByPredicate([&Queued](const FQueuedDownload& Started)
			{
				return Started.BuildId == Queued.BuildId
					&& Started.ArtifactName == Queued.ArtifactName
					&& Started.BuildType == Queued.BuildType
					&& Started.PartNames == Queued.PartNames;
			});
		});

		if (!Failed.IsEmpty())
		{
			TArray<FString> FailedNames;
			for (const FQueuedDownload& Entry : Failed)
			{
				FailedNames.Add(FString::Printf(TEXT("%s - %s"), *Entry.Group->DisplayName, *Entry.ArtifactName));
			}

			if (!FDialogCommands::IsRegistered())
			{
				FDialogCommands::Register();
			}
			TSharedRef<SCustomDialog> FailedDialog = SNew(SCustomDialog)
				.Title(LOCTEXT("DownloadsNotStartedTitle", "Downloads Not Started"))
				.Icon(FAppStyle::Get().GetBrush("Icons.WarningWithColor"))
				.Content()
				[
					SNew(STextBlock)
					.AutoWrapText(true)
					.Text(FText::Format(LOCTEXT("DownloadsNotStartedMessage", "{0} {0}|plural(one=download,other=downloads) could not be started and {0}|plural(one=was,other=were) left in the queue:\n\n{1}"),
						Failed.Num(), FText::FromString(FString::Join(FailedNames, TEXT("\n")))))
				]
				.Buttons({
					SCustomDialog::FButton(LOCTEXT("DownloadsNotStartedOk", "OK"))
				});
			FailedDialog->ShowModal();
		}
	};

	// Counting the unissued entries as pending keeps OnAllEstimated from firing before every entry has been looked at
	auto CompleteOne = [State, OnAllEstimated]()
	{
		if (--State->NumPending == 0)
		{
			OnAllEstimated();
		}
	};

	for (int32 Index = 0; Index < State->Entries.Num(); ++Index)
	{
		const FQueuedDownload& Entry = State->Entries[Index];
		const UE::BuildSelection::Internal::FArtifact* Artifact = Entry.Group->NamedArtifacts.Find(Entry.ArtifactName);
		// Oplog storage is deduplicated, so a size estimate is slow to produce and says little about the space needed
		if (!Artifact || Entry.BuildType == EBuildType::Oplog)
		{
			CompleteOne();
			continue;
		}

		SpaceEstimator->EstimateDownloadSize(ServiceInstance, Entry.Group->Namespace, Artifact->BuildRecord.BucketId, Entry.BuildId, Entry.PartNames,
			[State, Index, CompleteOne](bool bSuccess, uint64 SizeBytes)
			{
				if (bSuccess)
				{
					State->Sizes[Index] = SizeBytes;
				}
				else
				{
					++State->NumFailed;
				}
				CompleteOne();
			});
	}
}

TArray<SBuildSelectionBeta::FQueuedDownload> SBuildSelectionBeta::StartQueuedDownloads(const TArray<FQueuedDownload>& Entries, TArray<FQueuedDownload>& OutFailed)
{
	TArray<FQueuedDownload> Started;
	TSet<const SBuildSelection::FBuildGroup*> Groups;
	for (const FQueuedDownload& Entry : Entries)
	{
		Groups.Add(Entry.Group.Get());
	}
	const bool bSeparateGroups = Groups.Num() > 1;

	UE_LOGF(LogBuildSelection, Log, "Beta Download - %d queued build(s) to download", Entries.Num());

	for (const FQueuedDownload& Entry : Entries)
	{
		const UE::BuildSelection::Internal::FArtifact* Artifact = Entry.Group->NamedArtifacts.Find(Entry.ArtifactName);
		if (!Artifact)
		{
			UE_LOGF(LogBuildSelection, Warning, "Beta Download -   Artifact '%ls' is no longer available in group '%ls', skipping",
				*Entry.ArtifactName, *Entry.Group->DisplayName);
			OutFailed.Add(Entry);
			continue;
		}

		UE_LOGF(LogBuildSelection, Log, "Beta Download -   Downloading artifact '%ls' from group '%ls' (CL %ls), stream: %ls, project: %ls, parts: %ls",
			*Entry.ArtifactName, *Entry.Group->DisplayName, *Entry.Group->CommitIdentifier, *Entry.Stream, *Entry.Project,
			Entry.PartNames.IsEmpty() ? TEXT("all") : *FString::Join(Entry.PartNames, TEXT(", ")));
		if (DownloadItem(*Entry.Group, Entry.ArtifactName, *Artifact, Entry.BuildType, Entry.Project, bSeparateGroups, FString(), TArray<FString>(Entry.PartNames)))
		{
			Started.Add(Entry);
		}
		else
		{
			OutFailed.Add(Entry);
		}
	}
	return Started;
}

void SBuildSelectionBeta::GetDownloadDestination(const SBuildSelection::FBuildGroup& Group, const FString& ArtifactName, const UE::BuildSelection::Internal::FArtifact& Artifact, EBuildType BuildType, const FString& Project, bool bSeparateGroups, FString& OutDestination, FString& OutOplogId) const
{
	const FString DestinationPlatformName = GetBuildDestinationPlatformName(Artifact.BuildRecord, ArtifactName);
	const bool bAppendBuildNameToDestination = bAppendBuildNameToDestinations[(int)BuildType];

	OutOplogId.Reset();
	if (BuildType == EBuildType::Oplog)
	{
		OutDestination = GetEffectiveDestination(BuildType, Project);
		OutOplogId = DestinationPlatformName;
		// Keep builds from different groups in separate oplogs when downloading more than one group at a time
		if (bAppendBuildNameToDestination || bSeparateGroups)
		{
			OutOplogId = FString::Printf(TEXT("%s.%s"), *OutOplogId, *SanitizeForZenId(Group.DisplayName));
		}
	}
	else
	{
		// Keep builds from different groups apart when downloading more than one group at a time
		if (bAppendBuildNameToDestination || bSeparateGroups)
		{
			OutDestination = FPaths::Combine(GetEffectiveDestination(BuildType, Project), SanitizeForPath(Group.DisplayName), DestinationPlatformName);
		}
		else
		{
			OutDestination = FPaths::Combine(GetEffectiveDestination(BuildType, Project), DestinationPlatformName);
		}
		FPaths::MakePlatformFilename(OutDestination);
	}
}

bool SBuildSelectionBeta::DownloadItem(const SBuildSelection::FBuildGroup& Group, const FString& ArtifactName, const UE::BuildSelection::Internal::FArtifact& Artifact, EBuildType BuildType, const FString& Project, bool bSeparateGroups, FString&& DownloadSpecJSONContents, TArray<FString>&& PartNames)
{
	using namespace UE::Zen::Build;

	TSharedPtr<FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get();
	if (!ServiceInstance)
	{
		return false;
	}

	FName TargetPlatformName = NAME_None;
	if (FCbFieldView PlatformField = Artifact.BuildRecord.Metadata["platform"]; PlatformField.HasValue() && !PlatformField.HasError())
	{
		TargetPlatformName = FName(PlatformField.AsString());
	}

	int BuildTypeIndex = (int)BuildType;

	FString TransferName = FString::Printf(TEXT("%s-%s"), *Group.DisplayName, *GetBuildDestinationPlatformName(Artifact.BuildRecord, ArtifactName));

	FString Destination;
	FString DestinationOplogId;
	GetDownloadDestination(Group, ArtifactName, Artifact, BuildType, Project, bSeparateGroups, Destination, DestinationOplogId);

	if (BuildType == EBuildType::Oplog)
	{
		// Oplog download via StartOplogBuildTransfer
		FString RootDir = FPaths::RootDir();
		FString EngineDir = FPaths::EngineDir();
		FString ProjectFilename;

		if (!Project.IsEmpty())
		{
			ProjectFilename = FUProjectDictionary::GetDefault().GetProjectPathForGame(*Project);
		}

		if (ProjectFilename.IsEmpty() && UserSelectedProjectDictionary)
		{
			RootDir = UserSelectedProjectDictionaryRootDir;
			EngineDir = FPaths::Combine(RootDir, TEXT("Engine"));
			if (!Project.IsEmpty())
			{
				ProjectFilename = UserSelectedProjectDictionary->GetProjectPathForGame(*Project);
			}
		}

		if (ProjectFilename.IsEmpty() && FallbackProjectDictionary)
		{
			RootDir = FallbackProjectDictionaryRootDir;
			EngineDir = FPaths::Combine(RootDir, TEXT("Engine"));
			if (!Project.IsEmpty())
			{
				ProjectFilename = FallbackProjectDictionary->GetProjectPathForGame(*Project);
			}
		}

		EBuildTransferRequestFlags RequestFlags = EBuildTransferRequestFlags::Clean;
		PreOplogBuildTransfer.ExecuteIfBound(RequestFlags);

		FBuildServiceInstance::FBuildTransfer BuildTransfer =
			ServiceInstance->StartOplogBuildTransfer(
				Artifact.BuildRecord.BuildId,
				TransferName,
				Destination,
				DestinationOplogId,
				RootDir,
				EngineDir,
				ProjectFilename,
				Group.Namespace,
				Artifact.BuildRecord.BucketId,
				TargetPlatformName,
				RequestFlags);
		OnBuildTransferStarted.ExecuteIfBound(BuildTransfer, Group.DisplayName, ArtifactName, Group.CommitIdentifier);
	}
	else
	{
		// Non-oplog download via StartBuildTransfer
		EBuildTransferRequestFlags RequestFlags = EBuildTransferRequestFlags::Scavenge;
		PreBuildTransfer.ExecuteIfBound(RequestFlags);

		// Name the transfer before DownloadSpecJSONContents is moved from
		FString BuildTransferName = FString::Printf(TEXT("%s%s"), *Group.DisplayName, DownloadSpecJSONContents.IsEmpty() ? TEXT("") : TEXT("*"));

		FBuildServiceInstance::FBuildTransfer BuildTransfer =
			ServiceInstance->StartBuildTransfer(
				Artifact.BuildRecord.BuildId,
				TransferName,
				Destination,
				Group.Namespace,
				Artifact.BuildRecord.BucketId,
				DownloadSpecJSONContents.IsEmpty() ? UserSelectedTransferFilters[BuildTypeIndex].IncludeFilter : FString(),
				DownloadSpecJSONContents.IsEmpty() ? UserSelectedTransferFilters[BuildTypeIndex].ExcludeFilter : FString(),
				MoveTemp(DownloadSpecJSONContents),
				TArray<FString>(),
				MoveTemp(PartNames),
				RequestFlags);
		OnBuildTransferStarted.ExecuteIfBound(BuildTransfer, BuildTransferName, ArtifactName, Group.CommitIdentifier);
	}

	return true;
}

EColumnSortMode::Type SBuildSelectionBeta::GetColumnSortMode(const FName ColumnId) const
{
	return (BuildGroupSortByColumn == ColumnId) ? BuildGroupSortMode : EColumnSortMode::None;
}

void SBuildSelectionBeta::OnColumnSortModeChanged(const EColumnSortPriority::Type /*SortPriority*/, const FName& ColumnId, const EColumnSortMode::Type InSortMode)
{
	BuildGroupSortByColumn = ColumnId;
	BuildGroupSortMode = InSortMode;
	RefreshPresentedBuildGroups();
	BuildGroupListView->RequestListRefresh();
}

void SBuildSelectionBeta::RebuildLists()
{
	using namespace UE::Zen::Build;
	using namespace UE::BuildSelection::Internal;

	if (!bIsActive)
	{
		bListsDirty = true;
		return;
	}
	bListsDirty = false;

	BuildListRefreshesInProgress.fetch_add(1);
	// Clear any prior build-list failure as a fresh retrieval begins, so a stale
	// error doesn't linger across the reload.
	BuildListFailureMessage = FText();
	StreamList.Empty();
	ProjectList.Empty();
	BuildTypeList.Empty();
	PlatformList.Empty();

	TArray<FString> Namespaces;
	TMultiMap<FString, FString> NamespacesAndBuckets;

	if (TSharedPtr<FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get())
	{
		TArray<FString> Projects;
		TArray<FString> Streams;
		TArray<FString> BuildTypes;
		TArray<FString> Platforms;
		NamespacesAndBuckets = ServiceInstance->GetNamespacesAndBuckets();

		auto ConvertToSharedPtrs = [](TArray<FString>& Strings, TArray<TSharedPtr<FString>>& SharedStrings)
		{
			Strings.StableSort();
			for (FString& String : Strings)
			{
				SharedStrings.Add(MakeShared<FString>(MoveTemp(String)));
			}
		};

		NamespacesAndBuckets.GetKeys(Namespaces);

		// Parse each bucket into structured info
		TArray<TPair<FString, FBuildListRetriever::FBucketInfo>> ParsedBuckets;
		for (const TPair<FString, FString>& NamespaceAndBucket : NamespacesAndBuckets)
		{
			FBuildListRetriever::FBucketInfo BucketInfo;
			if (FBuildListRetriever::GetBucketInfo(NamespaceAndBucket.Value, BucketInfo))
			{
				ParsedBuckets.Emplace(NamespaceAndBucket.Key, MoveTemp(BucketInfo));
			}
		}

		// Stream list generation and selection conforming. Prefer the requested/saved branch, then the branch this
		// tool was built from, then whatever stream comes first, so a saved stream that is no longer offered does not
		// leave an arbitrary stream selected on every launch.
		int32 RequestedStreamIndex = INDEX_NONE;
		int32 BuiltFromStreamIndex = INDEX_NONE;
		for (const TPair<FString, FBuildListRetriever::FBucketInfo>& ParsedBucket : ParsedBuckets)
		{
			int32 CurrentIndex = Streams.AddUnique(ParsedBucket.Value.Stream);
			if (!BranchName.IsEmpty() && (Streams[CurrentIndex] == BranchName))
			{
				RequestedStreamIndex = CurrentIndex;
			}
			if (!BuiltFromBranch.IsEmpty() && (Streams[CurrentIndex] == BuiltFromBranch))
			{
				BuiltFromStreamIndex = CurrentIndex;
			}
		}
		const int32 DefaultStreamIndex = RequestedStreamIndex != INDEX_NONE ? RequestedStreamIndex : (BuiltFromStreamIndex != INDEX_NONE ? BuiltFromStreamIndex : 0);
		FString DefaultStreamValue = Streams.Num() > 0 ? Streams[DefaultStreamIndex] : TEXT("");
		ConvertToSharedPtrs(Streams, StreamList);
		// Must search to find DefaultStreamIndex because it will have re-sorted in ConverToSharedPtrs
		const TSharedPtr<FString>* DefaultStreamListItem = StreamList.FindByPredicate([&DefaultStreamValue](const TSharedPtr<FString>& Item)
		{
			return *Item == DefaultStreamValue;
		});
		if (!SelectedStream && DefaultStreamListItem)
		{
			// Applying the default must not persist it: when the saved stream is not in this list (different
			// host, or a stream that no longer exists) the fallback would otherwise overwrite the user's choice.
			SelectedStream = *DefaultStreamListItem;
		}
		ConformSelection(SelectedStream, StreamList);

		// Project list generation and selection conforming
		for (const TPair<FString, FBuildListRetriever::FBucketInfo>& ParsedBucket : ParsedBuckets)
		{
			if (SelectedStream && ParsedBucket.Value.Stream != *SelectedStream)
			{
				continue;
			}
			Projects.AddUnique(ParsedBucket.Value.Project);
		}

		if (!SelectedProject)
		{
			if (FString PastProject; ReadSetting(TEXT("Project"), PastProject))
			{
				SelectedProject = MakeShared<FString>(MoveTemp(PastProject));
			}
		}
		ConvertToSharedPtrs(Projects, ProjectList);
		ConformSelection(SelectedProject, ProjectList);

		// BuildType list generation and selection conforming
		for (const TPair<FString, FBuildListRetriever::FBucketInfo>& ParsedBucket : ParsedBuckets)
		{
			if (SelectedStream && ParsedBucket.Value.Stream != *SelectedStream)
			{
				continue;
			}
			if (SelectedProject && ParsedBucket.Value.Project != *SelectedProject)
			{
				continue;
			}
			BuildTypes.AddUnique(ParsedBucket.Value.BuildType);
		}

		if (!SelectedBuildType)
		{
			if (FString PastBuildType; ReadSetting(TEXT("BuildType"), PastBuildType))
			{
				SelectedBuildType = MakeShared<FString>(MoveTemp(PastBuildType));
			}
		}
		ConvertToSharedPtrs(BuildTypes, BuildTypeList);

		// Sort by default selection ordering
		TArray<TSharedPtr<FString>> BuildTypeListSortedByDefaultPreference = BuildTypeList;
		BuildTypeListSortedByDefaultPreference.StableSort([this](const TSharedPtr<FString>& A, const TSharedPtr<FString>& B)
		{
			int ASelectionOrdering = ConvertBuildTypeToDefaultSelectionOrdering(*A);
			int BSelectionOrdering = ConvertBuildTypeToDefaultSelectionOrdering(*B);
			if (ASelectionOrdering != BSelectionOrdering)
			{
				return ASelectionOrdering >= BSelectionOrdering;
			}
			return *A < *B;
		});
		ConformSelection(SelectedBuildType, BuildTypeListSortedByDefaultPreference);

		// Platform list generation
		for (const TPair<FString, FBuildListRetriever::FBucketInfo>& ParsedBucket : ParsedBuckets)
		{
			if (SelectedStream && ParsedBucket.Value.Stream != *SelectedStream)
			{
				continue;
			}
			if (SelectedProject && ParsedBucket.Value.Project != *SelectedProject)
			{
				continue;
			}
			if (SelectedBuildType && ParsedBucket.Value.BuildType != *SelectedBuildType)
			{
				continue;
			}
			Platforms.AddUnique(ParsedBucket.Value.Platform);
		}
		ConvertToSharedPtrs(Platforms, PlatformList);
	}

	// Query builds
	if (TSharedPtr<FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get())
	{
		BuildGroups.Empty();
		PresentedBuildGroups.Reset();
		CheckedBuildGroups.Empty();

		if (NamespacesAndBuckets.IsEmpty() || !SelectedProject || !SelectedBuildType || !SelectedStream)
		{
			BuildListRefreshesInProgress.fetch_sub(1);
			ExecuteOnGameThread(UE_SOURCE_LOCATION, [WeakThis = TWeakPtr<SBuildSelectionBeta>(SharedThis(this))]
			{
				if (TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin())
				{
					This->PostViewFilterChange();
				}
			});
			return;
		}

		FString BucketRegex = FString::Printf(TEXT("%s\\.%s\\.%s\\..*"), **SelectedProject, **SelectedBuildType, **SelectedStream);
		FString BucketPrefix = FString::Printf(TEXT("%s.%s.%s."), **SelectedProject, **SelectedBuildType, **SelectedStream);

		TArray<FString> NamespacesToQuery;
		for (const FString& Namespace : Namespaces)
		{
			TArray<FString> BucketsInNamespace;
			NamespacesAndBuckets.MultiFind(Namespace, BucketsInNamespace);
			for (const FString& Bucket : BucketsInNamespace)
			{
				if (Bucket.StartsWith(BucketPrefix))
				{
					NamespacesToQuery.Add(Namespace);
					break;
				}
			}
		}

		TSharedPtr<FBuildListQueryState> PendingQueryState = MakeShared<FBuildListQueryState>();
		PendingQueryState->PendingQueries = NamespacesToQuery.Num();
		PendingQueryState->QueryState.SetNum(NamespacesToQuery.Num());
		uint32 QueryIndex = 0;

		++BuildRefreshGeneration;

		for (const FString& Namespace : NamespacesToQuery)
		{
			ServiceInstance->ListBuildsAcrossBuckets(Namespace, BucketRegex, FCbObject(),
				[WeakThis = TWeakPtr<SBuildSelectionBeta>(SharedThis(this)), QueryIndex, Namespace = FString(Namespace),
					ExpectedBuildRefreshGeneration = BuildRefreshGeneration.load(), PendingQueryState]
				(TIoStatusOr<FBuildServiceInstance::FListBuildsResult>&& Result) mutable
				{
					if (!Result.IsOk())
					{
						UE_LOGF(LogBuildSelection, Warning, "Failed to list builds for namespace '%ls': %ls", *Namespace, *Result.Status().ToString());
					}
					// Capture this query's status before ConsumeValueOrDie() (which resets it).
					const FIoStatus QueryStatus = Result.Status();
					FBuildServiceInstance::FListBuildsResult Data = Result.IsOk() ? Result.ConsumeValueOrDie() : FBuildServiceInstance::FListBuildsResult{};

					UE::BuildSelection::Internal::FBuildStateWithStatus& NewBuildState = PendingQueryState->QueryState[QueryIndex];
					NewBuildState.State.Namespace = MoveTemp(Namespace);
					NewBuildState.State.Results = MoveTemp(Data.BuildRecords);
					NewBuildState.Status = QueryStatus;

					if (--PendingQueryState->PendingQueries == 0)
					{
						// All queries complete. The widget is only touched on the game thread, where the weak pointer is pinned,
						// so it can neither be used after destruction nor be destroyed from this thread.
						// Surface the first failed namespace query (if any) in the footer.
						FText FailureMessage;
						for (const UE::BuildSelection::Internal::FBuildStateWithStatus& BuildState : PendingQueryState->QueryState)
						{
							if (!BuildState.Status.IsOk())
							{
								FailureMessage = FText::Format(LOCTEXT("BuildListFailed", "Failed to retrieve build list: {0}"), FText::FromString(BuildState.Status.ToString()));
								break;
							}
						}

						ExecuteOnGameThread(UE_SOURCE_LOCATION,
							[WeakThis, PendingQueryState, ExpectedBuildRefreshGeneration, FailureMessage = MoveTemp(FailureMessage)]() mutable
							{
								TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin();
								if (!This)
								{
									return;
								}
								if (ExpectedBuildRefreshGeneration == This->BuildRefreshGeneration)
								{
									// Expected generation is the current generation
									This->RegenerateBuildGroups(PendingQueryState->QueryState);
									This->BuildListFailureMessage = MoveTemp(FailureMessage);
									This->EnforceTargetedBuildActionOnGroup();
									This->PostViewFilterChange();
								}
								This->BuildListRefreshesInProgress.fetch_sub(1);
							});
					}
				});
			++QueryIndex;
		}

		if (NamespacesToQuery.IsEmpty())
		{
			BuildListRefreshesInProgress.fetch_sub(1);
		}
	}
	else
	{
		BuildListRefreshesInProgress.fetch_sub(1);
	}
}

void SBuildSelectionBeta::RegenerateBuildGroups(TArrayView<UE::BuildSelection::Internal::FBuildStateWithStatus> QueryStates)
{
	using namespace UE::Zen::Build;
	using namespace UE::BuildSelection::Internal;

	BuildGroups.Empty();
	PresentedBuildGroups.Reset();

	// Reset configuration tracking for this build set
	ArtifactConfigurationSet.Empty();
	ArtifactNameMap.Empty();

	auto MakeGroupKey = [](const FString& Namespace, const FString& CommitIdentifier, const FBuildServiceInstance::FBuildRecord& BuildRecord)
	{
		if (FCbFieldView BuildGroupField = BuildRecord.Metadata.FindIgnoreCase("buildgroup"); BuildGroupField.HasValue() && !BuildGroupField.HasError())
		{
			return FString(WriteToString<64>(Namespace, ".", BuildGroupField.AsString()));
		}
		if (FCbFieldView NameField = BuildRecord.Metadata.FindIgnoreCase("name"); NameField.HasValue() && !NameField.HasError())
		{
			FString CandidateKeyName = FString(WriteToString<64>(Namespace, ".", NameField.AsString()));
			// TODO: This name manipulation needs to be removed when the metadata is more consistent.
			int32 CLIndex = CandidateKeyName.Find(TEXT("-CL-"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
			if (CLIndex != INDEX_NONE)
			{
				int32 DashIndex = CandidateKeyName.Find(TEXT("-"), ESearchCase::IgnoreCase, ESearchDir::FromStart, CLIndex + 4);
				if (DashIndex != INDEX_NONE)
				{
					CandidateKeyName.LeftInline(DashIndex);
				}
				else
				{
					int32 DotIndex = CandidateKeyName.Find(TEXT("."), ESearchCase::IgnoreCase, ESearchDir::FromStart, CLIndex + 4);
					if (DotIndex != INDEX_NONE)
					{
						CandidateKeyName.LeftInline(DotIndex);
					}
				}
			}
			return CandidateKeyName;
		}
		if (!CommitIdentifier.IsEmpty())
		{
			return FString(WriteToString<64>(Namespace, ".", CommitIdentifier));
		}
		return FString(WriteToString<64>(BuildRecord.BuildId));
	};

	TMap<FString, FBuildSelectionBuildGroupPtr> KeyedGroups;
	for (FBuildStateWithStatus& BuildStateWithStatus : QueryStates)
	{
		FBuildState& BuildState = BuildStateWithStatus.State;
		for (FBuildServiceInstance::FBuildRecord& BuildRecord : BuildState.Results)
		{
			FString CommitIdentifier = BuildRecord.GetCommitIdentifier();
			FString GroupKey = MakeGroupKey(BuildState.Namespace, CommitIdentifier, BuildRecord);
			FBuildSelectionBuildGroupPtr& BuildGroup = KeyedGroups.FindOrAdd(GroupKey);
			if (!BuildGroup)
			{
				BuildGroup = MakeShared<SBuildSelection::FBuildGroup>();
			}

			FString ArtifactName;
			if (FCbFieldView NameView = BuildRecord.Metadata.FindIgnoreCase("name"); NameView.HasValue() && !NameView.HasError())
			{
				ArtifactName = FUTF8ToTCHAR(NameView.AsString());

				// TODO: This name manipulation needs to be removed when the metadata is more consistent.
				int32 TruncationIndex;
				int32 CLIndex = ArtifactName.Find(TEXT("-CL-"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
				if (CLIndex != INDEX_NONE)
				{
					ArtifactName.RightChopInline(CLIndex + 4);
					if (ArtifactName.FindChar(TCHAR('-'), TruncationIndex))
					{
						ArtifactName.RightChopInline(TruncationIndex + 1);
					}
				}
				if (ArtifactName.FindLastChar(TCHAR('.'), TruncationIndex))
				{
					ArtifactName.RightChopInline(TruncationIndex + 1);
				}
			}

			if (BuildGroup->DisplayName.IsEmpty())
			{
				FString Job;
				if (FCbFieldView JobField = BuildRecord.Metadata.FindIgnoreCase("job"); JobField.HasValue() && !JobField.HasError())
				{
					Job = FUTF8ToTCHAR(JobField.AsString());
				}

				FString Category;
				if (FCbFieldView TemplateIdField = BuildRecord.Metadata.FindIgnoreCase("hordeTemplateId"); TemplateIdField.HasValue() && !TemplateIdField.HasError())
				{
					Category = FUTF8ToTCHAR(TemplateIdField.AsString());
				}

				bool bIsPreflight = false;
				if (FCbFieldView IsPreflightField = BuildRecord.Metadata.FindIgnoreCase("ispreflight"); IsPreflightField.HasValue() && !IsPreflightField.HasError())
				{
					FString IsPreflightString;
					IsPreflightString = FUTF8ToTCHAR(IsPreflightField.AsString()).Get();
					bIsPreflight = IsPreflightString.ToBool();
				}

				FDateTime CreatedAt;
				if (FCbFieldView CreatedAtField = BuildRecord.Metadata.FindIgnoreCase("createdAt"); CreatedAtField.HasValue() && !CreatedAtField.HasError())
				{
					if (CreatedAtField.IsString())
					{
						FDateTime::ParseIso8601(FUTF8ToTCHAR(CreatedAtField.AsString()).Get(), CreatedAt);
					}
					else if (CreatedAtField.IsDateTime())
					{
						CreatedAt = CreatedAtField.AsDateTime();
					}
				}

				FString ItemName;
				FCbFieldView GroupNameView = BuildRecord.Metadata.FindIgnoreCase("buildgroup");
				if (!GroupNameView.HasValue())
				{
					GroupNameView = BuildRecord.Metadata.FindIgnoreCase("name");
				}
				if (GroupNameView.HasValue() && !GroupNameView.HasError())
				{
					// TODO: This name manipulation needs to be removed when the metadata is more consistent.
					ItemName = FUTF8ToTCHAR(GroupNameView.AsString());
				}
				else
				{
					ItemName = *WriteToString<64>(BuildRecord.BuildId);
				}

				BuildGroup->Namespace = BuildState.Namespace;
				BuildGroup->DisplayName = ItemName;
				BuildGroup->CommitIdentifier = CommitIdentifier;
				BuildGroup->Category = Category;
				BuildGroup->CreatedAt = CreatedAt;
				BuildGroup->Job = Job;
				BuildGroup->bIsPreflight = bIsPreflight;
			}

			TSet<FName> AllConfigurationNames;
			FString Configuration;
			if (FCbFieldView ConfigurationField = BuildRecord.Metadata.FindIgnoreCase("Configuration"); ConfigurationField.HasValue() && !ConfigurationField.HasError())
			{
				Configuration = FUTF8ToTCHAR(ConfigurationField.AsString());
			}

			if (Configuration.IsEmpty())
			{
				ArtifactNameMap.EmplaceUnique(TEXT("None"), ArtifactName);
			}
			else
			{
				TArray<FString> AllConfigurations;
				Configuration.ParseIntoArrayWS(AllConfigurations, TEXT("+"));
				for (const FString& IndividualConfiguration : AllConfigurations)
				{
					AllConfigurationNames.Add(FName(IndividualConfiguration));
					ArtifactConfigurationSet.Add(IndividualConfiguration);
					ArtifactNameMap.EmplaceUnique(IndividualConfiguration, ArtifactName);
				}
			}
			BuildGroup->NamedArtifacts.FindOrAdd(ArtifactName, { MoveTemp(AllConfigurationNames), MoveTemp(BuildRecord) });
		}
	}

	KeyedGroups.GenerateValueArray(BuildGroups);
	RefreshPresentedBuildGroups();
}

void SBuildSelectionBeta::RefreshPresentedBuildGroups()
{
	PresentedBuildGroups.Reset();
	for (const FBuildSelectionBuildGroupPtr& BuildGroup : BuildGroups)
	{
		if (DoesPassAllViewFilters(BuildGroup))
		{
			PresentedBuildGroups.Add(BuildGroup);
		}
	}

	if (BuildGroupSortMode == EColumnSortMode::None)
	{
		return;
	}

	// Sorting
	auto SortLambda = [this](const FBuildSelectionBuildGroupPtr& A, const FBuildSelectionBuildGroupPtr& B) -> bool
	{
		bool bResult = false;
		if (BuildGroupSortByColumn == FBetaBuildGroupIds::ColName)
		{
			bResult = (A->DisplayName < B->DisplayName);
		}
		else if (BuildGroupSortByColumn == FBetaBuildGroupIds::ColCommit)
		{
			bResult = (A->CommitIdentifier < B->CommitIdentifier);
		}
		else if (BuildGroupSortByColumn == FBetaBuildGroupIds::ColCategory)
		{
			bResult = (A->Category < B->Category);
		}
		else if (BuildGroupSortByColumn == FBetaBuildGroupIds::ColCreated)
		{
			bResult = (A->CreatedAt < B->CreatedAt);
		}

		return bResult;
	};

	if (BuildGroupSortMode == EColumnSortMode::Ascending)
	{
		PresentedBuildGroups.Sort(SortLambda);
	}
	else
	{
		PresentedBuildGroups.Sort([&SortLambda](const FBuildSelectionBuildGroupPtr& A, const FBuildSelectionBuildGroupPtr& B) { return SortLambda(B, A); });
	}
}

bool SBuildSelectionBeta::DoesPassAllViewFilters(FBuildSelectionBuildGroupPtr InItem) const
{
	using namespace UE::BuildSelection::Internal;

	// Checked or selected rows (including a targeted build) remain visible regardless of view filters
	if (CheckedBuildGroups.Contains(InItem) || (BuildGroupListView.IsValid() && BuildGroupListView->IsItemSelected(InItem)))
	{
		return true;
	}

	// Platform filtering
	for (const FString& ActivePlatformFilter : ActivePlatformFilters)
	{
		bool bHasPlatform = false;
		for (const TPair<FString, FArtifact>& NamedArtifact : InItem->NamedArtifacts)
		{
			if (NamedArtifact.Value.BuildRecord.BucketId.EndsWith(ActivePlatformFilter) &&
				NamedArtifact.Value.BuildRecord.BucketId.Len() > ActivePlatformFilter.Len() &&
				NamedArtifact.Value.BuildRecord.BucketId[NamedArtifact.Value.BuildRecord.BucketId.Len() - ActivePlatformFilter.Len() - 1] == TCHAR('.'))
			{
				bHasPlatform = true;
				break;
			}
		}
		if (!bHasPlatform)
		{
			return false;
		}
	}

	if (!bIncludePreflights && InItem->bIsPreflight)
	{
		return false;
	}

	if (SelectedTextFilter.IsEmpty())
	{
		return true;
	}

	if (InItem->Namespace.Contains(SelectedTextFilter) ||
		InItem->DisplayName.Contains(SelectedTextFilter) ||
		InItem->CommitIdentifier.Contains(SelectedTextFilter) ||
		InItem->Category.Contains(SelectedTextFilter) ||
		InItem->Job.Contains(SelectedTextFilter))
	{
		return true;
	}

	return false;
}

void SBuildSelectionBeta::PostViewFilterChange()
{
	RefreshPresentedBuildGroups();
	if (BuildGroupListView.IsValid())
	{
		BuildGroupListView->RequestListRefresh();
	}
	RefreshMergedArtifactPanel();
}

void SBuildSelectionBeta::ActOnBuildArtifact(SBuildSelection::EBuildArtifactAction Action, const UE::Zen::Build::FBuildReference& BuildReference, bool bRebuildListsFlag)
{
	if (Action == SBuildSelection::EBuildArtifactAction::None)
	{
		return;
	}

	UE::Zen::Build::FBuildListRetriever::FBucketInfo BucketInfo;
	if (!UE::Zen::Build::FBuildListRetriever::GetBucketInfo(BuildReference.Bucket, BucketInfo))
	{
		return;
	}
	if (!SelectedProject || *SelectedProject != BucketInfo.Project ||
		!SelectedBuildType || *SelectedBuildType != BucketInfo.BuildType ||
		!SelectedStream || *SelectedStream != BucketInfo.Stream)
	{
		ClearSelectedBuilds();
	}
	SelectedProject = MakeShared<FString>(BucketInfo.Project);
	SelectedBuildType = MakeShared<FString>(BucketInfo.BuildType);
	SelectedStream = MakeShared<FString>(BucketInfo.Stream);

	{
		FWriteScopeLock WriteLock(TargetedBuildIdLock);
		TargetedBuildIdAction = Action;
		TargetedBuildId = BuildReference.BuildId;
	}

	if (bRebuildListsFlag)
	{
		RebuildLists();
	}
	else
	{
		ExecuteOnGameThread(UE_SOURCE_LOCATION,
			[WeakThis = TWeakPtr<SBuildSelectionBeta>(SharedThis(this))]
			{
				if (TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin())
				{
					This->EnforceTargetedBuildActionOnGroup();
					This->RefreshPresentedBuildGroups();
				}
			});
	}
}

void SBuildSelectionBeta::Refresh(TUniqueFunction<void()> OnComplete)
{
	if (TSharedPtr<UE::Zen::Build::FBuildServiceInstance> ServiceInstance = BuildServiceInstance.Get())
	{
		// Async; on completion the OnRefreshNamespacesAndBucketsComplete delegate
		// (subscribed in Construct) re-triggers RebuildLists which rebuilds the
		// build groups, projects, streams, and platforms from the new state.
		// We chain through the per-call completion to flip bUserRefreshInFlight
		// back off, then invoke the caller-provided OnComplete.

		// Clear any prior failure messages as the new refresh begins, so the footer
		// shows "Loading..." while it's in flight rather than the stale failure text
		// from the previous attempt (these are only cleared on *completion* otherwise).
		NamespacesRefreshFailureMessage = FText();
		BuildListFailureMessage = FText();
		BuildPartNamesCache.Empty(); // Also discards empty entries cached from failed part lookups

		bUserRefreshInFlight.store(true, std::memory_order_relaxed);
		ServiceInstance->RefreshNamespacesAndBuckets(
			[WeakThis = TWeakPtr<SBuildSelectionBeta>(SharedThis(this)), OnComplete = MoveTemp(OnComplete)](const FIoStatus& /*Status*/) mutable
			{
				ExecuteOnGameThread(UE_SOURCE_LOCATION,
					[WeakThis, OnComplete = MoveTemp(OnComplete)]() mutable
					{
						if (TSharedPtr<SBuildSelectionBeta> This = WeakThis.Pin())
						{
							This->bUserRefreshInFlight.store(false, std::memory_order_relaxed);
						}
						if (OnComplete)
						{
							OnComplete();
						}
					});
			});
	}
	else if (OnComplete)
	{
		// No service to refresh against — fire the completion synchronously so
		// callers tracking in-flight state can clear it without waiting forever.
		OnComplete();
	}
}

void SBuildSelectionBeta::SetActive(bool bInActive)
{
	bIsActive = bInActive;
	if (bIsActive && bListsDirty)
	{
		RebuildLists();
	}
}

void SBuildSelectionBeta::ReloadPersistedSelections()
{
	using namespace UE::BuildSelection::Internal;

	// An explicit -Branch on the command line keeps precedence over the saved stream, as in Construct()
	FString CommandLineBranch;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-Branch"), CommandLineBranch))
	{
		if (FString PersistedBranch; ReadSetting(TEXT("Branch"), PersistedBranch) && !PersistedBranch.IsEmpty())
		{
			BranchName = MoveTemp(PersistedBranch);
			SelectedStream.Reset();
		}
	}
	SelectedProject.Reset();
	SelectedBuildType.Reset();
	ClearSelectedBuilds();
	RebuildLists();
}

bool SBuildSelectionBeta::IsRefreshing() const
{
	// A failed connection means the initial population will not run until the user reconnects, so it is not "still loading".
	const bool bInitialRefreshPending = !bHasCompletedInitialRefresh.load(std::memory_order_relaxed) && !HasConnectionFailure();
	return bInitialRefreshPending || bUserRefreshInFlight.load(std::memory_order_relaxed);
}

#undef LOCTEXT_NAMESPACE

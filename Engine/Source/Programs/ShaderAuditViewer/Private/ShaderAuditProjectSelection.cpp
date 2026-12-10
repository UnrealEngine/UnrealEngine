// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderAuditProjectSelection.h"

#include "DesktopPlatformModule.h"
#include "Dialog/SCustomDialog.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "IDesktopPlatform.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Misc/UProjectInfo.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ShaderAuditProjectSelection"

namespace UE::ShaderAudit
{
	FString SelectStartupProject(const TArray<FString>& Arguments, const TArray<FString>& Candidates, const FString& RememberedProject)
	{
		for (int32 Index = 1; Index < Arguments.Num(); ++Index)
		{
			if (!Arguments[Index].StartsWith(TEXT("-")) && Arguments[Index].EndsWith(TEXT(".uproject"), ESearchCase::IgnoreCase))
			{
				return Arguments[Index];
			}
		}
		// The remembered project is stored per user, so only restore it if it belongs to this workspace.
		for (const FString& Candidate : Candidates)
		{
			if (!RememberedProject.IsEmpty() && FPaths::IsSamePath(Candidate, RememberedProject))
			{
				return Candidate;
			}
		}
		return Candidates.Num() == 1 ? Candidates[0] : FString();
	}

	TArray<FString> BuildProjectArguments(const TArray<FString>& Arguments, const FString& Project, bool bSwitchProject)
	{
		TArray<FString> Result;
		if (Arguments.IsEmpty())
		{
			return Result;
		}
		Result.Add(Arguments[0]);
		if (!Project.IsEmpty())
		{
			Result.Add(Project);
		}
		for (int32 Index = 1; Index < Arguments.Num(); ++Index)
		{
			if ((!Arguments[Index].StartsWith(TEXT("-")) && Arguments[Index].EndsWith(TEXT(".uproject"), ESearchCase::IgnoreCase))
				|| (bSwitchProject && (Arguments[Index].StartsWith(TEXT("-shk="), ESearchCase::IgnoreCase)
					|| Arguments[Index].StartsWith(TEXT("-ProjectStore="), ESearchCase::IgnoreCase))))
			{
				continue;
			}
			Result.Add(Arguments[Index]);
		}
		return Result;
	}

	static bool IsDiscoverableProject(const FString& Path, const FString& EngineDirectory)
	{
		FString Normalized = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeFilename(Normalized);
		// Only folders under the workspace root count, so a root like C:/Programs/WS/ keeps its projects.
		FString UnderRoot = Normalized;
		FPaths::MakePathRelativeTo(UnderRoot, *FPaths::RootDir());
		UnderRoot.InsertAt(0, TEXT('/'));
		return !FPaths::IsUnderDirectory(Normalized, FPaths::ConvertRelativePathToFull(EngineDirectory))
			&& !UnderRoot.Contains(TEXT("/Programs/"), ESearchCase::IgnoreCase)
			&& !UnderRoot.Contains(TEXT("/Plugins/"), ESearchCase::IgnoreCase)
			&& !UnderRoot.Contains(TEXT("/Templates/"), ESearchCase::IgnoreCase);
	}

	TArray<FString> DiscoverStartupProjects()
	{
		FUProjectDictionary Dictionary(FPaths::RootDir());
		const FString EngineDirectory = FPaths::EngineDir();
		TArray<FString> Projects = Dictionary.GetProjectPaths();
		Projects.RemoveAll([&EngineDirectory](const FString& Path)
		{
			return !IsDiscoverableProject(Path, EngineDirectory) || !IFileManager::Get().FileExists(*Path);
		});
		Projects.Sort();
		return Projects;
	}

	FString ReadRememberedProject()
	{
		FString Project;
		FPlatformMisc::GetStoredValue(TEXT("Epic Games"), TEXT("Unreal Engine/Shader Audit"), TEXT("Project"), Project);
		return Project;
	}

	void RememberProject(const FString& Project)
	{
		FPlatformMisc::SetStoredValue(TEXT("Epic Games"), TEXT("Unreal Engine/Shader Audit"), TEXT("Project"), Project);
	}

	bool PickProjectAndRelaunch(const TArray<FString>& Candidates, const TArray<FString>& Arguments, bool bSwitchProject)
	{
		struct FPickerState
		{
			TArray<TSharedPtr<FString>> Projects;
			TSharedPtr<FString> Selected;
			TSharedPtr<SComboBox<TSharedPtr<FString>>> Combo;
			FText Error;
		};
		const TSharedRef<FPickerState> State = MakeShared<FPickerState>();
		for (const FString& Candidate : Candidates)
		{
			State->Projects.Add(MakeShared<FString>(Candidate));
		}
		for (;;)
		{
			SCustomDialog::FButton OpenButton(LOCTEXT("OpenProject", "Open and restart"));
			OpenButton.SetIsEnabled(TAttribute<bool>::CreateLambda([State]()
			{
				return State->Selected.IsValid();
			}));
			const TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
				.Title(LOCTEXT("SelectProject", "Select a project"))
				.UseScrollBox(false)
				.Content()
				[
					SNew(SBox).WidthOverride(650.f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().Padding(8.f)
						[
							SNew(STextBlock).Text(bSwitchProject
							? LOCTEXT("SwitchProjectExplanation", "Select a project to load its settings. Open sessions will close and the viewer will restart.")
							: LOCTEXT("ProjectExplanation", "Select a project to load its settings. The viewer will restart."))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(8.f)
						[
							SAssignNew(State->Combo, SComboBox<TSharedPtr<FString>>)
							.OptionsSource(&State->Projects)
							.InitiallySelectedItem(State->Selected)
							.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item)
							{
								return SNew(STextBlock).Text(FText::FromString(*Item));
							})
							.OnSelectionChanged_Lambda([State](TSharedPtr<FString> Item, ESelectInfo::Type)
							{
								State->Selected = Item;
							})
							[
								SNew(STextBlock).Text_Lambda([State]()
								{
									return State->Selected ? FText::FromString(*State->Selected) : LOCTEXT("ChooseProject", "Choose a project...");
								})
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(8.f)
						[
							SNew(SButton).Text(LOCTEXT("BrowseProject", "Browse..."))
							.OnClicked_Lambda([State]()
							{
								TArray<FString> Files;
								IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
								if (Desktop && Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr), TEXT("Select Project"), FPaths::RootDir(), TEXT(""), TEXT("Unreal Projects (*.uproject)|*.uproject"), EFileDialogFlags::None, Files) && !Files.IsEmpty())
								{
									State->Selected = MakeShared<FString>(Files[0]);
									State->Projects.Add(State->Selected);
									State->Combo->RefreshOptions();
									State->Combo->SetSelectedItem(State->Selected);
								}
								return FReply::Handled();
							})
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(8.f)
						[
							SNew(STextBlock).Text(State->Error)
						]
					]
				]
				.Buttons({ OpenButton, SCustomDialog::FButton(LOCTEXT("CancelProject", "Cancel")) });
			// The modal loop keeps running through an exit request (Quit from the menu or Dock, SIGTERM), so close the picker.
			const FDelegateHandle ExitHandle = FSlateApplication::Get().GetOnModalLoopTickEvent().AddLambda([Dialog](float)
			{
				if (IsEngineExitRequested())
				{
					Dialog->RequestDestroyWindow();
				}
			});
			const int32 Choice = Dialog->ShowModal();
			FSlateApplication::Get().GetOnModalLoopTickEvent().Remove(ExitHandle);
			State->Combo.Reset();
			if (Choice != 0 || !State->Selected)
			{
				return false;
			}
			const FString Project = FPaths::ConvertRelativePathToFull(*State->Selected);
			if (!IFileManager::Get().FileExists(*Project))
			{
				State->Error = LOCTEXT("MissingProject", "The project file no longer exists.");
				continue;
			}
			TArray<FString> RelaunchArguments = BuildProjectArguments(Arguments, Project, bSwitchProject);
			TArray<TCHAR*> Pointers;
			for (FString& Argument : RelaunchArguments)
			{
				Pointers.Add(Argument.GetCharArray().GetData());
			}
			const FString CommandLine = FCommandLine::BuildFromArgV(TEXT(""), Pointers.Num(), Pointers.GetData(), TEXT(""));
			FProcHandle Process = FPlatformProcess::CreateProc(FPlatformProcess::ExecutablePath(), *CommandLine, true, false, false, nullptr, 0, nullptr, nullptr);
			if (!Process.IsValid())
			{
				State->Error = LOCTEXT("ProjectLaunchFailed", "Could not restart the viewer. Try again.");
				continue;
			}
			// Only releases our handle; the new process keeps running and remembers its project at startup.
			FPlatformProcess::CloseProc(Process);
			return true;
		}
	}
}

#undef LOCTEXT_NAMESPACE

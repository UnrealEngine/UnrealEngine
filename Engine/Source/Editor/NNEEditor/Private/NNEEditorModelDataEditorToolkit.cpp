// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NNEEditorModelDataEditorToolkit.h"

#include "Kismet/KismetSystemLibrary.h"
#include "Modules/ModuleManager.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntime.h"
#include "PropertyEditorModule.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"


namespace UE::NNEEditor::Private
{
	template<class ElementT>
	static void AppendUnique(TArray<ElementT>& InOutDest, const TArrayView<const ElementT>& InSource)
	{
		for (const ElementT& Element : InSource)
		{
			InOutDest.AddUnique(Element);
		}
	}

	static TSharedRef<SHorizontalBox> MakePlatformRow(
		TSharedPtr<FMultiCheckBoxPlatforms> CheckBoxes,
		const FText& DisplayName,
		int ButtonIndex,
		const FSlateBrush* Icon)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
			+
			SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(5.0f, 0.0f))
			[
				SNew(SCheckBox)
					.IsChecked(CheckBoxes.ToSharedRef(), &FMultiCheckBoxPlatforms::GetCheckBoxState, ButtonIndex)
					.OnCheckStateChanged(CheckBoxes.ToSharedRef(), &FMultiCheckBoxPlatforms::SetCheckBoxState, ButtonIndex)
					.ToolTipText(FText::FromString(TEXT("Enables cooking and usage for this platform.")))
			];
		if (Icon)
		{
			Row->AddSlot()
				.AutoWidth()
				.Padding(FMargin(5.0f, 2.0f))
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
						.WidthOverride(20.f)
						.HeightOverride(20.f)
						[
							SNew(SImage)
								.Image(Icon)
						]
				];
		}
		Row->AddSlot()
			.AutoWidth()
			.Padding(FMargin(5.0f, 0.0f))
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
					.Text(DisplayName)
			];
		return Row;
	}

	void FModelDataEditorToolkit::InitEditor(const TArray<UNNEModelData*>& InModels)
	{
#define LOCTEXT_NAMESPACE "SProjectTargetPlatformSettings"
			static const FText AllPlatformsText = LOCTEXT("AllPlatforms", "All Platforms");
#undef LOCTEXT_NAMESPACE

		checkf(InModels.Num() > 0, TEXT("FModelDataEditorToolkit require at least one item in InModels"))
		Models = InModels;
		TArray<FString> AllRuntimeNames = UE::NNE::GetAllRuntimeNames();
		//A runtime could possibly be in the target list in any of the models but not be registered to the editor
		for (UNNEModelData* Model : Models)
		{
			AppendUnique(AllRuntimeNames, Model->GetTargetRuntimes());
		}
		AllRuntimeNames.Sort();
		RuntimeCheckBoxes = MakeShared<FMultiCheckBoxRuntimes>(Models, AllRuntimeNames);
		FDetailsViewArgs DetailsViewArgs{};
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bHideSelectionTip = true;
		DetailsViewArgs.bShowObjectLabel = true;
		DetailsViewArgs.bShowSectionSelector = false;
		DetailsViewArgs.bCustomNameAreaLocation = true;
		DetailsViewArgs.bShowHeaders = false;
		Runtimes.Reset(AllRuntimeNames.Num());
		TArray<FString> AllPlatformNames;
		for (const FName& PlatformName : FDataDrivenPlatformInfoRegistry::GetSortedPlatformNames(EPlatformInfoType::TruePlatformsOnly))
		{
			AllPlatformNames.Add(PlatformName.ToString());
		}

		for(const FString& RuntimeName : AllRuntimeNames)
		{
			TWeakInterfacePtr<INNERuntime> Runtime = NNE::GetRuntime(RuntimeName);
			TConstArrayView<FString> SupportedPlatforms;
			if (Runtime.IsValid())
			{
				SupportedPlatforms = Runtime->GetSupportedPlatforms();
				if (SupportedPlatforms.IsEmpty())
				{
					SupportedPlatforms = AllPlatformNames;
				}
			}
			TArray<FGuid> AllPlatformGuids;
			for (const FString& PlatformName : SupportedPlatforms)
			{
				const FDataDrivenPlatformInfo& PlatformInfo = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(PlatformName);
				if (PlatformInfo.GlobalIdentifier.IsValid())
				{
					AllPlatformGuids.Add(PlatformInfo.GlobalIdentifier);
				}
			}
			// A platform could potentially be in the target list in any of the models but be no longer supported.
			// In that case we still want to display this to the user
			for (UNNEModelData* Model : Models)
			{
				AppendUnique(AllPlatformGuids, Model->GetTargetPlatforms(RuntimeName));
			}
			AllPlatformGuids.Sort([](const FGuid& A, const FGuid& B)
				{
					const FName& AName = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(A).IniPlatformName;
					const FName& BName = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(B).IniPlatformName;
					if (!AName.IsNone() && !BName.IsNone())
					{
						return AName.Compare(BName) < 0;
					}
					if (AName.IsNone() && BName.IsNone())
					{
						return A < B;
					}
					return !AName.IsNone();
				});

			TSharedPtr<FMultiCheckBoxPlatforms> CurrentPlatformCheckBoxes = MakeShared<FMultiCheckBoxPlatforms>(Models, AllPlatformGuids, RuntimeName);
			PlatformCheckBoxes.Add(CurrentPlatformCheckBoxes);

			TSharedRef<SUniformWrapPanel> PlatformsListBox = SNew(SUniformWrapPanel);
			for (int32 PlatformIndex = 0; PlatformIndex < AllPlatformGuids.Num(); PlatformIndex++)
			{
				const FGuid& PlatformGuid = AllPlatformGuids[PlatformIndex];
				const FDataDrivenPlatformInfo& PlatformInfo = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(PlatformGuid);
				const FString PlatformName = PlatformInfo.IniPlatformName.IsNone() ? TEXT("Unknown") : PlatformInfo.IniPlatformName.ToString();
				const FText DisplayName = FText::FromString(PlatformName);
				const FSlateBrush* Icon = PlatformInfo.IniPlatformName.IsNone() ? nullptr : FAppStyle::GetBrush(PlatformInfo.GetIconStyleName(EPlatformIconSize::Normal));
				PlatformsListBox->AddSlot()[ MakePlatformRow(CurrentPlatformCheckBoxes, DisplayName, PlatformIndex, Icon) ];
			}

			TSharedRef<SHorizontalBox> AllPlatformsRow = MakePlatformRow(CurrentPlatformCheckBoxes, AllPlatformsText, FMultiCheckBoxPlatforms::AllCheckBoxIndex, FAppStyle::GetBrush("Launcher.Platform.AllPlatforms"));
			AllPlatformsRow->AddSlot()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString("No platform selected. Please select at least one platform for each model."))
						.ColorAndOpacity(FSlateColor(EStyleColor::AccentRed))
						.Visibility(CurrentPlatformCheckBoxes.ToSharedRef(), &FMultiCheckBoxPlatforms::GetEmptyErrorMessageVisibility)
						.Font(FAppStyle::GetFontStyle("PropertyWindow.BoldFont"))
				];

			TSharedRef<SVerticalBox> TargetPlatformView =
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBorder)
						.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
						.Padding(5.0f)
						[
							SNew(SVerticalBox)

								+ SVerticalBox::Slot()
								.AutoHeight()
								[
									AllPlatformsRow
								]
								+ SVerticalBox::Slot()
								.AutoHeight()
								.Padding(FMargin(0.0f, 1.0f))
								[
									SNew(SSeparator)
								]

								+ SVerticalBox::Slot()
								.AutoHeight()
								[
									PlatformsListBox
								]
						]
				];

			TSharedRef<IDetailsView> View = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(DetailsViewArgs);
			View->OnFinishedChangingProperties().AddRaw(this, &FModelDataEditorToolkit::OnRuntimePropertyChanged);
			View->SetVisibility(TAttribute<EVisibility>::CreateRaw(this, &FModelDataEditorToolkit::GetDetailsVisibility, Runtimes.Num()));

			Runtimes.Emplace(RuntimeName, TargetPlatformView, View);
		}
		ReloadSettings();
		PostUndoRedoHandle = FEditorDelegates::PostUndoRedo.AddLambda([this](TConstArrayView<UObject*> Objects)
		{
			ReloadSettings();
		});

		const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("NNEModelDataEditorLayout")
			->AddArea
			(
				FTabManager::NewPrimaryArea()->SetOrientation(Orient_Vertical)
				->Split
				(
					FTabManager::NewStack()
					->SetSizeCoefficient(0.8f)
					->AddTab(TEXT("NNEModelDataTab"), ETabState::OpenedTab)
				)
			);
		TArray<UObject*> UObjectModels;
		for (UNNEModelData* Model : Models)
		{
			UObjectModels.Add(Model);
		}
		FAssetEditorToolkit::InitAssetEditor(EToolkitMode::Standalone, {}, TEXT("NNEModelDataEditor"), Layout, true, true, UObjectModels);
	}

	void FModelDataEditorToolkit::RegisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
	{
		FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

		WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(INVTEXT("NNE Model Data Editor"));

		InTabManager->RegisterTabSpawner("NNEModelDataTab", FOnSpawnTab::CreateRaw(this, &FModelDataEditorToolkit::SpawnTab))
			.SetDisplayName(INVTEXT("NNE Model Data"))
			.SetGroup(WorkspaceMenuCategory.ToSharedRef());
	}

	void FModelDataEditorToolkit::UnregisterTabSpawners(const TSharedRef<class FTabManager>& InTabManager)
	{
		FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
		InTabManager->UnregisterTabSpawner("NNEModelDataTab");
	}

	FText FModelDataEditorToolkit::GetToolkitName() const
	{
		check(Models.Num() > 0);
		if (Models.Num() == 1)
		{
			return GetLabelForObject(Models[0]);
		}
		return INVTEXT("Multiple NNE Models");
	}

	#define LOCTEXT_NAMESPACE "AssetEditorToolkit"
	FText FModelDataEditorToolkit::GetToolkitToolTipText() const
	{
		check(Models.Num() > 0);
		if (Models.Num() == 1)
		{
			return GetToolTipTextForObject(Models[0]);
		}
		FString ToolTipString;
		ToolTipString += LOCTEXT("ToolTipAssetLabel", "Asset").ToString();
		ToolTipString += TEXT(":\n");
		
		for (const UNNEModelData* Model : Models)
		{
			ToolTipString += TEXT("- ");
			ToolTipString += Model->GetName();
			ToolTipString += TEXT("\n");
		}
		ToolTipString.TrimEndInline();
		return FText::FromString(ToolTipString);
	}
	#undef LOCTEXT_NAMESPACE

	void FModelDataEditorToolkit::OnClose()
	{
		RuntimeCheckBoxes.Reset();
		PlatformCheckBoxes.Reset();
		ClearSettings();
		FEditorDelegates::PostUndoRedo.Remove(PostUndoRedoHandle);
	}

	TSharedRef<SDockTab> FModelDataEditorToolkit::SpawnTab(const FSpawnTabArgs&)
	{
		TSharedPtr<SVerticalBox> ScrollContent;
		TSharedRef<SDockTab> Result = SNew(SDockTab)
			[
				SNew(SVerticalBox)
					+
					SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.0, 20.0, 4.0, 4.0)
					[
						SNew(SHorizontalBox)
							+
							SHorizontalBox::Slot()
							.AutoWidth()
							.Padding(0, 0, 15, 0)
							[
								SNew(STextBlock).Text(FText::FromString("Runtimes"))
									.TextStyle(FAppStyle::Get(), "DetailsView.CategoryTextStyle")
									.TransformPolicy(ETextTransformPolicy::ToUpper)
							]
							+
							SHorizontalBox::Slot()
							.VAlign(VAlign_Center)
							
							[
								SNew(STextBlock).Text(FText::FromString("No runtime selected. Please select at least one runtime for each model."))
									.ColorAndOpacity(FSlateColor(EStyleColor::AccentRed))
									.Visibility(RuntimeCheckBoxes.ToSharedRef(), &FMultiCheckBoxRuntimes::GetEmptyErrorMessageVisibility)
									.Font(FAppStyle::GetFontStyle("PropertyWindow.BoldFont"))
							]
					]
					+
					SVerticalBox::Slot()
					.FillHeight(1.0)
					[
						SNew(SScrollBox)
						+
						SScrollBox::Slot()
						[
							SAssignNew(ScrollContent, SVerticalBox)
							+
							SVerticalBox::Slot()
							.AutoHeight()
							.Padding(25, 0, 0, 0)
							[
								SNew(SCheckBox)
									.IsChecked(RuntimeCheckBoxes.ToSharedRef(), &FMultiCheckBoxRuntimes::GetCheckBoxState, FMultiCheckBoxRuntimes::AllCheckBoxIndex)
									.OnCheckStateChanged(RuntimeCheckBoxes.ToSharedRef(), &FMultiCheckBoxRuntimes::SetCheckBoxState, FMultiCheckBoxRuntimes::AllCheckBoxIndex)
									.ToolTipText(FText::FromString(TEXT("Enables all current and future runtimes")))
									[
										SNew(STextBlock)
											.Text(FText::FromString(TEXT("All")))
											.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
											.Margin(FMargin(4, 0))

									]
							]
						]
					]
			];
		for (int RuntimeIndex = 0; RuntimeIndex < Runtimes.Num(); RuntimeIndex++)
		{
			const FRuntimeArea& Runtime = Runtimes[RuntimeIndex];
			ScrollContent->AddSlot()
				.AutoHeight()
				.Padding(4.0)
				[
					SNew(SExpandableArea)
						.InitiallyCollapsed(true)
						.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
						.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
						.HeaderPadding(FMargin(2.f, 5.f))
						.Padding(FMargin(15.f, 1.f, 0.f, 0.f))
						.HeaderContent()
						[
							SNew(SHorizontalBox)
							+
								SHorizontalBox::Slot()
								.AutoWidth()
								.Padding(0, 0, 5, 0)
								[
									SNew(SCheckBox)
										.IsChecked(RuntimeCheckBoxes.ToSharedRef(), &FMultiCheckBoxRuntimes::GetCheckBoxState, RuntimeIndex)
										.OnCheckStateChanged(RuntimeCheckBoxes.ToSharedRef(), &FMultiCheckBoxRuntimes::SetCheckBoxState, RuntimeIndex)
										.ToolTipText(FText::FromString(TEXT("Enables cooking and usage of this runtime.")))
								]
								+
								SHorizontalBox::Slot()
								.AutoWidth()
								.Padding(0, 0, 10, 0)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
										.Text(FText::FromString(Runtime.Name))
										.Font(FCoreStyle::Get().GetFontStyle("ExpandableArea.TitleFont"))
								]
								+
								SHorizontalBox::Slot()
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
										.Text(this, &FModelDataEditorToolkit::GetAreaErrorMessageText, RuntimeIndex)
										.ColorAndOpacity(FSlateColor(EStyleColor::AccentRed))
										.Font(FCoreStyle::Get().GetFontStyle("ExpandableArea.TitleFont"))
								]
						]
						.BodyContent()
						[
							SNew(SVerticalBox)
								+
								SVerticalBox::Slot()
								.Padding(0, 10, 10, 10)
								.AutoHeight()
								[
									Runtime.TargetPlatformsView
								]
								+
								SVerticalBox::Slot()
								.AutoHeight()
								.Padding(0, 0, 10, 10)
								[
									Runtime.DetailsView
								]
						]
				];
		}
		return Result;
	}

	void FModelDataEditorToolkit::ReloadSettings()
	{
		using EStatus = UNNEModelData::EGetRuntimeSettingsStatus;

		ClearSettings();
		for (FRuntimeArea& Runtime : Runtimes)
		{
			TArray<UObject*> AllSettings;
			Runtime.IsVisible = true;
			for (int32 ModelIndex = 0; ModelIndex < Models.Num(); ModelIndex++)
			{
				const UNNEModelData* Model = Models[ModelIndex];
				UObject* Settings;
				EStatus Status = Model->GetRuntimeSettings(Runtime.Name, Settings);
				if (Status != EStatus::Success)
				{
					Runtime.IsVisible = false;
					switch (Status)
					{
						case EStatus::RuntimeNotFound:
							Runtime.ErrorMessage = INVTEXT("Runtime not loaded. As a result some settings might be missing.");
							break;
						case EStatus::RuntimeUnsupported:
							break;
						case EStatus::InvalidCustomVersion:
							Runtime.ErrorMessage = INVTEXT("Error: Invalid custom version. Please try to delete and reimport the model.");
							break;
						case EStatus::NewerCustomVersion:
							Runtime.ErrorMessage = INVTEXT("Error: Asset was saved with a newer custom version than the current. Please open it with a newer engine version.");
							break;
						case EStatus::SerializationError:
							Runtime.ErrorMessage = INVTEXT("Error: Serialization failed. Please try to delete and reimport the model.");
							break;
						default:
							checkNoEntry();
							break;
					}
					break;
				}
				Settings->AddToRoot();
				AllSettings.Add(Settings);
				const FSettingsIndex SettingsIndex(Runtime.Name, ModelIndex, Settings);
				SettingsIDToIndex.Add(Settings->GetUniqueID(), SettingsIndex);
			}
			Runtime.DetailsView->SetObjects(AllSettings);
		}
	}

	void FModelDataEditorToolkit::ClearSettings()
	{
		for (const auto& Element : SettingsIDToIndex)
		{
			Element.Value.Settings->RemoveFromRoot();
		}
		SettingsIDToIndex.Reset();
	}

	void FModelDataEditorToolkit::OnRuntimePropertyChanged(const FPropertyChangedEvent& Property) const
	{
		const FString TransactionDescription = TEXT("Edit ") + Property.GetPropertyName().ToString();
		UKismetSystemLibrary::BeginTransaction(TEXT("NNE Model Data"), FText::FromString(*TransactionDescription), nullptr);
		for (int Index = 0; Index < Property.GetNumObjectsBeingEdited(); Index++)
		{
			const uint32 SettingsID = Property.GetObjectBeingEdited(Index)->GetUniqueID();
			check(SettingsIDToIndex.Contains(SettingsID));
			const FSettingsIndex& SettingsIndex = SettingsIDToIndex[SettingsID];
			UNNEModelData* Model = Models[SettingsIndex.ModelIndex];

			UKismetSystemLibrary::TransactObject(Model);
			Model->SetRuntimeSettings(SettingsIndex.RuntimeName, *SettingsIndex.Settings);
		}
		UKismetSystemLibrary::EndTransaction();
	}

	EVisibility FModelDataEditorToolkit::GetDetailsVisibility(const int RuntimeIndex) const
	{
		const FRuntimeArea& Runtime = Runtimes[RuntimeIndex];
		return Runtime.IsVisible ? EVisibility::Visible : EVisibility::Collapsed;
	}

	FText FModelDataEditorToolkit::GetAreaErrorMessageText(const int RuntimeIndex) const
	{
		const FRuntimeArea& Runtime = Runtimes[RuntimeIndex];
		if (!Runtime.IsVisible)
		{
			return Runtime.ErrorMessage;
		}
		return INVTEXT("");
	}

	template<class ElementT>
	ElementT FMultiCheckBoxBase<ElementT>::GetCurrentElement(int ButtonIndex) const
	{
		if (ButtonIndex == AllCheckBoxIndex)
		{
			return {};
		}
		check(ButtonIndex >= 0);
		return AllElements[ButtonIndex];
	}

	template<class ElementT>
	EVisibility FMultiCheckBoxBase<ElementT>::GetEmptyErrorMessageVisibility() const
	{
		return EmptySelection->ModelIndices.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
	}

	template<class ElementT>
	ECheckBoxState FMultiCheckBoxBase<ElementT>::GetCheckBoxState(const int ButtonIndex) const
	{
		bool bAllChecked = true;
		bool bAllUnchecked = true;
		for (int ModelIndex = 0; ModelIndex < Models.Num(); ModelIndex++)
		{
			UNNEModelData* Model = Models[ModelIndex];

			const ElementT& CurrentElement = GetCurrentElement(ButtonIndex);
			const TConstArrayView<ElementT> SelectedElements = GetSelectedElements(Model);
			const bool bIsEmptySelection = EmptySelection->ModelIndices.Contains(ModelIndex);
			const bool bIsElementSelected = SelectedElements.IsEmpty() || SelectedElements.Contains(CurrentElement);
			const bool bIsButtonChecked = bIsElementSelected && !bIsEmptySelection;
			bAllChecked &= bIsButtonChecked;
			bAllUnchecked &= !bIsButtonChecked;
		}
		const ECheckBoxState State = bAllChecked ? ECheckBoxState::Checked :
									 bAllUnchecked ? ECheckBoxState::Unchecked :
									 /*else*/        ECheckBoxState::Undetermined;
		return State;
	}

	template<class ElementT>
	void FMultiCheckBoxBase<ElementT>::SetCheckBoxState(const ECheckBoxState NewState, const int ButtonIndex)
	{
		// Determining the next check box state based on the current one.
		// Normally the rule is that if the state is in Undetermined the check box gets unchecked.
		// In our case however this causes the All button to be unchecked (if it isn't already). 
		// Since this is unexpected and not an operation that can simply be reverted by clicking on the button again
		// we favor checking the check box in this case.
		const ECheckBoxState OldState = GetCheckBoxState(ButtonIndex);
		const ECheckBoxState OldAllState = GetCheckBoxState(AllCheckBoxIndex);
		const bool bFavorSelection = ButtonIndex != AllCheckBoxIndex && OldAllState != ECheckBoxState::Unchecked;
		const bool bSelectButton = bFavorSelection ? OldState != ECheckBoxState::Checked : OldState == ECheckBoxState::Unchecked;

		const FString TransactionDescription = GetTransactionDescription(ButtonIndex, bSelectButton);
		UKismetSystemLibrary::BeginTransaction(TEXT("NNE Model Data"), FText::FromString(*TransactionDescription), nullptr);
		for (int ModelIndex = 0; ModelIndex < Models.Num(); ModelIndex++)
		{
			UNNEModelData* Model = Models[ModelIndex];
			const ElementT& CurrentElement = GetCurrentElement(ButtonIndex);
			const TConstArrayView<ElementT> SelectedElements = GetSelectedElements(Model);
			const bool bIsEmptySelection = EmptySelection->ModelIndices.Contains(ModelIndex);
			const bool bIsElementSelected = SelectedElements.IsEmpty() || SelectedElements.Contains(CurrentElement);
			const bool bIsButtonChecked = bIsElementSelected && !bIsEmptySelection;
			if (bSelectButton == bIsButtonChecked)
			{
				continue;
			}
			if (bSelectButton && bIsEmptySelection)
			{
				UKismetSystemLibrary::TransactObject(EmptySelection.Get());
				EmptySelection->ModelIndices.Remove(ModelIndex);
			}
			TArray<ElementT> NewElements;
			// All check box was pressed
			if (ButtonIndex == AllCheckBoxIndex)
			{
				if (!bSelectButton)
				{
					NewElements = AllElements;
				}
			}
			else
			{
				if (bSelectButton)
				{
					if (!bIsEmptySelection)
					{
						NewElements = SelectedElements;
					}
					NewElements.Add(CurrentElement);
				}
				else
				{
					NewElements = SelectedElements.IsEmpty() ? AllElements : SelectedElements;
					if (NewElements.Num() > 1)
					{
						NewElements.Remove(CurrentElement);
					}
					else
					{
						UKismetSystemLibrary::TransactObject(EmptySelection.Get());
						EmptySelection->ModelIndices.Add(ModelIndex);
					}
				}
			}
			if (NewElements != SelectedElements)
			{
				UKismetSystemLibrary::TransactObject(Model);
				SetSelectedElements(Model, NewElements);
			}
		}
		UKismetSystemLibrary::EndTransaction();
	}

	FString FMultiCheckBoxRuntimes::GetTransactionDescription(int ButtonIndex, bool bButtonSelected) const
	{
		FString TransactionDescription = bButtonSelected ? TEXT("Add ") : TEXT("Remove ");
		TransactionDescription += ButtonIndex == AllCheckBoxIndex ? TEXT("All") : AllElements[ButtonIndex];
		return TransactionDescription;
	}

	TConstArrayView<FString> FMultiCheckBoxRuntimes::GetSelectedElements(UNNEModelData* Model) const
	{
		return Model->GetTargetRuntimes();
	}

	void FMultiCheckBoxRuntimes::SetSelectedElements(UNNEModelData* Model, TConstArrayView<FString> Elements) const
	{
		Model->SetTargetRuntimes(Elements);
	}

	FString FMultiCheckBoxPlatforms::GetTransactionDescription(int ButtonIndex, bool bButtonSelected) const
	{
		FString PlatformName;
		if (ButtonIndex == AllCheckBoxIndex)
		{
			PlatformName = TEXT("all platforms");
		}
		else
		{
			const FName& IniName = FDataDrivenPlatformInfoRegistry::GetPlatformInfo(AllElements[ButtonIndex]).IniPlatformName;
			PlatformName = IniName.IsNone() ? TEXT("an unknown platform") : IniName.ToString();
		}
		const FString TransactionDescription = FString::Printf(TEXT("%s %s on %s"),
			bButtonSelected ? TEXT("Enable") : TEXT("Disable"), *PlatformName, *RuntimeName);
		return TransactionDescription;
	}

	TConstArrayView<FGuid> FMultiCheckBoxPlatforms::GetSelectedElements(UNNEModelData* Model) const
	{
		return Model->GetTargetPlatforms(RuntimeName);
	}

	void FMultiCheckBoxPlatforms::SetSelectedElements(UNNEModelData* Model, TConstArrayView<FGuid> Elements) const
	{
		Model->SetTargetPlatforms(RuntimeName, Elements);
	}

} // UE::NNEEditor::Private

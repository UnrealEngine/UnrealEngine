// Copyright Epic Games, Inc. All Rights Reserved.

#include "SCompositeEditorPanel.h"

#include "CompositeActor.h"
#include "CompositeEditorStyle.h"
#include "Customizations/CompositeCustomizationHelpers.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailCustomization.h"
#include "LevelEditor.h"
#include "SCompositePanelLayerTree.h"
#include "SCompositePassTreePanel.h"
#include "ScopedTransaction.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"
#include "Customizations/CompositeLayerPassesCustomization.h"
#include "Customizations/CompositeLayerPlanarReflectionCustomization.h"
#include "Customizations/CompositeLayerPlateCustomization.h"
#include "Customizations/CompositeLayerSceneCaptureCustomization.h"
#include "Customizations/CompositeLayerShadowReflectionCustomization.h"
#include "Customizations/CompositeLayerSingleLightShadowCustomization.h"
#include "Sequencer/CompositeDetailKeyframeHandler.h"
#include "Layers/CompositeLayerMainRender.h"
#include "Layers/CompositeLayerPlanarReflection.h"
#include "Layers/CompositeLayerPlate.h"
#include "Layers/CompositeLayerProcessing.h"
#include "Layers/CompositeLayerSceneCapture.h"
#include "Layers/CompositeLayerShadowReflection.h"
#include "Layers/CompositeLayerSingleLightShadow.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"

#define LOCTEXT_NAMESPACE "SCompositeEditorPanel"

namespace CompositingEditorPanel
{
	static const FName CompositeEditorTabName = "CompositeEditorTab";

	TSharedRef<SDockTab> CreateTab(const FSpawnTabArgs& InArgs)
	{
		return SNew(SDockTab)
			.Label(LOCTEXT("PanelTabLabel", "Composure"))
			.TabRole(ETabRole::PanelTab)
			[
				SNew(SCompositeEditorPanel)
			];
	}
}

class FCompositeActorPanelDetailCustomization : public IDetailCustomization
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
	{
		DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
		
		// Hide all categories besides the Composite category
		static const FName CompositeCategoryName = "Composite";
		
		TArray<FName> CategoryNames;
		DetailBuilder.GetCategoryNames(CategoryNames);

		for (const FName& CategoryName : CategoryNames)
		{
			if (CategoryName == CompositeCategoryName)
			{
				continue;
			}
			
			DetailBuilder.HideCategory(CategoryName);
		}

		// TransformCommon is a custom category that doesn't get returned by GetCategoryNames that also needs to be hidden
		DetailBuilder.HideCategory(TEXT("TransformCommon"));

		IDetailCategoryBuilder& CompositeCategory = DetailBuilder.EditCategory(CompositeCategoryName, LOCTEXT("CompositeActorCategoryName", "Composite Actor"));

		CompositeCategory.AddCustomRow(LOCTEXT("CompositeActorNameFilterText", "Name"))
			.NameContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("CompositeActorNameProperty", "Name"))
				.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
			]
			.ValueContent()
			[
				SNew(SEditableTextBox)
				.Text_Lambda([this]
				{
					if (ObjectsBeingCustomized.Num() == 1 && ObjectsBeingCustomized[0].IsValid() && ObjectsBeingCustomized[0]->IsA<AActor>())
					{
						return FText::FromString(Cast<AActor>(ObjectsBeingCustomized[0])->GetActorLabel());
					}
					if (ObjectsBeingCustomized.Num() > 1)
					{
						return LOCTEXT("MultipleValuesLabel", "Multiple Values");
					}

					return FText::GetEmpty();
				})
				.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type InCommitType)
				{
					if (ObjectsBeingCustomized.Num() == 1 && ObjectsBeingCustomized[0].IsValid() && ObjectsBeingCustomized[0]->IsA<AActor>())
					{
						FScopedTransaction RenameActorTransaction(LOCTEXT("RenameActorTransaction", "Rename Composite Actor"));
						FActorLabelUtilities::RenameExistingActor(Cast<AActor>(ObjectsBeingCustomized[0]), InText.ToString(), true);
					}
				})
				.IsEnabled_Lambda([this]
				{
					return ObjectsBeingCustomized.Num() == 1;
				})
			];
		
		DetailBuilder.HideProperty(GET_MEMBER_NAME_CHECKED(ACompositeActor, bIsActive));
		DetailBuilder.HideProperty(GET_MEMBER_NAME_CHECKED(ACompositeActor, CompositeLayers));

		TSharedPtr<IPropertyHandle> CameraActorHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ACompositeActor, CameraActor));
		CompositeCustomizationHelpers::CustomizeCameraActorProperty(DetailBuilder, CameraActorHandle);
	}

private:
	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
};

void SCompositeEditorPanel::RegisterTabSpawner()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	if (TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager())
	{
		LevelEditorTabManager->RegisterTabSpawner(CompositingEditorPanel::CompositeEditorTabName, FOnSpawnTab::CreateStatic(&CompositingEditorPanel::CreateTab))
			.SetDisplayName(LOCTEXT("PanelDisplayName", "Composure"))
			.SetTooltipText(LOCTEXT("PanelTooltipText", "Panel for viewing and editing compositing actors in the current level"))
			.SetGroup(WorkspaceMenu::GetMenuStructure().GetLevelEditorVirtualProductionCategory())
			.SetIcon(FSlateIcon(FCompositeEditorStyle::Get().GetStyleSetName(), "CompositeEditor.Composure"));
	}
}

void SCompositeEditorPanel::UnregisterTabSpawner()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	if (TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager())
	{
		LevelEditorTabManager->UnregisterTabSpawner(CompositingEditorPanel::CompositeEditorTabName);
	}
}

void SCompositeEditorPanel::UpdateActivePanelSelection(const TArray<UObject*>& InSelection)
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	if (TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager())
	{
		if (TSharedPtr<SDockTab> Tab = LevelEditorTabManager->FindExistingLiveTab(CompositingEditorPanel::CompositeEditorTabName))
		{
			if (TSharedPtr<SCompositeEditorPanel> CompositePanel = StaticCastSharedPtr<SCompositeEditorPanel>(Tab->GetContent().ToSharedPtr()))
			{
				CompositePanel->SelectObjects(InSelection);

				// If the composure panel has a valid selection after selecting the objects, draw attention to the panel so it gets put into view
				if (CompositePanel->GetSelectedObjects().Num() > 0)
				{
					LevelEditorTabManager->DrawAttention(Tab.ToSharedRef());
				}
			}
		}
	}
}

TArray<UObject*> SCompositeEditorPanel::GetActivePanelSelection()
{
	FLevelEditorModule& LevelEditorModule = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	if (TSharedPtr<FTabManager> LevelEditorTabManager = LevelEditorModule.GetLevelEditorTabManager())
	{
		if (TSharedPtr<SDockTab> Tab = LevelEditorTabManager->FindExistingLiveTab(CompositingEditorPanel::CompositeEditorTabName))
		{
			if (TSharedPtr<SCompositeEditorPanel> CompositePanel = StaticCastSharedPtr<SCompositeEditorPanel>(Tab->GetContent().ToSharedPtr()))
			{
				return CompositePanel->GetSelectedObjects();
			}
		}
	}

	return { };
}

void SCompositeEditorPanel::Construct(const FArguments& InArgs)
{
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bAllowMultipleTopLevelObjects = true;
	DetailsViewArgs.bShowPropertyMatrixButton = false;
	
	DetailsView = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(DetailsViewArgs);
	DetailsView->SetKeyframeHandler(MakeShared<FCompositeDetailKeyframeHandler>());
	DetailsView->RegisterInstancedCustomPropertyLayout(ACompositeActor::StaticClass(), FOnGetDetailCustomizationInstance::CreateLambda([]
	{
		return MakeShared<FCompositeActorPanelDetailCustomization>();
	}));

	// Create an instanced version of certain layer customizations so that a pointer to it can be stored and accessed later
	DetailsView->RegisterInstancedCustomPropertyLayout(UCompositeLayerPlate::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateSP(this, &SCompositeEditorPanel::CreateCustomization<UCompositeLayerPlate, FCompositeLayerPlateCustomization>));
	DetailsView->RegisterInstancedCustomPropertyLayout(UCompositeLayerSceneCapture::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateSP(this, &SCompositeEditorPanel::CreateCustomization<UCompositeLayerSceneCapture, FCompositeLayerSceneCaptureCustomization>));
	
	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(EOrientation::Orient_Vertical)

		+SSplitter::Slot()
		.Value(0.25f)
		.MinSize(this, &SCompositeEditorPanel::GetLayerTreeMinHeight)
		[
			SAssignNew(LayerTree, SCompositePanelLayerTree)
			.OnSelectionChanged(this, &SCompositeEditorPanel::OnLayerSelectionChanged)
		]

		+SSplitter::Slot()
		.Value(0.75f)
		[
			DetailsView.ToSharedRef()
		]
	];
}

void SCompositeEditorPanel::SelectCompositeActors(const TArray<TWeakObjectPtr<ACompositeActor>>& InCompositeActors)
{
	if (LayerTree.IsValid())
	{
		LayerTree->SelectCompositeActors(InCompositeActors);
	}
}

void SCompositeEditorPanel::SelectObjects(const TArray<UObject*>& InSelection)
{
	TArray<UObject*> CompositeActorsAndLayers;
	TMap<UCompositeLayerBase*, TArray<UCompositePassBase*>> CompositePasses;

	for (UObject* Object : InSelection)
	{
		if (!Object)
		{
			continue;
		}
		
		if (Object->IsA<ACompositeActor>() || Object->IsA<UCompositeLayerBase>())
		{
			CompositeActorsAndLayers.Add(Object);
		}

		UCompositePassBase* Pass = Cast<UCompositePassBase>(Object);
		if (Pass && !Pass->IsA<UCompositeLayerBase>())
		{
			if (UCompositeLayerBase* ParentLayer = Pass->GetTypedOuter<UCompositeLayerBase>())
			{
				CompositeActorsAndLayers.Add(ParentLayer);

				if (!CompositePasses.Contains(ParentLayer))
				{
					CompositePasses.Add(ParentLayer);
				}
				
				CompositePasses[ParentLayer].Add(Pass);
			}
		}
	}
	
	if (LayerTree.IsValid())
	{
		LayerTree->SelectObjects(CompositeActorsAndLayers);
	}

	auto SelectPassesForClass = [this, &CompositePasses]<typename TClass, typename TCustomization>()
	{
		for (const TPair<UCompositeLayerBase*, TArray<UCompositePassBase*>>& PassesForLayer : CompositePasses)
		{
			UCompositeLayerBase* Layer = PassesForLayer.Key;
			TArray<UCompositePassBase*> Passes = PassesForLayer.Value;
		
			if (TClass* TypedLayer = Cast<TClass>(Layer))
			{
				if (!InstancedCustomizations.Contains(TClass::StaticClass()))
				{
					continue;
				}

				TWeakPtr<IDetailCustomization>* Customization = InstancedCustomizations[TClass::StaticClass()].FindByPredicate([TypedLayer](const TWeakPtr<IDetailCustomization>& Customization)
				{
					if (TSharedPtr<IDetailCustomization> PinnedCustomization = Customization.Pin())
					{
						if (TSharedPtr<TCustomization> TypeCustomization = StaticCastSharedPtr<TCustomization>(PinnedCustomization))
						{
							return TypeCustomization->IsCustomizingObject(TypedLayer);
						}
					}

					return false;
				});

				if (Customization)
				{
					if (TSharedPtr<TCustomization> TypeCustomization = StaticCastSharedPtr<TCustomization>(Customization->Pin()))
					{
						if (TSharedPtr<SCompositePassTreePanel> PassPanel = TypeCustomization->GetPassPanelWidget())
						{
							PassPanel->SelectPasses(Passes);
						}
					}
				}
			}
		}
	};
	
	SelectPassesForClass.operator()<UCompositeLayerPlate, FCompositeLayerPlateCustomization>();
	SelectPassesForClass.operator()<UCompositeLayerSceneCapture, FCompositeLayerSceneCaptureCustomization>();
	SelectPassesForClass.operator()<UCompositeLayerShadowReflection, FCompositeLayerShadowReflectionCustomization>();
	SelectPassesForClass.operator()<UCompositeLayerSingleLightShadow, FCompositeLayerSingleLightShadowCustomization>();
}

TArray<UObject*> SCompositeEditorPanel::GetSelectedObjects() const
{
	TArray<UObject*> SelectedObjects;
	if (LayerTree.IsValid())
	{
		SelectedObjects.Append(LayerTree->GetSelectedObjects());
	}

	auto GetSelectedPassesForClass = [this, &SelectedObjects]<typename TClass, typename TCustomization>()
	{
		for (const TTuple<UClass*, TArray<TWeakPtr<IDetailCustomization>>>& CustomizationsForClass : InstancedCustomizations)
		{
			if (CustomizationsForClass.Key == TClass::StaticClass())
			{
				for (const TWeakPtr<IDetailCustomization>& Customization : CustomizationsForClass.Value)
				{
					if (!Customization.IsValid())
					{
						continue;
					}

					if (TSharedPtr<TCustomization> TypeCustomization = StaticCastSharedPtr<TCustomization>(Customization.Pin()))
					{
						if (TSharedPtr<SCompositePassTreePanel> PassPanel = TypeCustomization->GetPassPanelWidget())
						{
							SelectedObjects.Append(PassPanel->GetSelectedPasses());
						}
					}
				}
			}
		}
	};
	
	GetSelectedPassesForClass.operator()<UCompositeLayerPlate, FCompositeLayerPlateCustomization>();
	GetSelectedPassesForClass.operator()<UCompositeLayerSceneCapture, FCompositeLayerSceneCaptureCustomization>();
	GetSelectedPassesForClass.operator()<UCompositeLayerShadowReflection, FCompositeLayerShadowReflectionCustomization>();
	GetSelectedPassesForClass.operator()<UCompositeLayerSingleLightShadow, FCompositeLayerSingleLightShadowCustomization>();
	GetSelectedPassesForClass.operator()<UCompositeLayerPlanarReflection, FCompositeLayerPlanarReflectionCustomization>();
	GetSelectedPassesForClass.operator()<UCompositeLayerMainRender, TCompositeLayerPassesCustomization<UCompositeLayerMainRender>>();
	GetSelectedPassesForClass.operator()<UCompositeLayerProcessing, TCompositeLayerPassesCustomization<UCompositeLayerProcessing>>();

	return SelectedObjects;
}

void SCompositeEditorPanel::OnLayerSelectionChanged(const TArray<UObject*>& SelectedLayers)
{
	if (DetailsView.IsValid())
	{
		// Clear all stored customizations before changing the details view's objects, as it will recreate any customizations it needs
		InstancedCustomizations.Empty();
		
		DetailsView->SetObjects(SelectedLayers);
	}

	GetOnSelectionChanged().Broadcast();
}

float SCompositeEditorPanel::GetLayerTreeMinHeight() const
{
	if (LayerTree.IsValid())
	{
		const float PanelHeight = GetCachedGeometry().GetAbsoluteSize().Y;
		const float LayerTreeHeight = LayerTree->GetMinimumHeight();

		// Splitter panels get confused if a slot has a minimum size larger than the splitter, so only
		// return a non-zero minimum when whole panel is larger than the minimum
		if (PanelHeight > LayerTreeHeight)
		{
			return LayerTreeHeight;
		}
	}

	return 0.0f;
}

#undef LOCTEXT_NAMESPACE

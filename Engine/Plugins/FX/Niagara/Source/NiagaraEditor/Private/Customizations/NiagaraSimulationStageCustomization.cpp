// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraSimulationStageCustomization.h"

#include "Modules/ModuleManager.h"

//Customization
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
//Widgets
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNiagaraDebugger.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
///Niagara
#include "NiagaraEditorModule.h"

#define LOCTEXT_NAMESPACE "NiagaraSimulationStageCustomization"

TSharedRef<IDetailCustomization> FNiagaraSimulationStageGenericCustomization::MakeInstance()
{
	return MakeShareable(new FNiagaraSimulationStageGenericCustomization());
}

void FNiagaraSimulationStageGenericCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	WeakDetailBuilder = DetailBuilder;
	CustomizeDetails(*DetailBuilder);
}

void FNiagaraSimulationStageGenericCustomization::CustomizeDetails(class IDetailLayoutBuilder& DetailBuilder)
{
	// We only support customization on 1 object
	TArray<TWeakObjectPtr<UObject>> ObjectsCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsCustomized);
	if (ObjectsCustomized.Num() != 1 || !ObjectsCustomized[0]->IsA<UNiagaraSimulationStageGeneric>())
	{
		return;
	}

	UNiagaraSimulationStageGeneric* SimStage = CastChecked<UNiagaraSimulationStageGeneric>(ObjectsCustomized[0]);
	SimStage->OnChanged().AddSP(this, &FNiagaraSimulationStageGenericCustomization::OnPropertyChanged);

	static const FName NAME_SimulationStage = TEXT("Simulation Stage");
	static const FName NAME_ParticleParameters = TEXT("Particle Parameters");
	static const FName NAME_DataInterfaceParameters = TEXT("DataInterface Parameters");
	static const FName NAME_DirectSetParameters = TEXT("Direct Set Parameters");
	static const FName NAME_DispatchParameters = TEXT("Dispatch Parameters");
	IDetailCategoryBuilder& SimStageCategory = DetailBuilder.EditCategory(NAME_SimulationStage);
	IDetailCategoryBuilder& ParticleStageCategory = DetailBuilder.EditCategory(NAME_ParticleParameters);
	IDetailCategoryBuilder& DataInterfaceStageCategory = DetailBuilder.EditCategory(NAME_DataInterfaceParameters);
	IDetailCategoryBuilder& DirectSetStageCategory = DetailBuilder.EditCategory(NAME_DirectSetParameters);
	IDetailCategoryBuilder& DispatchParametersCategory = DetailBuilder.EditCategory(NAME_DispatchParameters);

	// Hide all properties by default
	TArray<TSharedRef<IPropertyHandle>> CategoryProperties;
	SimStageCategory.GetDefaultProperties(CategoryProperties);
	for (TSharedRef<IPropertyHandle>& PropertyHandle : CategoryProperties)
	{
		const FName PropertyName = PropertyHandle->GetProperty() ? PropertyHandle->GetProperty()->GetFName() : NAME_None;
		if (PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageBase, SimulationStageName))
		{
			SimStageCategory.AddProperty(PropertyHandle);
		}
		else
		{
			DetailBuilder.HideProperty(PropertyHandle);
		}
	}

	// Only the category each property belongs to is decided here; which ones apply is their EditCondition.
	const auto AddToCategory =
		[&DetailBuilder](IDetailCategoryBuilder& Category, FName PropertyName)
		{
			Category.AddProperty(DetailBuilder.GetProperty(PropertyName));
		};

	SimStageCategory.AddProperty(DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, EnabledBinding)));
	SimStageCategory.AddProperty(DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, IterationSource)));
	SimStageCategory.AddProperty(DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, NumIterations)));
	SimStageCategory.AddProperty(DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, ExecuteBehavior)));

	AddToCategory(ParticleStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, bDisablePartialParticleUpdate));
	AddToCategory(ParticleStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, bParticleIterationStateEnabled));
	AddToCategory(ParticleStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, ParticleIterationStateBinding));
	AddToCategory(ParticleStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, ParticleIterationStateRange));

	AddToCategory(DataInterfaceStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, DataInterface));
	AddToCategory(DataInterfaceStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, bGpuDispatchForceLinear));

	AddToCategory(DirectSetStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, DirectDispatchType));
	AddToCategory(DirectSetStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, DirectDispatchElementType));
	AddToCategory(DirectSetStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, ElementCountX));
	AddToCategory(DirectSetStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, ElementCountY));
	AddToCategory(DirectSetStageCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, ElementCountZ));

	DispatchParametersCategory.AddProperty(DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, bOverrideGpuDispatchNumThreads)));
	AddToCategory(DispatchParametersCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, OverrideGpuDispatchNumThreadsX));
	AddToCategory(DispatchParametersCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, OverrideGpuDispatchNumThreadsY));
	AddToCategory(DispatchParametersCategory, GET_MEMBER_NAME_CHECKED(UNiagaraSimulationStageGeneric, OverrideGpuDispatchNumThreadsZ));
}

void FNiagaraSimulationStageGenericCustomization::OnPropertyChanged()
{
	if (IDetailLayoutBuilder* DetailBuilder =  WeakDetailBuilder.Pin().Get() )
	{
		DetailBuilder->ForceRefreshDetails();
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraTypeCustomizations.h"

#include "CoreMinimal.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "EdGraphSchema_Niagara.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SGraphActionMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/DefaultValueHelper.h"
#include "Modules/ModuleManager.h"
#include "ViewModels/NiagaraSystemViewModel.h"
#include "ViewModels/TNiagaraViewModelManager.h"
#include "Widgets/SNiagaraParameterName.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"

#include "NiagaraConstants.h"
#include "NiagaraDataChannelPublic.h"
#include "NiagaraDataInterfaceRW.h"
#include "NiagaraEditorModule.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeParameterMapBase.h"
#include "NiagaraParameterDefinitions.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraScriptSource.h"
#include "NiagaraScriptVariable.h"
#include "NiagaraSimulationStageBase.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "NiagaraVariableMetaData.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"

#include "Widgets/SNiagaraParameterMenu.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraTypeCustomizations)

#define LOCTEXT_NAMESPACE "FNiagaraVariableAttributeBindingCustomization"
#define ALLOW_LIBRARY_TO_LIBRARY_DEFAULT_BINDING 0

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace NiagaraTypeCustomizationsPrivate
{
	// Groups an override toggle with the settings it controls, the settings are only shown while the override is enabled
	void AddScalabilityOverrideGroup(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, FName OverridePropertyName, TConstArrayView<FName> OverriddenPropertyNames)
	{
		TSharedPtr<IPropertyHandle> OverrideProperty = PropertyHandle->GetChildHandle(OverridePropertyName);
		if (!OverrideProperty.IsValid())
		{
			return;
		}

		// The toggle can't be read with mixed values, so show everything ungrouped rather than dropping the settings
		bool bOverride = false;
		if (OverrideProperty->GetValue(bOverride) != FPropertyAccess::Success)
		{
			ChildBuilder.AddProperty(OverrideProperty.ToSharedRef());
			for (FName OverriddenPropertyName : OverriddenPropertyNames)
			{
				if (TSharedPtr<IPropertyHandle> OverriddenProperty = PropertyHandle->GetChildHandle(OverriddenPropertyName))
				{
					ChildBuilder.AddProperty(OverriddenProperty.ToSharedRef());
				}
			}
			return;
		}

		TAttribute<EVisibility> OverriddenVisibility = TAttribute<EVisibility>::CreateLambda(
			[OverrideProperty]()
			{
				bool bOverrideEnabled = false;
				return OverrideProperty->GetValue(bOverrideEnabled) == FPropertyAccess::Success && bOverrideEnabled ? EVisibility::Visible : EVisibility::Collapsed;
			}
		);

		IDetailGroup& OverrideGroup = ChildBuilder.AddGroup(OverridePropertyName, OverrideProperty->GetPropertyDisplayName());
		OverrideGroup.HeaderProperty(OverrideProperty.ToSharedRef());
		for (FName OverriddenPropertyName : OverriddenPropertyNames)
		{
			if (TSharedPtr<IPropertyHandle> OverriddenProperty = PropertyHandle->GetChildHandle(OverriddenPropertyName))
			{
				OverrideGroup.AddPropertyRow(OverriddenProperty.ToSharedRef()).Visibility(OverriddenVisibility);
			}
		}
	}
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FNiagaraNumericCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	TSharedPtr<IPropertyHandle> ValueHandle = PropertyHandle->GetChildHandle(TEXT("Value"));

	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(ValueHandle.IsValid() ? 125.f : 200.f)
		[
			// Some Niagara numeric types have no value so in that case just display their type name
			ValueHandle.IsValid()
			? ValueHandle->CreatePropertyValueWidget()
			: SNew(STextBlock)
			  .Text(FText::FromString(FName::NameToDisplayString(CastField<FStructProperty>(PropertyHandle->GetProperty())->Struct->GetName(), false)))
			  .Font(IDetailLayoutBuilder::GetDetailFont())
		];
}


void FNiagaraBoolCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	ValueHandle = PropertyHandle->GetChildHandle(TEXT("Value"));

	static const FName DefaultForegroundName("DefaultForeground");

	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SCheckBox)
			.OnCheckStateChanged(this, &FNiagaraBoolCustomization::OnCheckStateChanged)
			.IsChecked(this, &FNiagaraBoolCustomization::OnGetCheckState)
			.ForegroundColor(FAppStyle::GetSlateColor(DefaultForegroundName))
			.Padding(0.0f)
		];
}

ECheckBoxState FNiagaraBoolCustomization::OnGetCheckState() const
{
	ECheckBoxState CheckState = ECheckBoxState::Undetermined;
	int32 Value;
	FPropertyAccess::Result Result = ValueHandle->GetValue(Value);
	if (Result == FPropertyAccess::Success)
	{
		CheckState = Value == FNiagaraBool::True ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}

	return CheckState;
}

void FNiagaraBoolCustomization::OnCheckStateChanged(ECheckBoxState InNewState)
{
	if (InNewState == ECheckBoxState::Checked)
	{
		ValueHandle->SetValue(FNiagaraBool::True);
	}
	else
	{
		ValueHandle->SetValue(FNiagaraBool::False);
	}
}

void FNiagaraMatrixCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	uint32 NumChildren = 0;
	PropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildNum = 0; ChildNum < NumChildren; ++ChildNum)
	{
		ChildBuilder.AddProperty(PropertyHandle->GetChildHandle(ChildNum).ToSharedRef());
	}
}

TArray<FNiagaraVariableBase> FNiagaraStackAssetAction_VarBind::FindVariables(UNiagaraSystem* NiagaraSystem, const FVersionedNiagaraEmitter& InEmitter, bool bSystem, bool bEmitter, bool bParticles, bool bUser, bool bAllowStatic)
{
	TArray<FNiagaraVariableBase> Bindings;
	TArray<FNiagaraParameterMapHistory> Histories;

	if (FVersionedNiagaraEmitterData* EmitterData = InEmitter.GetEmitterData())
	{
		if ( UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(EmitterData->GraphSource) )
		{
			Histories.Append(UNiagaraNodeParameterMapBase::GetParameterMaps(Source->NodeGraph));
		}
	}

	if (NiagaraSystem && (bSystem || bEmitter))
	{
		if ( UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(NiagaraSystem->GetSystemUpdateScript()->GetLatestSource()) )
		{
			Histories.Append(UNiagaraNodeParameterMapBase::GetParameterMaps(Source->NodeGraph));
		}
	}

	UNiagaraEmitter* NiagaraEmitter = InEmitter.Emitter;
	bEmitter &= NiagaraEmitter != nullptr;
	for (const FNiagaraParameterMapHistory& History : Histories)
	{
		for (const FNiagaraVariable& Var : History.Variables)
		{
			if (Var.GetType().IsStatic() && !bAllowStatic)
				continue;

			if (bParticles && FNiagaraParameterUtilities::IsAttribute(Var))
			{
				Bindings.AddUnique(Var);
			}
			else if (bSystem && FNiagaraParameterUtilities::IsSystemParameter(Var))
			{
				Bindings.AddUnique(Var);
			}
			else if (bEmitter && NiagaraEmitter && Var.IsInNameSpace(NiagaraEmitter->GetUniqueEmitterName()))
			{
				Bindings.AddUnique(
					FNiagaraUtilities::ResolveAliases(Var, FNiagaraAliasContext().ChangeEmitterNameToEmitter(NiagaraEmitter->GetUniqueEmitterName()))
				);
			}
			else if (bEmitter && FNiagaraParameterUtilities::IsAliasedEmitterParameter(Var))
			{
				Bindings.AddUnique(Var);
			}
			else if (bEmitter && Var.IsInNameSpace(FNiagaraConstants::EmitterNamespaceString))
			{
				Bindings.AddUnique(Var);
			}
			else if (bUser && FNiagaraParameterUtilities::IsUserParameter(Var))
			{
				Bindings.AddUnique(Var);
			}
		}
	}

	if (NiagaraSystem && bUser)
	{
		for (const FNiagaraVariable Var : NiagaraSystem->GetExposedParameters().ReadParameterVariables())
		{
			Bindings.AddUnique(Var);
		}
	}
	return Bindings;
}

//////////////////////////////////////////////////////////////////////////
////////////////////////
FName FNiagaraScriptVariableBindingCustomization::GetVariableName() const
{
	if (TargetVariableBinding && TargetVariableBinding->IsValid())
	{
		return (TargetVariableBinding->Name);
	}
	return FName();
}

FText FNiagaraScriptVariableBindingCustomization::GetCurrentText() const
{
	if (TargetVariableBinding && TargetVariableBinding->IsValid())
	{
		return FText::FromName(TargetVariableBinding->Name);
	}
	return FText::FromString(TEXT("None"));
}

FText FNiagaraScriptVariableBindingCustomization::GetTooltipText() const
{
	if (TargetVariableBinding && TargetVariableBinding->IsValid())
	{
		FText TooltipDesc = FText::Format(LOCTEXT("BindingTooltip", "Use the variable \"{0}\" if it is defined, otherwise use the type's default value."), FText::FromName(TargetVariableBinding->Name));
		return TooltipDesc;
	}
	return FText::FromString(TEXT("There is no default binding selected."));
}

TSharedRef<SWidget> FNiagaraScriptVariableBindingCustomization::OnGetMenuContent() const
{
	FGraphActionMenuBuilder MenuBuilder; // TODO: Is this necessary? It's included in all the other implementations above, but it's never used. Spooky

	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(5)
		[
			SNew(SBox)
			[
				SNew(SGraphActionMenu)
				.OnActionSelected(const_cast<FNiagaraScriptVariableBindingCustomization*>(this), &FNiagaraScriptVariableBindingCustomization::OnActionSelected)
				.OnCreateWidgetForAction(SGraphActionMenu::FOnCreateWidgetForAction::CreateSP(const_cast<FNiagaraScriptVariableBindingCustomization*>(this), &FNiagaraScriptVariableBindingCustomization::OnCreateWidgetForAction))
				.OnCollectAllActions(const_cast<FNiagaraScriptVariableBindingCustomization*>(this), &FNiagaraScriptVariableBindingCustomization::CollectAllActions)
				.AutoExpandActionMenu(false)
				.ShowFilterTextBox(true)
			]
		];
}

TArray<FName> FNiagaraScriptVariableBindingCustomization::GetGraphParameterBindingNames(const UNiagaraGraph& Graph, const FNiagaraVariableBase& BoundVariable)
{
	TArray<FName> Names;
	auto AddCandidate =
		[&Names, &BoundVariable](const FNiagaraVariableBase& Var)
		{
			FString Namespace = FNiagaraParameterUtilities::GetNamespace(Var);
			if (Namespace == TEXT("Module."))
			{
				// TODO: Skip module inputs for now. Does it make sense to bind module inputs to module inputs?
				return;
			}
			// A variable read before it's set can't take its default from itself
			if (Var.GetType() == BoundVariable.GetType() && Var.GetName() != BoundVariable.GetName())
			{
				Names.AddUnique(Var.GetName());
			}
		};

	for (const FNiagaraParameterMapHistory& History : UNiagaraNodeParameterMapBase::GetParameterMaps(&Graph))
	{
		for (const FNiagaraVariable& Var : History.Variables)
		{
			AddCandidate(Var);
		}
	}

	for (const auto& Var : Graph.GetParameterReferenceMap())
	{
		AddCandidate(Var.Key);
	}
	return Names;
}

TArray<TSharedPtr<FEdGraphSchemaAction>> FNiagaraScriptVariableBindingCustomization::GetGraphParameterBindingActions(const UNiagaraGraph* Graph)
{
	TArray<TSharedPtr<FEdGraphSchemaAction>> OutActions;
	for (const FName& Name : GetGraphParameterBindingNames(*Graph, BaseScriptVariable->Variable))
	{
		const FText NameText = FText::FromName(Name);
		const FText TooltipDesc = FText::Format(LOCTEXT("SetFunctionPopupTooltip", "Use the variable \"{0}\" "), NameText);
		TSharedPtr<FNiagaraStackAssetAction_VarBind> NewNodeAction(
			new FNiagaraStackAssetAction_VarBind(Name, FText(), NameText, TooltipDesc, 0, FText())
		);
		OutActions.Add(NewNodeAction);
	}

	return OutActions;
}

TArray<TSharedPtr<FEdGraphSchemaAction>> FNiagaraScriptVariableBindingCustomization::GetEngineConstantBindingActions()
{
	TArray<TSharedPtr<FEdGraphSchemaAction>> OutActions;

	for (const FNiagaraVariable& Parameter : FNiagaraConstants::GetEngineConstants())
	{
		if (BaseScriptVariable->Variable.GetType() != Parameter.GetType())
		{
			// types must match
			continue;
		}

		const FName& Name = Parameter.GetName();
		const FText NameText = FText::FromName(Name);
		const FText TooltipDesc = FText::Format(LOCTEXT("SetFunctionPopupTooltip", "Use the variable \"{0}\" "), NameText);

		TSharedPtr<FNiagaraStackAssetAction_VarBind> NewNodeAction(
			new FNiagaraStackAssetAction_VarBind(Name, FText(), NameText, TooltipDesc, 0, FText())
		);
		OutActions.Add(NewNodeAction);
	}

	return OutActions;
}

TArray<TSharedPtr<FEdGraphSchemaAction>> FNiagaraScriptVariableBindingCustomization::GetLibraryParameterBindingActions()
{
	TArray<TSharedPtr<FEdGraphSchemaAction>> OutActions;

	auto GetAvailableParameterDefinitions = [this]()->TArray<UNiagaraParameterDefinitions*> {
		const bool bSkipSubscribed = false;
		if (BaseGraph)
		{
			TSharedPtr<INiagaraParameterDefinitionsSubscriberViewModel> ParameterDefinitionsSubscriberViewModel = FNiagaraEditorUtilities::GetOwningLibrarySubscriberViewModelForGraph(BaseGraph);
			if (ParameterDefinitionsSubscriberViewModel.IsValid())
			{
				return ParameterDefinitionsSubscriberViewModel->GetAvailableParameterDefinitions(bSkipSubscribed);
			}
		}
		else if (BaseLibrary)
		{
			return BaseLibrary->GetAvailableParameterDefinitions(bSkipSubscribed);
		}
		checkf(false, TEXT("Script variable did not have a valid outer UNiagaraGraph or UNiagaraParameterDefinitions!"));
		return TArray<UNiagaraParameterDefinitions*>();
	};
	
	const TArray<UNiagaraParameterDefinitions*> AvailableParameterDefinitions = GetAvailableParameterDefinitions();
	for (UNiagaraParameterDefinitions* ParameterDefinitions : AvailableParameterDefinitions)
	{
		for(const UNiagaraScriptVariable* LibraryScriptVar : ParameterDefinitions->GetParametersConst())
		{ 
			if (BaseScriptVariable->Variable.GetType() != LibraryScriptVar->Variable.GetType())
			{
				// types must match
				continue;
			}
			else if (BaseScriptVariable->Metadata.GetVariableGuid() == LibraryScriptVar->Metadata.GetVariableGuid())
			{
				// do not bind to self
				continue;
			}

			const FName& Name = LibraryScriptVar->Variable.GetName();
			const FText NameText = FText::FromName(Name);
			const FText TooltipDesc = FText::Format(LOCTEXT("SetFunctionPopupTooltip", "Use the variable \"{0}\" "), NameText);

			FScriptVarBindingNameSubscriptionArgs SubscriptionArgs(ParameterDefinitions, LibraryScriptVar, BaseScriptVariable);

			TSharedPtr<FNiagaraStackAssetAction_VarBind> NewNodeAction(
				new FNiagaraStackAssetAction_VarBind(Name, FText(), NameText, TooltipDesc, 0, FText(), SubscriptionArgs)
			);
			OutActions.Add(NewNodeAction);
		}
	}

	return OutActions;
}

void FNiagaraScriptVariableBindingCustomization::CollectAllActions(FGraphActionListBuilderBase& OutAllActions)
{
	if (BaseGraph)
	{
		for (const TSharedPtr<FEdGraphSchemaAction>& Action : GetGraphParameterBindingActions(BaseGraph))
		{
			OutAllActions.AddAction(Action);
		}
		
	}

	for (const TSharedPtr<FEdGraphSchemaAction>& Action : GetEngineConstantBindingActions())
	{
		OutAllActions.AddAction(Action);
	}
	
	//@todo(ng) for now do not allow binding libraries to libraries as we do not handle fixing up the binding if the source library is removed.
	if(BaseGraph != nullptr || ALLOW_LIBRARY_TO_LIBRARY_DEFAULT_BINDING)
	{ 
		for (const TSharedPtr<FEdGraphSchemaAction>& Action : GetLibraryParameterBindingActions())
		{
			OutAllActions.AddAction(Action);
		}
	}
}

TSharedRef<SWidget> FNiagaraScriptVariableBindingCustomization::OnCreateWidgetForAction(struct FCreateWidgetForActionData* const InCreateData)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SNiagaraParameterName)
			.ParameterName(((FNiagaraStackAssetAction_VarBind* const)InCreateData->Action.Get())->VarName)
			.IsReadOnly(true)
			.ToolTipText(InCreateData->Action->GetTooltipDescription())
		];
}

void FNiagaraScriptVariableBindingCustomization::OnActionSelected(const TArray< TSharedPtr<FEdGraphSchemaAction> >& SelectedActions, ESelectInfo::Type InSelectionType)
{
	if (InSelectionType == ESelectInfo::OnMouseClick || InSelectionType == ESelectInfo::OnKeyPress || SelectedActions.Num() == 0)
	{
		for (auto& CurrentAction : SelectedActions)
		{
			if (CurrentAction.IsValid())
			{
				FSlateApplication::Get().DismissAllMenus();
				FNiagaraStackAssetAction_VarBind* EventSourceAction = (FNiagaraStackAssetAction_VarBind*)CurrentAction.Get();
				UNiagaraParameterDefinitions* SourceParameterDefinitions = EventSourceAction->LibraryNameSubscriptionArgs.SourceParameterDefinitions;
				const UNiagaraScriptVariable* SourceScriptVar = EventSourceAction->LibraryNameSubscriptionArgs.SourceScriptVar;

				ChangeSource(EventSourceAction->VarName);

				// If in a parameter definitions, consider the parameter definitions binding name subscriptions.
				if (BaseLibrary != nullptr)
				{
					// Force unsubscribe the current binding name.
					BaseLibrary->UnsubscribeBindingNameFromExternalParameterDefinitions(BaseScriptVariable->Metadata.GetVariableGuid());

					// If we are in a parameter definitions and the parameter definitions name binding args are set, set the base library to synchronize the binding name with the source library.
					//@todo(ng) re-enable
					if (ALLOW_LIBRARY_TO_LIBRARY_DEFAULT_BINDING && SourceParameterDefinitions != nullptr)
					{
						BaseLibrary->SubscribeBindingNameToExternalParameterDefinitions(
							SourceParameterDefinitions,
							SourceScriptVar->Metadata.GetVariableGuid(),
							BaseScriptVariable->Metadata.GetVariableGuid()
						);
					}
				}
				else if (BaseGraph != nullptr && SourceParameterDefinitions != nullptr)
				{
					// If we are in a script graph and the parameter definitions name binding args are set, add the parameter specified by the binding as it is not guaranteed to exist in the graph yet.
					if(BaseGraph->GetMetaData(EventSourceAction->LibraryNameSubscriptionArgs.SourceScriptVar->Variable).IsSet() == false)
					{
						BaseGraph->AddParameter(EventSourceAction->LibraryNameSubscriptionArgs.SourceScriptVar);

						TSharedPtr<INiagaraParameterDefinitionsSubscriberViewModel> ParameterDefinitionsSubscriberViewModel = FNiagaraEditorUtilities::GetOwningLibrarySubscriberViewModelForGraph(BaseGraph);
						if (ParameterDefinitionsSubscriberViewModel.IsValid() && ParameterDefinitionsSubscriberViewModel->GetSubscribedParameterDefinitions().Contains(SourceParameterDefinitions) == false)
						{
							ParameterDefinitionsSubscriberViewModel->SubscribeToParameterDefinitions(SourceParameterDefinitions);
						}
					}
				}
			}
		}
	}
}

void FNiagaraScriptVariableBindingCustomization::ChangeSource(FName InVarName)
{
	FScopedTransaction Transaction(FText::Format(LOCTEXT("ChangeBinding", " Change default binding to \"{0}\" "), FText::FromName(InVarName)));
	TArray<UObject*> Objects;
	PropertyHandle->GetOuterObjects(Objects);
	for (UObject* Obj : Objects)
	{
		Obj->Modify();
	}

	PropertyHandle->NotifyPreChange();
	TargetVariableBinding->Name = InVarName;
	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	PropertyHandle->NotifyFinishedChangingProperties();
}

void FNiagaraScriptVariableBindingCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	TSharedPtr<IPropertyUtilities> PropertyUtils = CustomizationUtils.GetPropertyUtilities();
	PropertyHandle = InPropertyHandle;
	TArray<UObject*> Objects;
	PropertyHandle->GetOuterObjects(Objects);
	bool bAddDefault = true;
	if (Objects.Num() == 1)
	{
		BaseScriptVariable = Cast<UNiagaraScriptVariable>(Objects[0]);
		if (BaseScriptVariable)
		{
			BaseGraph = Cast<UNiagaraGraph>(BaseScriptVariable->GetOuter());
			BaseLibrary = Cast<UNiagaraParameterDefinitions>(BaseScriptVariable->GetOuter());

			TargetVariableBinding = (FNiagaraScriptVariableBinding*)PropertyHandle->GetValueBaseAddress((uint8*)Objects[0]);

			HeaderRow
			.IsEnabled(MakeAttributeLambda([=] { return !InPropertyHandle->IsEditConst() && PropertyUtils->IsPropertyEditingEnabled(); }))
			.NameContent()
			[
				PropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MaxDesiredWidth(200.f)
			[
				SNew(SComboButton)
				.OnGetMenuContent(this, &FNiagaraScriptVariableBindingCustomization::OnGetMenuContent)
				.ContentPadding(1)
				.ToolTipText(this, &FNiagaraScriptVariableBindingCustomization::GetTooltipText)
				.ButtonStyle(FAppStyle::Get(), "PropertyEditor.AssetComboStyle")
				.ForegroundColor(FAppStyle::GetColor("PropertyEditor.AssetName.ColorAndOpacity"))
				.ButtonContent()
				[
					SNew(SNiagaraParameterName)
					.ParameterName(this, &FNiagaraScriptVariableBindingCustomization::GetVariableName)
					.IsReadOnly(true)
				]
			];
			bAddDefault = false;
		}
		else
		{
			BaseGraph = nullptr;
			BaseLibrary = nullptr;
		}
	}
	
	if (bAddDefault)
	{
		HeaderRow
		.IsEnabled(MakeAttributeLambda([=] { return !InPropertyHandle->IsEditConst() && PropertyUtils->IsPropertyEditingEnabled(); }))
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(200.f)
		[
			SNew(STextBlock)
			.Text(FText::FromString(FName::NameToDisplayString(CastField<FStructProperty>(PropertyHandle->GetProperty())->Struct->GetName(), false)))
			.Font(IDetailLayoutBuilder::GetDetailFont())
		];
	}
}

void FNiagaraVariableMetaDataCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	TArray<UObject*> Objects;
	PropertyHandle->GetOuterObjects(Objects);
	UNiagaraScriptVariable* OwningScriptVariable = nullptr;
	if (Objects.Num() == 1)
	{
		OwningScriptVariable = Cast<UNiagaraScriptVariable>(Objects[0]);
	}

	bool bOwningScriptVariableSubscribedToDefinition = false;
	bool bOwningScriptVariableOuteredToDefinitions = false;
	if (OwningScriptVariable != nullptr)
	{
		bOwningScriptVariableSubscribedToDefinition = OwningScriptVariable->GetIsSubscribedToParameterDefinitions();
		if (OwningScriptVariable->GetOuter()->IsA<UNiagaraParameterDefinitions>())
		{
			bOwningScriptVariableOuteredToDefinitions = true;
		}
	}

	uint32 NumChildren;
	PropertyHandle->GetNumChildren(NumChildren);
	TArray<TSharedRef<IPropertyHandle>> ChildPropertyHandles;
	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		ChildPropertyHandles.Add(PropertyHandle->GetChildHandle(ChildIndex).ToSharedRef());
	}

	for (const TSharedRef<IPropertyHandle>& ChildPropertyHandle : ChildPropertyHandles)
	{
		/** The customized flag is used for hiding properties.
		 *  The script variable's customization which contains meta data is hiding these properties already,
		 *  but the meta data customization would stomp these by re-adding them. Hence, we skip them here if they were marked as customized.
		*/
		if(ChildPropertyHandle->IsCustomized())
		{
			continue;
		}
		
		const FProperty* ChildProperty = ChildPropertyHandle->GetProperty();
		const FName ChildPropertyName = ChildProperty->GetFName();

		if (ChildPropertyName == GET_MEMBER_NAME_CHECKED(FNiagaraVariableMetaData, Description))
		{ 
			IDetailPropertyRow & DetailPropertyRow = ChildBuilder.AddProperty(ChildPropertyHandle);
			if (!bOwningScriptVariableOuteredToDefinitions && bOwningScriptVariableSubscribedToDefinition)
			{
				// Parameters linked to definitions but not part of the definitions asset themselves may not edit the description property.
				// NOTE: Parameters outered to definitions, when viewed via the SNiagaraParameterDefinitionsPanel, will not allow editing the definition due to the owning details view being disabled.
				DetailPropertyRow.IsEnabled(false);
			}
		}
		else if(bOwningScriptVariableOuteredToDefinitions)
		{
			// Parameters outered to definitions may only edit the description; all other properties are skipped for the child builder.
			continue;
		}
		else
		{
			ChildBuilder.AddProperty(ChildPropertyHandle);
		}
	}
}

//////////////////////////////////////////////////////////////////////////

void FNiagaraSystemScalabilityOverrideCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		InPropertyHandle->CreatePropertyNameWidget()
	];
	HeaderRow.ValueContent()
	[
		InPropertyHandle->CreatePropertyValueWidget()
	];
}

void FNiagaraSystemScalabilityOverrideCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace NiagaraTypeCustomizationsPrivate;

	TSharedPtr<IPropertyHandle> PlatformsProperty = PropertyHandle->GetChildHandle(TEXT("Platforms"));
	ChildBuilder.AddProperty(PlatformsProperty.ToSharedRef());

	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverrideDistanceSettings"), { TEXT("bCullByDistance"), TEXT("MaxDistance") });
	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverrideInstanceCountSettings"), { TEXT("bCullMaxInstanceCount"), TEXT("MaxInstances") });
	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverridePerSystemInstanceCountSettings"), { TEXT("bCullPerSystemMaxInstanceCount"), TEXT("MaxSystemInstances") });
	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverrideVisibilitySettings"), { TEXT("VisibilityCulling") });
	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverrideGlobalBudgetScalingSettings"), { TEXT("BudgetScaling") });
	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverrideCullProxySettings"), { TEXT("CullProxyMode"), TEXT("MaxSystemProxies") });
}

//////////////////////////////////////////////////////////////////////////

void FNiagaraEmitterScalabilityOverrideCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
	[
		InPropertyHandle->CreatePropertyNameWidget()
	];
	HeaderRow.ValueContent()
	[
		InPropertyHandle->CreatePropertyValueWidget()
	];
}

void FNiagaraEmitterScalabilityOverrideCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace NiagaraTypeCustomizationsPrivate;

	AddScalabilityOverrideGroup(PropertyHandle, ChildBuilder, TEXT("bOverrideSpawnCountScale"), { TEXT("Platforms"), TEXT("bScaleSpawnCount"), TEXT("SpawnCountScale") });

	// Platform set conflicts only consider applied overrides, so rebuild to refresh every override's conflict warnings
	TSharedPtr<IPropertyHandle> ApplyOverrideProperty = PropertyHandle->GetChildHandle(TEXT("bOverrideSpawnCountScale"));
	TWeakPtr<IPropertyUtilities> WeakPropertyUtilities = CustomizationUtils.GetPropertyUtilities();
	if (ApplyOverrideProperty.IsValid())
	{
		ApplyOverrideProperty->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda(
			[WeakPropertyUtilities]()
			{
				if (TSharedPtr<IPropertyUtilities> PropertyUtilities = WeakPropertyUtilities.Pin())
				{
					PropertyUtilities->RequestForceRefresh();
				}
			}
		));
	}
}

//////////////////////////////////////////////////////////////////////////

class SNiagaraRawVariableTypeSelectMenu : public SNiagaraParameterMenu
{
public:
	//DECLARE_DELEGATE_RetVal_OneParam(bool, FOnAllowMakeType, const FNiagaraTypeDefinition&);

	SLATE_BEGIN_ARGS(SNiagaraRawVariableTypeSelectMenu)
		: _AutoExpandMenu(false)
	{}
	//~ Begin Required Args
	SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, PropertyHandle)
	SLATE_ARGUMENT(FNiagaraVariable*, VarToModify)
	//~ End Required Args
	SLATE_ARGUMENT(bool, AutoExpandMenu)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs);

protected:
	virtual void CollectAllActions(FGraphActionListBuilderBase& OutAllActions) override;

private:
	TSharedPtr<IPropertyHandle> PropertyHandle;
	FNiagaraVariable* VarToModify;
};


void SNiagaraRawVariableTypeSelectMenu::Construct(const FArguments& InArgs)
{
	checkf(InArgs._VarToModify != nullptr, TEXT("Tried to construct change var type menu without valid var ptr!"));
	this->PropertyHandle = InArgs._PropertyHandle;
	this->VarToModify = InArgs._VarToModify;

	SNiagaraParameterMenu::FArguments SuperArgs;
	SuperArgs._AutoExpandMenu = InArgs._AutoExpandMenu;
	SNiagaraParameterMenu::Construct(SuperArgs);
}

void SNiagaraRawVariableTypeSelectMenu::CollectAllActions(FGraphActionListBuilderBase& OutAllActions)
{
	FNiagaraMenuActionCollector Collector;

	TArray<FNiagaraTypeDefinition> Types;
	FNiagaraEditorUtilities::GetAllowedUserVariableTypes(Types);
	for (const FNiagaraTypeDefinition& Type : Types)
	{
		if(Type.IsDataInterface() || Type.GetClass())
		{
			continue;
		}

		FNiagaraVariable DefaultVar(Type, FName(*Type.GetName()));
		FNiagaraEditorUtilities::ResetVariableToDefaultValue(DefaultVar);

		FText Category = FNiagaraEditorUtilities::GetVariableTypeCategory(DefaultVar);
		const FText DisplayName = Type.GetNameText();
		const FText Tooltip = Type.GetNameText();
		TSharedPtr<FNiagaraMenuAction> Action(new FNiagaraMenuAction(
			Category, DisplayName, Tooltip, 0, FText::GetEmpty(),
			FNiagaraMenuAction::FOnExecuteStackAction::CreateLambda(
			[Var=VarToModify, PropHandle=PropertyHandle, Type]()
			{
				FScopedTransaction Transaction(LOCTEXT("Set Raw Niagara Variable Type", "Set Variable Type"));
				check(Var);
				check(PropHandle.IsValid());
				TArray<UObject*> Objects;
				PropHandle->GetOuterObjects(Objects);
				for (UObject* Obj : Objects)
				{
					Obj->Modify();
				}

				PropHandle->NotifyPreChange();
				Var->SetType(Type);
				PropHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
				PropHandle->NotifyFinishedChangingProperties();
			}
		)));

		Collector.AddAction(Action, 0);
	}

	Collector.AddAllActionsTo(OutAllActions);
}
// Copy of private SConstrainedBox defined in PropertyEditor/Private/SConstrainedBox.h
class SNiagaraConstrainedBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraConstrainedBox) {}
	SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_ATTRIBUTE(TOptional<float>, MinWidth)
		SLATE_ATTRIBUTE(TOptional<float>, MaxWidth)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
	{
		MinWidth = InArgs._MinWidth;
		MaxWidth = InArgs._MaxWidth;

		ChildSlot
			[
				InArgs._Content.Widget
			];
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		const float MinWidthVal = MinWidth.Get().Get(0.0f);
		const float MaxWidthVal = MaxWidth.Get().Get(0.0f);

		if (MinWidthVal == 0.0f && MaxWidthVal == 0.0f)
		{
			return SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier);
		}
		else
		{
			FVector2D ChildSize(ChildSlot.GetWidget()->GetDesiredSize());

			double XVal = FMath::Max(MinWidthVal, ChildSize.X);
			if (MaxWidthVal > MinWidthVal)
			{
				XVal = FMath::Min(MaxWidthVal, XVal);
			}

			return FVector2D(XVal, ChildSize.Y);
		}
	}

private:
	TAttribute< TOptional<float> > MinWidth;
	TAttribute< TOptional<float> > MaxWidth;
};

void FNiagaraVariableDetailsCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	
}

void FNiagaraVariableDetailsCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	TSharedPtr<IPropertyHandle> NameHandle = PropertyHandle->GetChildHandle(TEXT("Name"));
	TSharedPtr<IPropertyHandle> TypeDefHandleHandle = PropertyHandle->GetChildHandle(TEXT("TypeDefHandle"));

	FDetailWidgetRow& Row = ChildBuilder.AddCustomRow(FText::GetEmpty());

	TArray<UObject*> Objects;
	PropertyHandle->GetOuterObjects(Objects);
	if (Objects.Num() > 1)
	{
		Row.NameContent()
			[
				PropertyHandle->CreatePropertyNameWidget()
			];
		Row.ValueContent()
			[
				PropertyHandle->CreatePropertyValueWidget()
			];
	}
	else
	{
		void* VarPtr = nullptr;
		if (PropertyHandle->GetValueData(VarPtr) == FPropertyAccess::Success)
		{
			bool bEnforceUniqueName = PropertyHandle->HasMetaData(TEXT("EnforceUniqueNames"));
			FNiagaraVariable* Variable = static_cast<FNiagaraVariable*>(VarPtr);

			Row.NameContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("DataChannelVarNameText", "Name: "))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 4.0f, 4.0f, 4.0f)
				[
					SNew(SNiagaraConstrainedBox)
					.MinWidth(150.0f)
					[
						SNew( SEditableTextBox )
						.Text_Lambda([NameHandle]() -> FText { FText OutText; NameHandle->GetValueAsDisplayText(OutText); return OutText; })
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.SelectAllTextWhenFocused(true)
						.ClearKeyboardFocusOnCommit(false)
						.MaximumLength(NAME_SIZE-1)
						.OnTextCommitted_Lambda([NameHandle](const FText& NewName, ETextCommit::Type)
						{
							FScopedTransaction Transaction(LOCTEXT("ChangeVarName", "Change variable name"));
							TArray<UObject*> OuterObjects;
							NameHandle->GetOuterObjects(OuterObjects);
							for (UObject* OuterObj : OuterObjects)
							{
								OuterObj->Modify();
							}
							NameHandle->SetValue(FName(NewName.ToString()));
						} )
						.OnVerifyTextChanged_Lambda([bEnforceUniqueName, PropertyHandle](const FText& InNewText, FText& OutErrorMessage) -> bool
						{
							// if necessary, validate that the entered name is unique among all entries of the variable array
							if (!bEnforceUniqueName)
							{
								return true;
							}
							FName NewName = FName(InNewText.ToString());
							if (TSharedPtr<IPropertyHandle> Handle = PropertyHandle->GetParentHandle())
							{
								if (TSharedPtr<IPropertyHandleArray> PropertyHandleArray = Handle->AsArray())
								{
									uint32 NumElements;
									PropertyHandleArray->GetNumElements(NumElements);
									bool bNewNameValid = true;
									for (uint32 i = 0; i < NumElements; i++)
									{
										TSharedRef<IPropertyHandle> ElementHandle = PropertyHandleArray->GetElement(i);
										void* VarPtr = nullptr;
										if (!ElementHandle->IsSamePropertyNode(PropertyHandle) && ElementHandle->GetValueData(VarPtr) == FPropertyAccess::Success)
										{
											if (NewName == static_cast<FNiagaraVariable*>(VarPtr)->GetName())
											{
												bNewNameValid = false;
												break;
											}
										}
									}
									if (!bNewNameValid)
									{
										OutErrorMessage = LOCTEXT("DuplicateNameError", "Variable name has to be unique!");
										return false;
									}
								}
							}
							return true;
						})
						.SelectAllTextOnCommit( true )
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 2.0f, 4.0f, 2.0f)
				[
					SNew(SNiagaraConstrainedBox)
					.MinWidth(150.0f)
					[
						PropertyHandle->CreateDefaultPropertyButtonWidgets()
					]
				]
			];
			
			Row.ValueContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 2.0f, 0)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("DataChannelVarTypeText", "Type: "))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(2.0f)
				[
					SNew(SComboButton)
					.HasDownArrow(true)
					.ContentPadding(0)
					.OnGetMenuContent(this, &FNiagaraVariableDetailsCustomization::GetTypeMenu, TypeDefHandleHandle, Variable)
					.ButtonContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.HAlign(HAlign_Center)
						.AutoWidth()
						[
							SNew(SImage)
							.ColorAndOpacity_Lambda([Variable]() {return UEdGraphSchema_Niagara::GetTypeColor(Variable->GetType());})
							.Image(FNiagaraEditorStyle::Get().GetBrush("NiagaraEditor.Module.TypeIconPill"))
						]
						+ SHorizontalBox::Slot()
						.Padding(4, 2, 2, 2)
						[
							SNew(STextBlock)
							.MinDesiredWidth(150)
							.Text_Lambda([Variable] {return Variable ? Variable->GetType().GetNameText() : FText::GetEmpty(); })
							.Font(IDetailLayoutBuilder::GetDetailFont())
						]
					]
				]
			];
		}
	}
}

TSharedRef<SWidget> FNiagaraVariableDetailsCustomization::GetTypeMenu(TSharedPtr<IPropertyHandle> InPropertyHandle, FNiagaraVariable* Var)
{
	return SNew(SNiagaraRawVariableTypeSelectMenu)
	.PropertyHandle(InPropertyHandle)
	.VarToModify(Var);
}

void FNiagaraDataChannelVariableDetailsCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

void FNiagaraDataChannelVariableDetailsCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	TSharedPtr<IPropertyHandle> NameHandle = PropertyHandle->GetChildHandle(TEXT("Name"));
	TSharedPtr<IPropertyHandle> TypeDefHandleHandle = PropertyHandle->GetChildHandle(TEXT("TypeDefHandle"));

	FDetailWidgetRow& Row = ChildBuilder.AddCustomRow(FText::GetEmpty());

	TArray<UObject*> Objects;
	PropertyHandle->GetOuterObjects(Objects);
	if (Objects.Num() > 1)
	{
		Row.NameContent()
			[
				PropertyHandle->CreatePropertyNameWidget()
			];
		Row.ValueContent()
			[
				PropertyHandle->CreatePropertyValueWidget()
			];
	}
	else
	{
		void* VarPtr = nullptr;
		if (PropertyHandle->GetValueData(VarPtr) == FPropertyAccess::Success)
		{
			bool bEnforceUniqueName = PropertyHandle->HasMetaData(TEXT("EnforceUniqueNames"));
			FNiagaraDataChannelVariable* Variable = static_cast<FNiagaraDataChannelVariable*>(VarPtr);

			Row.NameContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("DataChannelVarNameText", "Name: "))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 4.0f, 4.0f, 4.0f)
				[
					SNew(SNiagaraConstrainedBox)
					.MinWidth(150.0f)
					[
						SNew( SEditableTextBox )
						.Text_Lambda([NameHandle]() -> FText { FText OutText; NameHandle->GetValueAsDisplayText(OutText); return OutText; })
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.SelectAllTextWhenFocused(true)
						.ClearKeyboardFocusOnCommit(false)
						.MaximumLength(NAME_SIZE-1)
						.OnTextCommitted_Lambda([NameHandle](const FText& NewName, ETextCommit::Type)
						{
							FScopedTransaction Transaction(LOCTEXT("ChangeVarName", "Change variable name"));
							TArray<UObject*> OuterObjects;
							NameHandle->GetOuterObjects(OuterObjects);
							for (UObject* OuterObj : OuterObjects)
							{
								OuterObj->Modify();
							}
							NameHandle->SetValue(FName(NewName.ToString()));
						} )
						.OnVerifyTextChanged_Lambda([bEnforceUniqueName, PropertyHandle](const FText& InNewText, FText& OutErrorMessage) -> bool
						{
							// if necessary, validate that the entered name is unique among all entries of the variable array
							if (!bEnforceUniqueName)
							{
								return true;
							}
							FName NewName = FName(InNewText.ToString());
							if (TSharedPtr<IPropertyHandle> Handle = PropertyHandle->GetParentHandle())
							{
								if (TSharedPtr<IPropertyHandleArray> PropertyHandleArray = Handle->AsArray())
								{
									uint32 NumElements;
									PropertyHandleArray->GetNumElements(NumElements);
									bool bNewNameValid = true;
									for (uint32 i = 0; i < NumElements; i++)
									{
										TSharedRef<IPropertyHandle> ElementHandle = PropertyHandleArray->GetElement(i);
										void* VarPtr = nullptr;
										if (!ElementHandle->IsSamePropertyNode(PropertyHandle) && ElementHandle->GetValueData(VarPtr) == FPropertyAccess::Success)
										{
											if (NewName == static_cast<FNiagaraVariable*>(VarPtr)->GetName())
											{
												bNewNameValid = false;
												break;
											}
										}
									}
									if (!bNewNameValid)
									{
										OutErrorMessage = LOCTEXT("DuplicateNameError", "Variable name has to be unique!");
										return false;
									}
								}
							}
							return true;
						})
						.SelectAllTextOnCommit( true )
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 2.0f, 4.0f, 2.0f)
				[
					SNew(SNiagaraConstrainedBox)
					.MinWidth(150.0f)
					[
						PropertyHandle->CreateDefaultPropertyButtonWidgets()
					]
				]
			];
			
			Row.ValueContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0, 0, 2.0f, 0)
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("DataChannelVarTypeText", "Type: "))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(2.0f)
				[
					SAssignNew(ChangeTypeButton, SComboButton)
					.HasDownArrow(true)
					.ContentPadding(0)
					.OnGetMenuContent(this, &FNiagaraDataChannelVariableDetailsCustomization::GetTypeMenu, TypeDefHandleHandle, Variable)
					.ButtonContent()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.HAlign(HAlign_Center)
						.AutoWidth()
						[
							SNew(SImage)
							.ColorAndOpacity_Lambda([Variable]() {return UEdGraphSchema_Niagara::GetTypeColor(Variable->GetType());})
							.Image(FNiagaraEditorStyle::Get().GetBrush("NiagaraEditor.Module.TypeIconPill"))
						]
						+ SHorizontalBox::Slot()
						.Padding(4, 2, 2, 2)
						[
							SNew(STextBlock)
							.MinDesiredWidth(150)
							.Text_Lambda([Variable] {return Variable ? Variable->GetType().GetNameText() : FText::GetEmpty(); })
							.Font(IDetailLayoutBuilder::GetDetailFont())
						]
					]
				]
			];
		}
	}
}

class SNiagaraDataChannelTypeSelectMenu : public SNiagaraParameterMenu
{
public:
	//DECLARE_DELEGATE_RetVal_OneParam(bool, FOnAllowMakeType, const FNiagaraTypeDefinition&);

	SLATE_BEGIN_ARGS(SNiagaraDataChannelTypeSelectMenu)
		: _AutoExpandMenu(false)
	{}
	//~ Begin Required Args
	SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, PropertyHandle)
	SLATE_ARGUMENT(FNiagaraDataChannelVariable*, VarToModify)
	//~ End Required Args
	SLATE_ARGUMENT(bool, AutoExpandMenu)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs);

protected:
	virtual void CollectAllActions(FGraphActionListBuilderBase& OutAllActions) override;

private:
	TSharedPtr<IPropertyHandle> PropertyHandle;
	FNiagaraDataChannelVariable* VarToModify = nullptr;
};


void SNiagaraDataChannelTypeSelectMenu::Construct(const FArguments& InArgs)
{
	checkf(InArgs._VarToModify != nullptr, TEXT("Tried to construct change var type menu without valid var ptr!"));
	this->PropertyHandle = InArgs._PropertyHandle;
	this->VarToModify = InArgs._VarToModify;

	SNiagaraParameterMenu::FArguments SuperArgs;
	SuperArgs._AutoExpandMenu = InArgs._AutoExpandMenu;
	SNiagaraParameterMenu::Construct(SuperArgs);
}

void SNiagaraDataChannelTypeSelectMenu::CollectAllActions(FGraphActionListBuilderBase& OutAllActions)
{
	FNiagaraMenuActionCollector Collector;

	TArray<FNiagaraTypeDefinition> Types;
	FNiagaraEditorUtilities::GetAllowedUserVariableTypes(Types);
	for (FNiagaraTypeDefinition& Type : Types)
	{
		if (!FNiagaraDataChannelVariable::IsAllowedType(Type))
		{
			continue;
		}
		Type = FNiagaraDataChannelVariable::ToDataChannelType(Type);

		FText Category = FNiagaraEditorUtilities::GetTypeDefinitionCategory(Type);
		const FText DisplayName = Type.GetNameText();
		const FText Tooltip = Type.GetNameText();
		TSharedPtr<FNiagaraMenuAction> Action(new FNiagaraMenuAction(
			Category, DisplayName, Tooltip, 0, FText::GetEmpty(),
			FNiagaraMenuAction::FOnExecuteStackAction::CreateLambda(
			[Var=VarToModify, PropHandle=PropertyHandle, Type]()
			{
				FScopedTransaction Transaction(LOCTEXT("Set Raw Niagara Variable Type", "Set Variable Type"));
				check(Var);
				check(PropHandle.IsValid());
				TArray<UObject*> Objects;
				PropHandle->GetOuterObjects(Objects);
				for (UObject* Obj : Objects)
				{
					Obj->Modify();
				}

				PropHandle->NotifyPreChange();
				Var->SetType(Type);
				Var->Version = FGuid::NewGuid();
				PropHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
				PropHandle->NotifyFinishedChangingProperties();
			}
		)));

		Collector.AddAction(Action, 0);
	}

	Collector.AddAllActionsTo(OutAllActions);
}

TSharedRef<SWidget> FNiagaraDataChannelVariableDetailsCustomization::GetTypeMenu(TSharedPtr<IPropertyHandle> InPropertyHandle, FNiagaraDataChannelVariable* Var)
{
	TSharedRef<SNiagaraDataChannelTypeSelectMenu> TypeSelectMenu = SNew(SNiagaraDataChannelTypeSelectMenu)
	.PropertyHandle(InPropertyHandle)
	.VarToModify(Var);

	ChangeTypeButton->SetMenuContentWidgetToFocus(TypeSelectMenu->GetSearchBox());
	
	return TypeSelectMenu;
}

void FNDCAccessContextDetailsCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];
	HeaderRow.ValueContent()
		[
			PropertyHandle->CreatePropertyValueWidget()
		];
}

void FNDCAccessContextDetailsCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	bool bShowInputContext = true;
	bool bShowOutputContext = false;

	//Walk up our parent chain until we get to a FNDCAccessContextInst and check it's meta data.
	TSharedPtr<IPropertyHandle> ParentPtr = PropertyHandle->GetParentHandle();
	while(ParentPtr.IsValid())
	{
		if (const FStructProperty* StructProp = CastField<FStructProperty>(ParentPtr->GetProperty()))
		{
			UScriptStruct* ParentStruct = StructProp->Struct;
			if (ParentStruct == FNDCAccessContextInst::StaticStruct())
			{
				bShowInputContext = PropertyHandle->HasMetaData(TEXT("ShowNDCAccessContextInput"));
				bShowOutputContext = PropertyHandle->HasMetaData(TEXT("ShowNDCAccessContextOutput"));

				if (!bShowInputContext && !bShowOutputContext)
				{
					//If neither are set then assume the user has neglected to add the meta tags so just show input only.
					bShowInputContext = true;
					bShowOutputContext = false;
				}
				break;
			}
		}

		ParentPtr = ParentPtr->GetParentHandle();
	}

	uint32 NumAccessContextChildren = 0;
	PropertyHandle->GetNumChildren(NumAccessContextChildren);

	for(uint32 ChildIdx = 0; ChildIdx < NumAccessContextChildren; ++ChildIdx)
	{
		TSharedPtr<IPropertyHandle> ChildPropertyHandle = PropertyHandle->GetChildHandle(ChildIdx);
		if(!ChildPropertyHandle.IsValid())
		{
			continue;
		}
		FProperty* ChildProperty = ChildPropertyHandle->GetProperty();
		if(!ChildProperty)
		{
			continue;
		}

		bool bIsInputContext = ChildPropertyHandle->HasMetaData(TEXT("NDCAccessContextInput")) && !ChildPropertyHandle->GetProperty()->HasAnyPropertyFlags(CPF_Transient);//Don't show transients in details panels.
		bool bIsOutputContext = ChildPropertyHandle->HasMetaData(TEXT("NDCAccessContextOutput"));
		if(!bIsInputContext && !bIsOutputContext)
		{
			//If neither are set then assume the user has neglected to add the meta tags so just show everything.
			//A cluttered details display is better than an empty one.
			bIsInputContext = true;
			bIsOutputContext = true;
		}

		if((bShowInputContext && bIsInputContext) || (bShowOutputContext && bIsOutputContext))
		{
			ChildBuilder.AddProperty(ChildPropertyHandle.ToSharedRef());
		}
	}
}


void FNiagaraDataChannelReferenceDetailsCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		];
	HeaderRow.ValueContent()
		[
			PropertyHandle->CreatePropertyValueWidget()
		];
}

void FNiagaraDataChannelReferenceDetailsCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyPtr = PropertyHandle.ToSharedPtr();

	uint32 NumChildren = 0;
	PropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIdx = 0; ChildIdx < NumChildren; ++ChildIdx)
	{
		TSharedPtr<IPropertyHandle> ChildPropertyHandle = PropertyHandle->GetChildHandle(ChildIdx);
		if (!ChildPropertyHandle.IsValid())
		{
			continue;
		}
		FProperty* ChildProperty = ChildPropertyHandle->GetProperty();
		if (!ChildProperty)
		{
			continue;
		}

		ChildBuilder.AddProperty(ChildPropertyHandle.ToSharedRef());

		ChildPropertyHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateSP(this, &FNiagaraDataChannelReferenceDetailsCustomization::OnValueChanged));
	}
}

void FNiagaraDataChannelReferenceDetailsCustomization::OnValueChanged()
{
	void* DataPtr = nullptr;
	if (PropertyPtr.IsValid() && PropertyPtr->GetValueData(DataPtr) == FPropertyAccess::Success)
	{
		FNiagaraDataChannelReference* ValuePtr = static_cast<FNiagaraDataChannelReference*>(DataPtr);
		ValuePtr->OnValueChanged();
	}
}

#undef LOCTEXT_NAMESPACE

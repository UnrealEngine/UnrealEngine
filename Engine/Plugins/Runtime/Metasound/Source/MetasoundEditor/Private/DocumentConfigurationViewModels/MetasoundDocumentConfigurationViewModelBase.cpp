// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DocumentConfigurationViewModels/MetasoundDocumentConfigurationViewModelBase.h"
#include "MetasoundFrontendDocumentModifyDelegates.h"
#include "View/MVVMView.h"


void UMetaSoundDocumentConfigurationViewModelBase::ConstructWidgetViewModel(
	UUserWidget* UserWidget,
	UMetaSoundBuilderBase& InBuilder,
	TConstStructView<FMetaSoundFrontendDocumentConfiguration> Config,
	TSubclassOf<UMetaSoundDocumentConfigurationViewModelBase> VMClass)
{
	using namespace Metasound::Engine;

	if (!UserWidget)
	{
		return;
	}

	UMVVMView* View = UserWidget->GetExtension<UMVVMView>();
	const UScriptStruct* ConfigStruct = Config.GetScriptStruct();
	
	if (View && ConfigStruct && VMClass.Get() != nullptr)
	{
		if (UMetaSoundDocumentConfigurationViewModelBase* ViewModel = NewObject<UMetaSoundDocumentConfigurationViewModelBase>(GetTransientPackage(), VMClass))
		{
			if (ViewModel->IsSupportedConfiguration(*ConfigStruct))
			{
				ViewModel->Initialize(&InBuilder);
				View->SetViewModelByClass(ViewModel);
			}
		}
	}
}

bool UMetaSoundDocumentConfigurationViewModelBase::IsSupportedConfiguration(const UScriptStruct& InStruct) const
{
	return true;
}

void UMetaSoundDocumentConfigurationViewModelBase::Initialize(UMetaSoundBuilderBase* InBuilder)
{
	using namespace Metasound::Frontend;
	Builder = InBuilder;

	BuilderListener = MakeShared<FBuilderListener>(this);
	Builder->AddTransactionListener(BuilderListener->AsShared());

	Reload();
}

void UMetaSoundDocumentConfigurationViewModelBase::Reload()
{
}

void UMetaSoundDocumentConfigurationViewModelBase::FBuilderListener::OnBuilderReloaded(Metasound::Frontend::FDocumentModifyDelegates& OutDelegates)
{
	if (TStrongObjectPtr<UMetaSoundDocumentConfigurationViewModelBase> PinnedParent = Parent.Pin())
	{
		PinnedParent->Reload();
	}

	OutDelegates.OnDocumentConfigurationChanged.Remove(ConfigChangeDelegateHandle);
	ConfigChangeDelegateHandle = OutDelegates.OnDocumentConfigurationChanged.AddSP(this, &UMetaSoundDocumentConfigurationViewModelBase::FBuilderListener::OnConfigChanged);
}

void UMetaSoundDocumentConfigurationViewModelBase::FBuilderListener::OnConfigChanged(const Metasound::Frontend::FDocumentConfigChangedArgs& InArgs)
{
	using namespace Metasound::Frontend;

	// Property change covered by config's direct property changed delegate
	// Covers if the whole struct is replaced, in which case just re-initialize
	// or if editor transaction stack has been rolled forward or back.
	if (InArgs.Type != Metasound::Frontend::EDocumentConfigChangeType::Property)
	{
		if (TStrongObjectPtr<UMetaSoundDocumentConfigurationViewModelBase> PinnedParent = Parent.Pin())
		{
			if (UMetaSoundBuilderBase* ThisBuilder = PinnedParent->Builder.Get())
			{
				FMetaSoundFrontendDocumentBuilder& DocBuilder = ThisBuilder->GetBuilder();
				TConstStructView<FDocumentConfiguration> DocConfig = DocBuilder.GetConstDocumentConfiguration();
				if (const UScriptStruct* ScriptStruct = DocConfig.GetScriptStruct();
					ScriptStruct && PinnedParent->IsSupportedConfiguration(*ScriptStruct))
				{
					PinnedParent->Reload();
				}
				else
				{
					// Builder is now associated with MetaSound that no longer supports this configuration, so stop listening.
					// This UObject (and owning object, likely an associated UUserWidget) will be GC'ed at an indeterminate
					// later point.
					DocBuilder.GetDocumentDelegates().OnDocumentConfigurationChanged.Remove(ConfigChangeDelegateHandle);
				}
			}
		}
	}
}

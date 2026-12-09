// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CascadeNiagaraConverterV2Module.h"

#include "CascadeConvOptions.h"
#include "CascadeToNiagaraConverterV2.h"
#include "Tools/CascadeConvConversionReport.h"
#include "UI/SCascadeConvertOptionsDialog.h"
#include "UI/SCascadeConvWarningsWindow.h"

#include "ContentBrowserModule.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/ScopedSlowTask.h"
#include "NiagaraMessageManager.h"
#include "Particles/ParticleSystem.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

IMPLEMENT_MODULE(FCascadeNiagaraConverterV2Module, CascadeNiagaraConverterV2);
DEFINE_LOG_CATEGORY(LogFXConverterV2);

#define LOCTEXT_NAMESPACE "CascadeNiagaraConverterV2Module"

const FName FCascadeConvMessageTopics::VerboseConversionEventTopicName = "VerboseConversionEventV2";
const FName FCascadeConvMessageTopics::ConversionEventTopicName = "ConversionEventV2";

void FCascadeNiagaraConverterV2Module::StartupModule()
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	TArray<FContentBrowserMenuExtender_SelectedAssets>& MenuExtenders = ContentBrowserModule.GetAllAssetViewContextMenuExtenders();
	MenuExtenders.Add(FContentBrowserMenuExtender_SelectedAssets::CreateStatic(&FCascadeNiagaraConverterV2Module::OnExtendContentBrowserAssetSelectionMenu));
	ContentBrowserExtenderDelegateHandle = MenuExtenders.Last().GetHandle();

	if (FNiagaraMessageManager* MessageManager = FNiagaraMessageManager::Get())
	{
		MessageManager->RegisterMessageTopic(FCascadeConvMessageTopics::VerboseConversionEventTopicName);
		MessageManager->RegisterMessageTopic(FCascadeConvMessageTopics::ConversionEventTopicName);
		MessageManager->RegisterAdditionalMessageLogTopic(FCascadeConvMessageTopics::ConversionEventTopicName);
	}
}

void FCascadeNiagaraConverterV2Module::ShutdownModule()
{
	// Remove the content-browser context-menu extender so the ContentBrowser doesn't retain a delegate bound to this
	// module's code after it unloads (stale-call crash + leaked entry on reload).
	if (ContentBrowserExtenderDelegateHandle.IsValid())
	{
		if (FContentBrowserModule* ContentBrowserModule = FModuleManager::GetModulePtr<FContentBrowserModule>(TEXT("ContentBrowser")))
		{
			ContentBrowserModule->GetAllAssetViewContextMenuExtenders().RemoveAll(
				[this](const FContentBrowserMenuExtender_SelectedAssets& Delegate) { return Delegate.GetHandle() == ContentBrowserExtenderDelegateHandle; });
		}
		ContentBrowserExtenderDelegateHandle.Reset();
	}
}

TSharedRef<FExtender> FCascadeNiagaraConverterV2Module::OnExtendContentBrowserAssetSelectionMenu(const TArray<FAssetData>& SelectedAssets)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();

	Extender->AddMenuExtension(
		"GetAssetActions",
		EExtensionHook::After,
		nullptr,
		FMenuExtensionDelegate::CreateStatic(&AddMenuExtenderConvertEntry, SelectedAssets));

	return Extender;
}

void FCascadeNiagaraConverterV2Module::AddMenuExtenderConvertEntry(FMenuBuilder& MenuBuilder, TArray<FAssetData> SelectedAssets)
{
	if (SelectedAssets.Num() == 0)
	{
		return;
	}

	TArray<UParticleSystem*> CascadeSystems;
	for (const FAssetData& SelectedAsset : SelectedAssets)
	{
		if (!SelectedAsset.IsInstanceOf(UParticleSystem::StaticClass()))
		{
			return;
		}
		CascadeSystems.Add(static_cast<UParticleSystem*>(SelectedAsset.GetAsset()));
	}

	MenuBuilder.AddMenuEntry(
		LOCTEXT("ConvertToNiagaraSystemV2", "Convert To Niagara System (V2)"),
		LOCTEXT("ConvertToNiagaraSystemV2_Tooltip", "Duplicate and convert the selected Cascade Systems to equivalent Niagara Systems using the C++ V2 converter."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateStatic(&FCascadeNiagaraConverterV2Module::ExecuteConvert, CascadeSystems)));
}

void FCascadeNiagaraConverterV2Module::ExecuteConvert(TArray<UParticleSystem*> CascadeSystems)
{
	// Ask for conversion options up front (applies to the whole selection); cancel aborts the whole batch.
	TSharedRef<SCascadeConvertOptionsDialog> OptionsDialog = SNew(SCascadeConvertOptionsDialog);
	if (OptionsDialog->ShowModal() != EAppReturnType::Ok)
	{
		return;
	}
	const FCascadeConvOptions Options = OptionsDialog->GetOptions();

	const double StartTime = FPlatformTime::Seconds();
	TArray<FCascadeConvConversionReport> Reports;
	Reports.SetNum(Options.bShowWarningsWindow ? CascadeSystems.Num() : 0);

	FScopedSlowTask SlowTask(static_cast<float>(CascadeSystems.Num()), LOCTEXT("ConvertingSystemsV2", "Converting Cascade systems to Niagara (V2)..."));
	SlowTask.MakeDialog();
	for (int32 Index = 0; Index < CascadeSystems.Num(); ++Index)
	{
		UParticleSystem* CascadeSystem = CascadeSystems[Index];
		SlowTask.EnterProgressFrame(1.0f, FText::Format(LOCTEXT("ConvertingSystemV2Fmt", "Converting {0}..."), FText::FromString(CascadeSystem != nullptr ? CascadeSystem->GetName() : TEXT("?"))));
		FCascadeConvConversionReport* Report = Options.bShowWarningsWindow ? &Reports[Index] : nullptr;
		FCascadeToNiagaraConverterV2::ConvertSystem(CascadeSystem, TEXT("_ConvertedV2"), Report, Options);
	}
	UE_LOGF(LogFXConverterV2, Log, "V2 conversion of %d system(s) took %.2fs.", CascadeSystems.Num(), FPlatformTime::Seconds() - StartTime);

	if (Options.bShowWarningsWindow)
	{
		SCascadeConvWarningsWindow::Show(Reports);
	}
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CascadeToNiagaraConverterModule.h"
#include "ContentBrowserModule.h"
#include "IPythonScriptPlugin.h"
#include "NiagaraAnalytics.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "NiagaraMessageManager.h"
#include "NiagaraStackGraphUtilitiesAdapterLibrary.h"
#include "PythonScriptTypes.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

IMPLEMENT_MODULE(ICascadeToNiagaraConverterModule, CascadeToNiagaraConverter);
DEFINE_LOG_CATEGORY(LogFXConverter);

#define LOCTEXT_NAMESPACE "CascadeToNiagaraConverterModule"


const FName FNiagaraConverterMessageTopics::VerboseConversionEventTopicName = "VerboseConversionEvent";
const FName FNiagaraConverterMessageTopics::ConversionEventTopicName = "ConversionEvent";

void ICascadeToNiagaraConverterModule::StartupModule()
{
	FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
	ContentBrowserModule.GetAllAssetViewContextMenuExtenders().Add(FContentBrowserMenuExtender_SelectedAssets::CreateStatic(&ICascadeToNiagaraConverterModule::OnExtendContentBrowserAssetSelectionMenu));
	FNiagaraMessageManager* MessageManager = FNiagaraMessageManager::Get();
	MessageManager->RegisterMessageTopic(FNiagaraConverterMessageTopics::VerboseConversionEventTopicName);
	MessageManager->RegisterMessageTopic(FNiagaraConverterMessageTopics::ConversionEventTopicName);
	MessageManager->RegisterAdditionalMessageLogTopic(FNiagaraConverterMessageTopics::ConversionEventTopicName);
}

void ICascadeToNiagaraConverterModule::ShutdownModule()
{
}

TSharedRef<FExtender> ICascadeToNiagaraConverterModule::OnExtendContentBrowserAssetSelectionMenu(const TArray<FAssetData>& SelectedAssets)
{
	TSharedRef<FExtender> Extender = MakeShared<FExtender>();

	Extender->AddMenuExtension(
		"GetAssetActions",
		EExtensionHook::After,
		nullptr,
		FMenuExtensionDelegate::CreateStatic(&AddMenuExtenderConvertEntry, SelectedAssets)
		);

	return Extender;
}

void ICascadeToNiagaraConverterModule::AddMenuExtenderConvertEntry(FMenuBuilder& MenuBuilder, TArray<FAssetData> SelectedAssets)
{
	if (SelectedAssets.Num() > 0)
	{
		// check that all selected assets are cascade systems.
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
			LOCTEXT("ConvertToNiagaraSystem", "Convert To Niagara System"),
			LOCTEXT("ConvertToNiagaraSystem_Tooltip", "Duplicate and convert the selected Cascade Systems to equivalent Niagara Systems."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateStatic(&ExecuteConvertCascadeSystemToNiagaraSystem, CascadeSystems))
		);
	}
}

void ICascadeToNiagaraConverterModule::ExecuteConvertCascadeSystemToNiagaraSystem(TArray<UParticleSystem*> CascadeSystems)
{
	UConvertCascadeToNiagaraResults* Results = NewObject<UConvertCascadeToNiagaraResults>();

	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("CascadeToNiagaraConverter"));

	if (!Plugin.IsValid())
	{
		return;
	}

	const FString PythonScriptPath = FPaths::Combine(
		Plugin->GetBaseDir(),
		TEXT("Content"),
		TEXT("Python"),
		TEXT("ConvertCascadeToNiagara.py"));

	bool bCancelled = false;
	bool bSuccess = true;
	double StartTime = FPlatformTime::Seconds();

	for (UParticleSystem* CascadeSystem : CascadeSystems)
	{
		if (!CascadeSystem)
		{
			continue;
		}

		Results->Init();

		FPythonCommandEx PythonCommand;
		PythonCommand.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;

		PythonCommand.Command = PythonScriptPath;
		PythonCommand.Command.Append(TEXT(" "));
		PythonCommand.Command.Append(CascadeSystem->GetPathName());
		PythonCommand.Command.Append(TEXT(" "));
		PythonCommand.Command.Append(Results->GetPathName());

		IPythonScriptPlugin::Get()->ExecPythonCommandEx(PythonCommand);

		if (Results->bCancelledByUser)
		{
			bCancelled = true;
			break;
		}

		if (Results->bCancelledByPythonError)
		{
			bSuccess = false;
			break;
		}
	}

	TArray<FAnalyticsEventAttribute> Attributes;
	Attributes.Emplace(TEXT("DurationSeconds"), FPlatformTime::Seconds() - StartTime);
	Attributes.Emplace(TEXT("Cancelled"), bCancelled);
	Attributes.Emplace(TEXT("Error"), bSuccess == false);
	Attributes.Emplace(TEXT("AssetCount"), CascadeSystems.Num());

	NiagaraAnalytics::RecordEvent(TEXT("Cascade.Conversion"), Attributes);
}

#undef LOCTEXT_NAMESPACE //"CascadeToNiagaraConverterModule"

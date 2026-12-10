// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowToolsModule.h"

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowTemplateRegistry.h"
#include "DataflowToolsCommands.h"
#include "DataflowToolsStyle.h"
#include "Features/IModularFeatures.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Misc/Paths.h"
#include "ModelingModeToolExtensions.h"
#include "Modules/ModuleManager.h"
#include "Nodes/DataflowToolsMeshTerminalNode.h"
#include "Tools/DataflowTemplateTool.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "FDataflowToolsModule"

DEFINE_LOG_CATEGORY_STATIC(LogDataflowTools, Log, All);

namespace UE::DataflowTools::Private
{
	static void RegisterTemplates()
	{
		// More folders can be added with UDataflowSettings::TemplateEntries, class type DataflowTemplateTool
		FDataflowTemplateRegistry::Get().RegisterTemplateFolder(
			UDataflowTemplateTool::StaticClass(),
			{ .ContentFolder = TEXT("/DataflowTools/Templates") });

		FDataflowTemplateRegistry::Get().RegisterTemplateFolder(
			UDataflowTemplateTool::StaticClass(),
			{ .ContentFolder = FPaths::Combine(TEXT("/Game"), FPaths::DevelopersFolderName(), FPaths::GameUserDeveloperFolderName()) });
	}
}

void FDataflowToolsModule::StartupModule()
{
	FDataflowToolsStyle::Initialize();
	FDataflowToolsCommands::Register();

	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDataflowToolsMeshTerminalNode);
	UE::DataflowTools::Private::RegisterTemplates();

	IModularFeatures::Get().RegisterModularFeature(GetModularFeatureName(), this);
}

void FDataflowToolsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);

	FDataflowToolsCommands::Unregister();
	FDataflowToolsStyle::Shutdown();
}

FText FDataflowToolsModule::GetExtensionName()
{
	return LOCTEXT("ExtensionName", "Dataflow");
}

FText FDataflowToolsModule::GetToolSectionName()
{
	return LOCTEXT("SectionName", "Dataflow");
}

bool FDataflowToolsModule::GetExtensionExtendedInfo(FModelingModeExtensionExtendedInfo& InfoOut)
{
	InfoOut.ExtensionCommand = FDataflowToolsCommands::Get().BeginDataflowTools;
	return true;
}

void FDataflowToolsModule::GetExtensionTools(const FExtensionToolQueryInfo& InQueryInfo, TArray<FExtensionToolDescription>& OutTools)
{
	constexpr bool bAddDefaultBlankOption = false;
	const TArray<FDataflowTemplateOption> Templates =
		FDataflowTemplateRegistry::Get().GetTemplateOptions(UDataflowTemplateTool::StaticClass(), bAddDefaultBlankOption);

	for (const FDataflowTemplateOption& Template : Templates)
	{
		const UDataflow* const TemplateAsset = LoadObject<UDataflow>(nullptr, *Template.TemplateId.ToString());
		if (!TemplateAsset || !UDataflowTemplateTool::IsValidTemplate(*TemplateAsset))
		{
			bool bAlreadyReported = false;
			ReportedInvalidTemplates.Add(Template.TemplateId, &bAlreadyReported);
			if (!bAlreadyReported)
			{
				UE_LOGF(LogDataflowTools, Warning,
					"Skipping Dataflow tool template %ls: it needs a DataflowMesh variable and an active DataflowToolsMeshTerminal node.",
					*Template.TemplateId.ToString());
			}
			continue;
		}

		FExtensionToolDescription& DataflowToolInfo = OutTools.AddDefaulted_GetRef();
		DataflowToolInfo.ToolName = Template.DisplayName;
		DataflowToolInfo.ToolCommand = FDataflowToolsCommands::FindOrAddTemplateToolCommand(Template);

		if (!InQueryInfo.bIsInfoQueryOnly)
		{
			UDataflowTemplateToolBuilder* const ToolBuilder = NewObject<UDataflowTemplateToolBuilder>();
			ToolBuilder->TemplatePath = FSoftObjectPath(Template.TemplateId.ToString());
			DataflowToolInfo.ToolBuilder = ToolBuilder;
		}
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FDataflowToolsModule, DataflowTools)
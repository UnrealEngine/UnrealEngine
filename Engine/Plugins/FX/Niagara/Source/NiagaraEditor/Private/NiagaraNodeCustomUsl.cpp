// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraNodeCustomUsl.h"

#include "CustomCode/NiagaraCustomCodeCompiler.h"
#include "ContentBrowserModule.h"
#include "EdGraph/EdGraphNode.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraScript.h"
#include "ToolMenus.h"
#include "Widgets/Layout/SBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraNodeCustomUsl)

#define LOCTEXT_NAMESPACE "NiagaraNodeCustomUsl"

UNiagaraNodeCustomUsl::UNiagaraNodeCustomUsl(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Signature.Name = TEXT("Custom USL");
	FunctionDisplayName = Signature.Name.ToString();
}

FText UNiagaraNodeCustomUsl::GetTooltipText() const
{
	return LOCTEXT("CustomUslTooltip", "Runs code written in USL, a restricted subset of hlsl: math on the node's pins, locals, if/else and data interface calls.");
}

void UNiagaraNodeCustomUsl::SetDefaultCode()
{
	SetCode(TEXT("// Add inputs and outputs with the pins above, then assign every output, e.g.\n// Result = Input * 2.0;\n"));
}

namespace NiagaraNodeCustomUslPrivate
{
	void ImportFunctionScript(TWeakObjectPtr<UNiagaraNodeCustomUsl> WeakNode, const FAssetData& Asset)
	{
		FSlateApplication::Get().DismissAllMenus();
		UNiagaraNodeCustomUsl* Node = WeakNode.Get();
		const UNiagaraScript* Script = Cast<UNiagaraScript>(Asset.GetAsset());
		if (Node == nullptr || Script == nullptr)
		{
			return;
		}
		UE::Niagara::CustomCode::FImportedFunction Function;
		FText Error;
		if (!Node->AddImport(*Script, Function, Error))
		{
			FNiagaraEditorUtilities::WarnWithToastAndLog(Error);
			return;
		}
		FString FunctionSignature;
		FString ExampleCall;
		UE::Niagara::CustomCode::DescribeImportCall(Function, FunctionSignature, ExampleCall);
		FPlatformApplicationMisc::ClipboardCopy(*FString::Printf(TEXT("// %s\n%s\n"), *FunctionSignature, *ExampleCall));
		FNiagaraEditorUtilities::InfoWithToastAndLog(FText::Format(LOCTEXT("ImportedFunctionScript", "Imported {0}; an example call to it is in the clipboard."), FText::FromString(Script->GetName())));
	}

	// The function scripts the graph's add menu offers, library or not, searchable by name.
	TSharedRef<SWidget> MakeFunctionScriptPicker(TWeakObjectPtr<UNiagaraNodeCustomUsl> WeakNode)
	{
		FNiagaraEditorUtilities::FGetFilteredScriptAssetsOptions Options;
		Options.ScriptUsageToInclude = ENiagaraScriptUsage::Function;
		Options.bIncludeNonLibraryScripts = true;
		TArray<FAssetData> Scripts;
		FNiagaraEditorUtilities::GetFilteredScriptAssets(Options, Scripts);
		TSet<FSoftObjectPath> Offered;
		for (const FAssetData& Script : Scripts)
		{
			Offered.Add(Script.GetSoftObjectPath());
		}

		FAssetPickerConfig Config;
		Config.Filter.ClassPaths.Add(UNiagaraScript::StaticClass()->GetClassPathName());
		Config.OnShouldFilterAsset = FOnShouldFilterAsset::CreateLambda([Offered = MoveTemp(Offered)](const FAssetData& Asset) { return !Offered.Contains(Asset.GetSoftObjectPath()); });
		Config.OnAssetSelected = FOnAssetSelected::CreateLambda([WeakNode](const FAssetData& Asset) { ImportFunctionScript(WeakNode, Asset); });
		Config.InitialAssetViewType = EAssetViewType::List;
		Config.SelectionMode = ESelectionMode::Single;
		Config.bAllowNullSelection = false;
		Config.bAllowDragging = false;
		Config.bFocusSearchBoxWhenOpened = true;

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		return SNew(SBox)
			.WidthOverride(400.0f)
			.HeightOverride(500.0f)
			[
				ContentBrowserModule.Get().CreateAssetPicker(Config)
			];
	}
}

void UNiagaraNodeCustomUsl::GetNodeContextMenuActions(UToolMenu* Menu, UGraphNodeContextMenuContext* Context) const
{
	Super::GetNodeContextMenuActions(Menu, Context);
	if (Context->bIsDebugging)
	{
		return;
	}
	TWeakObjectPtr<UNiagaraNodeCustomUsl> WeakNode(const_cast<UNiagaraNodeCustomUsl*>(this));
	FToolMenuSection& Section = Menu->FindOrAddSection("CustomUsl", LOCTEXT("CustomUslSection", "Custom USL"));
	Section.AddSubMenu(
		"ImportFunctionScript",
		LOCTEXT("ImportFunctionScript", "Import Function Script..."),
		LOCTEXT("ImportFunctionScriptTooltip", "Adds the import line for a function script to the top of the code, and copies an example call to it into the clipboard."),
		FNewToolMenuDelegate::CreateLambda([WeakNode](UToolMenu* SubMenu)
		{
			SubMenu->FindOrAddSection(NAME_None).AddEntry(FToolMenuEntry::InitWidget("FunctionScriptPicker", NiagaraNodeCustomUslPrivate::MakeFunctionScriptPicker(WeakNode), FText::GetEmpty(), true));
		}));
}

bool UNiagaraNodeCustomUsl::ParseCodeImports(TArray<UE::Niagara::CustomCode::FImport>& OutImports) const
{
	FText Error;
	return UE::Niagara::CustomCode::ParseImports(GetCode(), OutImports, Error);
}

bool UNiagaraNodeCustomUsl::CompileCode(FString& OutHlsl, TArray<FText>& OutErrors) const
{
	TArray<UE::Niagara::CustomCode::FImportedFunction> ImportedFunctions;
	GetImportedFunctions(ImportedFunctions);
	UE::Niagara::CustomCode::FCompileResult Result;
	const bool bCompiled = UE::Niagara::CustomCode::CompileUsl(Signature, GetCode(), ImportedFunctions, Result);
	OutHlsl = MoveTemp(Result.Hlsl);
	OutErrors = MoveTemp(Result.Errors);
	return bCompiled;
}

#undef LOCTEXT_NAMESPACE

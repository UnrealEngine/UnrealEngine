// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigVMCompiler/RigVMCodeGenerator.h"
#include "AssetRegistry/AssetData.h"
#include "RigVMCompiler/RigVMCodeEnvironment.h"
#include "HAL/FileManagerGeneric.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopedSlowTask.h"
#include "RigVMDeveloperModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"

FAutoConsoleCommand FCmdRigVMGenerateCode
(
	TEXT("RigVM.GenerateNativizedCode"),
	TEXT("Generates code for a given rigvm based asset."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		auto PrintHelp = []()
		{
			UE_LOGF(LogRigVMDeveloper, Warning, "Valid Arguments:\n"
				"asset=pathname - the asset to parse\n"
				"language=CPlusPlus - the language to generate (CPlusPlus or Verse)\n"
				"module=MyModule - the module name to use for the exports\n"
				"output=MyFolder - the [optional] folder to export the files to\n"
				"json=PathToMyJson - the [optional] filepath to save the json file to\n"
				"write=0 - the [optional] settings to enable writing out the files.");
		};
		
		if (Args.Num() < 1)
		{
			PrintHelp();
			return;
		}

		ERigVMCodeLanguage::Type Language = ERigVMCodeLanguage::CPlusPlus;
		
		FString AssetPathName;
		FRigVMCodeConversionSettings Settings;
		Settings.TargetModule = TEXT("MyModule"); 
	 	Settings.OutputFolder = TEXT("/Temp");
		Settings.bWriteFiles = false;

		for (const FString& Arg : Args)
		{
			if(Arg.Len() > 6 && Arg.StartsWith(TEXT("asset="), ESearchCase::IgnoreCase))
			{
				AssetPathName = Arg.Mid(6); // remove asset= from the start. 
			}
			else if(Arg.Len() > 7 && Arg.StartsWith(TEXT("module="), ESearchCase::IgnoreCase))
			{
				Settings.TargetModule = Arg.Mid(7); // remove asset= from the start. 
			}
			else if(Arg.Len() > 9 && Arg.StartsWith(TEXT("language="), ESearchCase::IgnoreCase))
			{
				const FString LanguageString = Arg.Mid(9); // remove language= from the start.
				if (LanguageString.Equals(TEXT("CPlusPlus"), ESearchCase::IgnoreCase))
				{
					Language = ERigVMCodeLanguage::CPlusPlus;
				}
				else if (LanguageString.Equals(TEXT("Verse"), ESearchCase::IgnoreCase))
				{
					Language = ERigVMCodeLanguage::Verse;
				}
				else
				{
					PrintHelp();
					return;
				}
			}
			else if(Arg.Len() > 7 && Arg.StartsWith(TEXT("output="), ESearchCase::IgnoreCase))
			{
				Settings.OutputFolder = Arg.Mid(7); // remove output= from the start.
				if (!FPaths::DirectoryExists(Settings.OutputFolder))
				{
					UE_LOGF(LogRigVMDeveloper, Warning, "Output Folder '%ls' does not exist", *Settings.OutputFolder);
					return;
				}
			}
			else if(Arg.Len() > 5 && Arg.StartsWith(TEXT("json="), ESearchCase::IgnoreCase))
			{
				Settings.JsonFilePath = Arg.Mid(5); // remove json= from the start.
			}
			else if(Arg.Len() > 6 && Arg.StartsWith(TEXT("write="), ESearchCase::IgnoreCase))
			{
				Settings.bWriteFiles =
					Arg.Mid(6).Equals(TEXT("1")) ||
					Arg.Mid(6).Equals(TEXT("true"), ESearchCase::IgnoreCase) ||
					Arg.Mid(6).Equals(TEXT("on"), ESearchCase::IgnoreCase); 
			}
		}

		if (AssetPathName.IsEmpty())
		{
			PrintHelp();
			return;
		}

		FScopedSlowTask SlowTask(3.f /* Number of steps */, FText());
		SlowTask.MakeDialog(true, false);
		SlowTask.EnterProgressFrame(0.f, NSLOCTEXT("RigVMCodeGenerator", "LoadingAsset", "Loading Asset..."));

		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		FAssetData AssetData = AssetRegistryModule.Get().GetAssetByObjectPath(FSoftObjectPath(AssetPathName));
		if (!AssetData.IsValid())
		{
			UE_LOGF(LogRigVMDeveloper, Error, "The AssetData '%ls' could not be found in the Asset Registry.", *AssetPathName);
			return;
		}

		if (SlowTask.ShouldCancel())
		{
			return;
		}
		SlowTask.EnterProgressFrame(1.f, NSLOCTEXT("RigVMCodeGenerator", "ParsingAsset", "Parsing Asset..."));

		UObject* AssetObject = AssetData.GetAsset();
		IRigVMEditorAssetInterface* EditorAsset = Cast<IRigVMEditorAssetInterface>(AssetObject);
		if (!EditorAsset)
		{
			if (IRigVMRuntimeAssetInterface* RuntimeAsset = Cast<IRigVMRuntimeAssetInterface>(AssetObject))
			{
				EditorAsset = Cast<IRigVMEditorAssetInterface>(RuntimeAsset->GetEditorOnlyData());
			}
		}
		if (!EditorAsset)
		{
			UE_LOGF(LogRigVMDeveloper, Error, "The Asset '%ls' is not a RigVM editor asset.", *AssetPathName);
			return;
		}

		// Temporarily disable nativization and force a recompile to ensure
		// canonical bytecode (no nativized substitutions) for code generation.
		const int32 PreviousNativizationLevel = CVarRigVMEnableNativizedVMs->GetInt();
		if (PreviousNativizationLevel > 0)
		{
			CVarRigVMEnableNativizedVMs->Set(0);
			EditorAsset->RecompileVM();
		}

		const TSharedPtr<FRigVMCodeConverter> Converter = MakeShared<FRigVMCodeConverter>(EditorAsset, Settings);

		if (SlowTask.ShouldCancel())
		{
			CVarRigVMEnableNativizedVMs->Set(PreviousNativizationLevel);
			return;
		}
		SlowTask.EnterProgressFrame(1.f, NSLOCTEXT("RigVMCodeGenerator", "GeneratingCode", "Generating Code..."));

		if (!Settings.JsonFilePath.IsEmpty())
		{
			const std::string path(StringCast<ANSICHAR>(*Settings.JsonFilePath).Get());
			std::ofstream json_output_file(path);
			json_output_file << Converter->GetJson().dump(4);
			UE_LOGF(LogRigVMDeveloper, Display, "Json data -> '%ls'", *Settings.JsonFilePath)
		}
			
		TArray<TSharedPtr<FRigVMCodeOutput>> Outputs = FRigVMCodeGenerator(Language).GenerateAll(Converter);
		for (const TSharedPtr<FRigVMCodeOutput>& Output : Outputs)
		{
			if (!Output.IsValid())
			{
				continue;
			}
			
			if (!Output->Content.IsSet())
			{
				UE_LOGF(LogRigVMDeveloper, Error, "Template '%ls' failed to generate (%ls).", *Output->Name, *Output->ErrorMessage)
			}
			else if (Output->bSaved.Get(false))
			{
				UE_LOGF(LogRigVMDeveloper, Display, "Template '%ls' -> '%ls'", *Output->Name, *Output->FilePath)
			}
			else
			{
				UE_LOGF(LogRigVMDeveloper, Display, "Template '%ls' -> '%ls'\n\n%ls", *Output->Name, *Output->FilePath, *Output->Content.GetValue())
			}
		}

		// Restore nativization level and recompile if we changed it.
		if (PreviousNativizationLevel > 0)
		{
			CVarRigVMEnableNativizedVMs->Set(PreviousNativizationLevel);
			EditorAsset->RecompileVM();
		}
	})
);

FAutoConsoleCommand FCmdRigVMRegisterNativizedCallables
(
	TEXT("RigVM.RegisterNativizedCallables"),
	TEXT("Scans the registry for nativized callable functions and registers them. Use 'dryrun' argument to only log without registering."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		const bool bDryRun = Args.ContainsByPredicate([](const FString& Arg)
		{
			return Arg.Equals(TEXT("dryrun"), ESearchCase::IgnoreCase);
		});

		if (bDryRun)
		{
			// Dry run: scan and log all nativized functions without registering.
			static const FName NativizedCallableHashMeta(TEXT("NativizedCallableHash"));
			const auto& Functions = FRigVMRegistry::Get().GetFunctions();
			int32 Count = 0;

			UE_LOGF(LogRigVMDeveloper, Display, "=== Nativized Callable Scan (dry run) ===");
			for (int32 Idx = 0; Idx < Functions.Num(); ++Idx)
			{
				const FRigVMFunction& Function = Functions[Idx];
				if (Function.Struct == nullptr)
				{
					continue;
				}
				const FString& HashStr = Function.Struct->GetMetaData(NativizedCallableHashMeta);
				if (HashStr.IsEmpty())
				{
					continue;
				}
				const uint32 Hash = static_cast<uint32>(FCString::Strtoui64(*HashStr, nullptr, 10));
				const FRigVMFunction* Existing = FRigVMRegistry::Get().FindFunctionByCallableHash(Hash);
				UE_LOGF(LogRigVMDeveloper, Display,
					"  [%d] %ls  hash=0x%08X  struct=%ls  %s",
					Idx, *Function.Name, Hash, *Function.Struct->GetName(),
					Existing ? "(already registered)" : "(not yet registered)");
				++Count;
			}
			UE_LOGF(LogRigVMDeveloper, Display, "=== Found %d nativized callable(s) ===", Count);
		}
		else
		{
			// Full registration.
			const int32 Count = FRigVMRegistry::Get().RegisterNativizedCallables();
			UE_LOGF(LogRigVMDeveloper, Display,
				"RegisterNativizedCallables: registered %d nativized callable(s).", Count);
		}
	})
);

FRigVMCodeGenerator::FRigVMCodeGenerator(ERigVMCodeLanguage::Type InLanguage)
	: Language(InLanguage)
{
	FString LanguageName;
	switch (InLanguage)
	{
		case ERigVMCodeLanguage::CPlusPlus:
		{
			LanguageName = TEXT("CPlusPlus");
			break;
		}
		default:
		{
			return;
		}
	}

	const FString PluginContentDir = FPaths::EnginePluginsDir() / TEXT("Runtime/RigVM/Content");
	const FString TemplatesDir = FPaths::Combine(PluginContentDir, TEXT("CodeGeneration"), LanguageName);
	const FString TemplateSearchPath = FPaths::Combine(*TemplatesDir, TEXT("*.template"));
	TArray<FString> TemplateFileNames;
	FFileManagerGeneric::Get().FindFiles(TemplateFileNames, *TemplateSearchPath, true, false);

	for (const FString& TemplateFileName : TemplateFileNames)
	{
		TSharedPtr<FRigVMCodeTemplate> Template = MakeShared<FRigVMCodeTemplate>();
		Template->Name = TemplateFileName.LeftChop(9); // remove .template
		Template->FilePath = FPaths::Combine(TemplatesDir, TemplateFileName);
		CodeTemplates.Add(Template);
	}
}

int32 FRigVMCodeGenerator::NumTemplates() const
{
	return CodeTemplates.Num();
}

const TSharedPtr<FRigVMCodeTemplate>& FRigVMCodeGenerator::GetTemplate(const FString& InName) const
{
	for (const TSharedPtr<FRigVMCodeTemplate>& CodeTemplate : CodeTemplates)
	{
		if (CodeTemplate->Name.Equals(InName, ESearchCase::IgnoreCase))
		{
			return CodeTemplate;
		}
	}

	static TSharedPtr<FRigVMCodeTemplate> EmptyTemplate;
	return EmptyTemplate;
}

TSharedPtr<FRigVMCodeOutput> FRigVMCodeGenerator::Generate(const TSharedPtr<FRigVMCodeConverter>& InConverter, const FString& InTemplateName) const
{
	TSharedPtr<FRigVMCodeTemplate> CodeTemplate = GetTemplate(InTemplateName);
	if (!CodeTemplate)
	{
		UE_LOGF(LogRigVMDeveloper, Error, "The Code Template '%ls' cannot be found.", *InTemplateName);
		return nullptr;
	}
	return Generate(InConverter, CodeTemplate);
}

TSharedPtr<FRigVMCodeOutput> FRigVMCodeGenerator::Generate(const TSharedPtr<FRigVMCodeConverter>& InConverter, const TSharedPtr<FRigVMCodeTemplate>& InCodeTemplate)
{
	if (!InConverter.IsValid() || !InCodeTemplate.IsValid())
	{
		return nullptr;
	}
	return InConverter->Render(InCodeTemplate);
}

TArray<TSharedPtr<FRigVMCodeOutput>> FRigVMCodeGenerator::GenerateAll(const TSharedPtr<FRigVMCodeConverter>& InConverter)
{
	TArray<TSharedPtr<FRigVMCodeOutput>> Outputs;

	// Generate shared callable functions first (inner callables before outer)
	// so they are available when outer callables or per-asset files reference them.
	TArray<TSharedPtr<FRigVMCodeOutput>> SharedOutputs = GenerateSharedFunctions(InConverter);
	Outputs.Append(MoveTemp(SharedOutputs));

	// Generate per-asset template files (the original behavior).
	FScopedSlowTask SlowTask(static_cast<float>(CodeTemplates.Num()), FText());
	for (const TSharedPtr<FRigVMCodeTemplate>& CodeTemplate : CodeTemplates)
	{
		// Skip SharedFn* templates — they are rendered per-callable by GenerateSharedFunctions.
		if (CodeTemplate->Name.StartsWith(TEXT("SharedFn")))
		{
			SlowTask.EnterProgressFrame(1.f);
			continue;
		}
		const FString Message = FString::Printf(TEXT("Generating code for template '%s'..."), *CodeTemplate->Name);
		UE_LOGF(LogRigVMDeveloper, Display, "%ls", *Message);
		SlowTask.EnterProgressFrame(0.f, FText::FromString(Message));
		Outputs.Add(Generate(InConverter, CodeTemplate));
		SlowTask.EnterProgressFrame(1.f);
	}
	return Outputs;
}

TArray<TSharedPtr<FRigVMCodeOutput>> FRigVMCodeGenerator::GenerateSharedFunctions(const TSharedPtr<FRigVMCodeConverter>& InConverter)
{
	TArray<TSharedPtr<FRigVMCodeOutput>> Outputs;

	if (!InConverter.IsValid() || InConverter->HasError())
	{
		return Outputs;
	}

	// Early out if callable extraction is disabled.
	const FRigVMCodeConversionSettings& ConvSettings = InConverter->Settings;
	if (!ConvSettings.bExtractCallables)
	{
		return Outputs;
	}

	const inja::json& FullJson = InConverter->GetJson();
	if (!FullJson.contains("Callables") || !FullJson["Callables"].is_array())
	{
		return Outputs;
	}

	// Look up the shared function templates. Both must exist for generation to proceed.
	const TSharedPtr<FRigVMCodeTemplate>& HeaderTemplate = GetTemplate(TEXT("SharedFnHeader"));
	const TSharedPtr<FRigVMCodeTemplate>& BodyTemplate = GetTemplate(TEXT("SharedFnBody"));
	if (!HeaderTemplate.IsValid() || !BodyTemplate.IsValid())
	{
		UE_LOGF(LogRigVMDeveloper, Warning,
			UTF8TEXT("SharedFnHeader or SharedFnBody template not found — skipping shared function generation."));
		return Outputs;
	}

	HeaderTemplate->LoadIfRequired();
	BodyTemplate->LoadIfRequired();

	// -------------------------------------------------------------------------
	// Build a sorted list of extracted callable indices.
	// Topological order (inner-first): sort by FirstInstruction descending,
	// then by instruction range size ascending. This ensures nested callables
	// are generated before the callables that contain them.
	// -------------------------------------------------------------------------
	struct FCallableSortEntry
	{
		int32 Index;
		int32 FirstInstruction;
		int32 RangeSize;
	};

	TArray<FCallableSortEntry> ExtractedCallables;
	const inja::json& CallablesArray = FullJson["Callables"];

	for (int32 Idx = 0; Idx < static_cast<int32>(CallablesArray.size()); ++Idx)
	{
		const inja::json& Callable = CallablesArray[Idx];

		// Only process callables that have been marked for extraction.
		if (!Callable.value("IsExtracted", false))
		{
			continue;
		}

		FCallableSortEntry Entry;
		Entry.Index = Idx;
		Entry.FirstInstruction = Callable.value("FirstInstruction", 0);
		const int32 LastInstruction = Callable.value("LastInstruction", 0);
		Entry.RangeSize = LastInstruction - Entry.FirstInstruction + 1;
		ExtractedCallables.Add(Entry);
	}

	// Sort inner-first: higher FirstInstruction first; ties broken by smaller range first.
	ExtractedCallables.Sort([](const FCallableSortEntry& A, const FCallableSortEntry& B)
	{
		if (A.FirstInstruction != B.FirstInstruction)
		{
			return A.FirstInstruction > B.FirstInstruction;
		}
		return A.RangeSize < B.RangeSize;
	});

	// Resolve the template folder for the Inja include search path.
	const FString TemplateFolder = FPaths::GetPath(HeaderTemplate->FilePath);

	FScopedSlowTask SlowTask(static_cast<float>(ExtractedCallables.Num()), FText());

	for (const FCallableSortEntry& Entry : ExtractedCallables)
	{
		const inja::json& Callable = CallablesArray[Entry.Index];
		const uint32 FunctionHash = Callable.value("FunctionHash", 0u);
		const std::string ShortNameStd = Callable.value("UniqueShortName", std::string());
		const FString UniqueShortName = FString(UTF8_TO_TCHAR(ShortNameStd.c_str()));

		const FString Message = FString::Printf(
			TEXT("Generating shared function '%s' (hash 0x%08X)..."), *UniqueShortName, FunctionHash);
		UE_LOGF(LogRigVMDeveloper, Display, "%ls", *Message);
		SlowTask.EnterProgressFrame(0.f, FText::FromString(Message));

		// Skip if this hash was already generated earlier in this session (lazy generation).
		if (GeneratedCallableMap.Contains(FunctionHash))
		{
			UE_LOGF(LogRigVMDeveloper, Display,
				UTF8TEXT("  Skipping — already generated as '%ls'."), *GeneratedCallableMap[FunctionHash]);
			SlowTask.EnterProgressFrame(1.f);
			continue;
		}

		// -----------------------------------------------------------------
		// Build per-callable JSON context: copy the full JSON and set
		// CurrentCallableIndex so templates know which callable to render.
		// The full Callables array is preserved so that inner callable
		// lookups (at(Callables, Instruction.CallableIndexToInvoke)) work.
		// -----------------------------------------------------------------
		inja::json CallableJson = FullJson;
		CallableJson["CurrentCallableIndex"] = Entry.Index;
		CallableJson["CodeGenVersion"] = static_cast<int32>(CurrentCodeGenVersion);

		// Declare only the work memory this callable reads.
		// PropertyOrder is the emission list; Properties stays the operand index space.
		// Properties could narrow too, but only alongside remapping every stored operand index,
		// including the copies embedded in each LazyBlock.
		if (CallableJson.contains("Memory") && CallableJson["Memory"].contains("Work"))
		{
			TSet<int32> ReferencedProperties;
			for (const inja::json& Instruction : CallableJson["Instructions"])
			{
				if (Instruction.value("CallableIndex", -1) != Entry.Index)
				{
					continue;
				}
				for (const inja::json& Operand : Instruction.value("Operands", inja::json::array()))
				{
					if (Operand.value("Type", std::string()) == "Work" && Operand.contains("Property"))
					{
						ReferencedProperties.Add(Operand["Property"].get<int32>());
					}
				}
			}

			// Filtered from the asset's order, not the set, so size descending packing survives.
			inja::json NarrowedOrder = inja::json::array();
			for (const inja::json& PropertyIndex : CallableJson["Memory"]["Work"]["PropertyOrder"])
			{
				if (ReferencedProperties.Contains(PropertyIndex.get<int32>()))
				{
					NarrowedOrder.push_back(PropertyIndex);
				}
			}
			CallableJson["Memory"]["Work"]["PropertyOrder"] = NarrowedOrder;
		}

		// Replace asset-scoped 2D array wrapper types with raw TArray<TArray<T>>
		// in Work properties so shared functions are asset-independent.
		// These properties are emitted without UPROPERTY() in the template.
		if (CallableJson.contains("Native2DArrays") && CallableJson.contains("Memory"))
		{
			// Build remapped→original lookup
			std::unordered_map<std::string, std::string> RemapToOriginal;
			for (const auto& ArrayStruct : CallableJson["Native2DArrays"])
			{
				RemapToOriginal[ArrayStruct.value("RemappedNativeType", std::string())] =
					ArrayStruct.value("OriginalNativeType", std::string());
			}

			// Patch Work properties: replace NativeType with original and flag them
			if (CallableJson["Memory"].contains("Work"))
			{
				auto& WorkProps = CallableJson["Memory"]["Work"]["Properties"];
				for (auto& Prop : WorkProps)
				{
					const std::string NativeType = Prop.value("NativeType", std::string());
					auto It = RemapToOriginal.find(NativeType);
					if (It != RemapToOriginal.end())
					{
						Prop["NativeType"] = It->second;
						Prop["IsNested2DArray"] = true;
					}
				}
			}
		}

		// Build InnerCallables: unique list of callables invoked by this callable.
		// Templates use this to emit #include directives and _Work members.
		{
			TSet<int32> SeenIndices;
			inja::json InnerCallablesArr = inja::json::array();

			for (const inja::json& InstructionIdx : Callable.value("InvokeCallableInstructions", inja::json::array()))
			{
				const inja::json& Inst = CallableJson["Instructions"][InstructionIdx.get<int32>()];
				const int32 InnerIdx = Inst.value("CallableIndexToInvoke", -1);
				if (InnerIdx >= 0 && !SeenIndices.Contains(InnerIdx))
				{
					SeenIndices.Add(InnerIdx);
					InnerCallablesArr.push_back(CallableJson["Callables"][InnerIdx]);
				}
			}

			CallableJson["InnerCallables"] = InnerCallablesArr;
		}

		// Compute frame array sizes for Initialize().
		// Block and callable indices are global across the asset, so we size
		// the frame arrays to cover the highest index used by this callable.
		{
			int32 MaxBlockIndex = -1;
			int32 MaxCallableIndex = -1;

			for (const auto& Block : CallableJson["Blocks"])
			{
				if (Block.value("CallableIndex", -1) == Entry.Index)
				{
					MaxBlockIndex = FMath::Max(MaxBlockIndex, Block.value("Index", -1));
				}
			}

			// Inner callables need slots in SliceOffsetsPerCallable.
			for (const auto& InstructionIdx : Callable.value("Instructions", inja::json::array()))
			{
				const inja::json& Inst = CallableJson["Instructions"][InstructionIdx.get<int32>()];
				if (Inst.contains("CallableIndexToInvoke"))
				{
					MaxCallableIndex = FMath::Max(MaxCallableIndex, Inst.value("CallableIndexToInvoke", -1));
				}
			}
			for (const auto& Block : CallableJson["Blocks"])
			{
				if (Block.value("CallableIndex", -1) == Entry.Index)
				{
					for (const auto& InstructionIdx : Block.value("Instructions", inja::json::array()))
					{
						const inja::json& Inst = CallableJson["Instructions"][InstructionIdx.get<int32>()];
						if (Inst.contains("CallableIndexToInvoke"))
						{
							MaxCallableIndex = FMath::Max(MaxCallableIndex, Inst.value("CallableIndexToInvoke", -1));
						}
					}
				}
			}

			CallableJson["FrameLazyBranchCount"] = MaxBlockIndex + 1;
			CallableJson["FrameCallableCount"] = MaxCallableIndex + 1;
		}

		// The output folder is always the configured output folder.
		// Module overrides affect the callable's TargetModule metadata (used by
		// templates for the UE_API macro) but do NOT change the filesystem path.
		const FString& OutputFolder = ConvSettings.OutputFolder;

		// Render header and body from their respective templates.
		auto RenderTemplate = [&](const TSharedPtr<FRigVMCodeTemplate>& InTemplate, const FString& InFileExtension) -> TSharedPtr<FRigVMCodeOutput>
		{
			TSharedPtr<FRigVMCodeOutput> Output = MakeShared<FRigVMCodeOutput>();
			Output->Name = UniqueShortName + TEXT("_NativizedFn") + InFileExtension;
			Output->OutputFolder = OutputFolder;
			Output->FilePath = FPaths::Combine(OutputFolder, Output->Name);

			FRigVMCodeEnvironment Environment(TemplateFolder, InConverter.Get());

			const std::string Content = StringCast<ANSICHAR>(*InTemplate->GetContent()).Get();
			const std::string_view ContentView(Content.c_str(), Content.length());

#if PLATFORM_EXCEPTIONS_DISABLED
			Output->Content = FRigVMCodeConverter::FromJson(Environment.render(ContentView, CallableJson));
#else
			try
			{
				Output->Content = FRigVMCodeConverter::FromJson(Environment.render(ContentView, CallableJson));
			}
			catch (inja::RenderError& e)
			{
				Output->ErrorMessage = FRigVMCodeConverter::FromJson(e.message);
				Output->Content.Reset();
				UE_LOGF(LogRigVMDeveloper, Error,
					"Render error in shared function '%ls' (%ls): '%ls', line %d, column %d",
					*UniqueShortName, *InFileExtension, *Output->ErrorMessage,
					static_cast<int32>(e.location.line), static_cast<int32>(e.location.column));
			}
			catch (inja::InjaError& e)
			{
				Output->ErrorMessage = FRigVMCodeConverter::FromJson(e.message);
				Output->Content.Reset();
				UE_LOGF(LogRigVMDeveloper, Error,
					"Template error in shared function '%ls' (%ls): '%ls'",
					*UniqueShortName, *InFileExtension, *Output->ErrorMessage);
			}
#endif

			// Write to disk if configured.
			if (Output->Content.IsSet() && ConvSettings.bWriteFiles)
			{
				Output->bSaved = Output->Save();
				if (!Output->bSaved)
				{
					UE_LOGF(LogRigVMDeveloper, Error, "Cannot write file '%ls'", *Output->FilePath);
				}
			}

			return Output;
		};

		TSharedPtr<FRigVMCodeOutput> HeaderOutput = RenderTemplate(HeaderTemplate, TEXT(".h"));
		TSharedPtr<FRigVMCodeOutput> BodyOutput = RenderTemplate(BodyTemplate, TEXT(".cpp"));
		Outputs.Add(HeaderOutput);
		Outputs.Add(BodyOutput);

		// Record successful generation so subsequent passes skip this hash.
		// Only add to the map if both outputs rendered valid content.
		if (HeaderOutput->Content.IsSet() && BodyOutput->Content.IsSet())
		{
			GeneratedCallableMap.Add(FunctionHash, UniqueShortName);
		}

		SlowTask.EnterProgressFrame(1.f);
	}

	return Outputs;
}

#undef TOJSON
#undef FROMJSON

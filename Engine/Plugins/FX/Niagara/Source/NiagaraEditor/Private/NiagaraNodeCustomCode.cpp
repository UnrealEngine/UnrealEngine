// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraNodeCustomCode.h"

#include "AssetToolsModule.h"
#include "CustomCode/NiagaraCustomCodeCompiler.h"
#include "EdGraphSchema_Niagara.h"
#include "Hash/xxhash.h"
#include "Misc/FileHelper.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraEditorSettings.h"
#include "NiagaraGraph.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeStaticSwitch.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraConstants.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectHash.h"
#include "Widgets/SNiagaraGraphNodeCustomHlsl.h"
#include "ShaderCompilerCore.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraNodeCustomCode)

#define LOCTEXT_NAMESPACE "NiagaraNodeCustomHlsl"

UNiagaraNodeCustomCode::UNiagaraNodeCustomCode(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PinPendingRename = nullptr;
	bCanRenameNode = true;
	ScriptUsage = ENiagaraScriptUsage::Function;

	Signature.Name = TEXT("Custom Hlsl");
	FunctionDisplayName = Signature.Name.ToString();

	bIsShaderCodeShown = true;
}

TArray<UClass*> UNiagaraNodeCustomCode::GetNodeClasses()
{
	TArray<UClass*> NodeClasses;
	GetDerivedClasses(StaticClass(), NodeClasses, true);
	NodeClasses.RemoveAll([](const UClass* NodeClass) { return NodeClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists); });
	NodeClasses.Sort([](const UClass& A, const UClass& B) { return A.GetFName().LexicalLess(B.GetFName()); });
	return NodeClasses;
}

bool UNiagaraNodeCustomCode::CompileCode(FString& OutHlsl, TArray<FText>& OutErrors) const
{
	OutErrors.Add(LOCTEXT("CustomCodeNoCompiler", "This Custom Code node has no compiler for its code."));
	return false;
}

const FString& UNiagaraNodeCustomCode::GetCustomHlsl() const
{
	return CustomHlsl;
}

void UNiagaraNodeCustomCode::SetCustomHlsl(const FString& InCustomHlsl)
{
	Modify();
	CustomHlsl = InCustomHlsl;
	RefreshFromExternalChanges();
	if (GetOuter()->IsA<UNiagaraGraph>())
	{
		// This is needed to guard against a crash when setting this value before the node has actually been
		// added to a graph.
		MarkNodeRequiresSynchronization(__FUNCTION__, true);
	}
	// A generated body only ever comes from Code, so one set from outside is replaced again straight away.
	RecompileCodeAndNotifyGraph();
}

void UNiagaraNodeCustomCode::SetCode(const FString& InCode)
{
	if (!Code.Equals(InCode, ESearchCase::CaseSensitive))
	{
		Modify();
		Code = InCode;
		ResolveImports(false, true, false);
		RecompileCode(false);
		// Marked here rather than by the recompile, so it happens even when the body did not change: two sources that both
		// fail share a body, and the graph's digest holds the errors of the one it was built from.
		if (GetOuter()->IsA<UNiagaraGraph>())
		{
			MarkNodeRequiresSynchronization(__FUNCTION__, true);
		}
	}
}

uint64 UNiagaraNodeCustomCode::ComputeTrustedHlslKey() const
{
	FXxHash64Builder Builder;
	Builder.Update(*Code, Code.Len() * sizeof(TCHAR));
	auto HashVariable = [&Builder](const FNiagaraVariableBase& Variable)
	{
		// Lengths keep adjacent names from running together; the type hash covers flags the name omits.
		const FString Name = Variable.GetName().ToString();
		const int32 NameLength = Name.Len();
		const uint32 TypeHash = GetTypeHash(Variable.GetType());
		Builder.Update(&NameLength, sizeof(NameLength));
		Builder.Update(*Name, NameLength * sizeof(TCHAR));
		Builder.Update(&TypeHash, sizeof(TypeHash));
	};
	const int32 NumInputs = Signature.Inputs.Num();
	const int32 CodeLength = Code.Len();
	Builder.Update(&NumInputs, sizeof(NumInputs));
	Builder.Update(&CodeLength, sizeof(CodeLength));
	for (const FNiagaraVariable& Input : Signature.Inputs)
	{
		HashVariable(Input);
	}
	for (const FNiagaraVariableBase& Output : Signature.Outputs)
	{
		HashVariable(Output);
	}
	// An imported function's signature can change without the code changing; its graph's change id covers that.
	for (const FNiagaraCustomCodeImport& Import : Imports)
	{
		const int32 PathLength = Import.Path.Len();
		Builder.Update(&PathLength, sizeof(PathLength));
		Builder.Update(*Import.Path, PathLength * sizeof(TCHAR));
		const UNiagaraGraph* CalledGraph = Import.CallNode != nullptr ? Import.CallNode->GetCalledGraph() : nullptr;
		const FGuid CalledChangeId = CalledGraph != nullptr ? CalledGraph->GetChangeID() : FGuid();
		Builder.Update(&CalledChangeId, sizeof(CalledChangeId));
	}
	return Builder.Finalize().Hash;
}

namespace NiagaraNodeCustomCodePrivate
{
	FGuid GetImportVersion(const UNiagaraScript& Script)
	{
		return Script.IsVersioningEnabled() ? Script.GetExposedVersion().VersionGuid : FGuid();
	}

	// Why the host keeps the script from its users, as the graph's menus do, or empty. Checked when code is written, not when it loads.
	FString GetImportDisallowedReason(const UNiagaraScript& Script)
	{
		const FAssetData ScriptAsset(&Script);
		const bool bAllowed = FAssetToolsModule::GetModule().Get().IsAssetVisible(ScriptAsset) && GetDefault<UNiagaraEditorSettings>()->IsAllowedAssetByClassUsage(ScriptAsset);
		return bAllowed ? FString() : FString(TEXT("this editor does not allow it to be used."));
	}

	const UNiagaraGraph* GetImportGraph(const UNiagaraScript& Script)
	{
		const UNiagaraScriptSource* Source = Cast<UNiagaraScriptSource>(Script.GetSource(GetImportVersion(Script)));
		return Source != nullptr ? Source->NodeGraph.Get() : nullptr;
	}

	// Whether the graph calls Target, through function call nodes or imports at any depth.
	bool GraphCallsScript(const UNiagaraGraph* Graph, const UNiagaraScript* Target, TSet<const UNiagaraGraph*>& Visited)
	{
		if (Graph == nullptr || Visited.Contains(Graph))
		{
			return false;
		}
		Visited.Add(Graph);
		auto CallsTarget = [Target, &Visited](const UNiagaraNodeFunctionCall* CallNode)
		{
			return CallNode != nullptr && (CallNode->FunctionScript == Target || GraphCallsScript(CallNode->GetCalledGraph(), Target, Visited));
		};
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (const UNiagaraNodeCustomCode* CustomCodeNode = Cast<UNiagaraNodeCustomCode>(Node))
			{
				for (const FNiagaraCustomCodeImport& Import : CustomCodeNode->GetImports())
				{
					if (CallsTarget(Import.CallNode))
					{
						return true;
					}
				}
			}
			else if (CallsTarget(Cast<UNiagaraNodeFunctionCall>(Node)))
			{
				return true;
			}
		}
		return false;
	}

	// The first static switch or translator constant at any call depth: an import's call is not walked for the values they need.
	const UEdGraphNode* FindUnsupportedImportNode(const UNiagaraGraph* Graph, TSet<const UNiagaraGraph*>& Visited)
	{
		if (Graph == nullptr || Visited.Contains(Graph))
		{
			return nullptr;
		}
		Visited.Add(Graph);
		auto SearchCall = [&Visited](const UNiagaraNodeFunctionCall* CallNode)
		{
			return CallNode != nullptr ? FindUnsupportedImportNode(CallNode->GetCalledGraph(), Visited) : nullptr;
		};
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			const UEdGraphNode* Found = nullptr;
			const UNiagaraNodeInput* InputNode = Cast<UNiagaraNodeInput>(Node);
			if (Node->IsA<UNiagaraNodeStaticSwitch>() || (InputNode != nullptr && InputNode->Usage == ENiagaraInputNodeUsage::TranslatorConstant))
			{
				Found = Node;
			}
			else if (const UNiagaraNodeCustomCode* CustomCodeNode = Cast<UNiagaraNodeCustomCode>(Node))
			{
				for (const FNiagaraCustomCodeImport& Import : CustomCodeNode->GetImports())
				{
					if ((Found = SearchCall(Import.CallNode)) != nullptr)
					{
						break;
					}
				}
			}
			else
			{
				Found = SearchCall(Cast<UNiagaraNodeFunctionCall>(Node));
			}
			if (Found != nullptr)
			{
				return Found;
			}
		}
		return nullptr;
	}
}

void UNiagaraNodeCustomCode::ResolveImports(bool bMarkRequiresSynchronization, bool bAllowLoad, bool bNewCallNodes)
{
	using namespace NiagaraNodeCustomCodePrivate;

	UEdGraph* Graph = GetGraph();
	if (!IsGeneratedCode() || Graph == nullptr)
	{
		return;
	}

	// The lines before a malformed one still resolve; the compile reports the malformed one.
	TArray<UE::Niagara::CustomCode::FImport> Parsed;
	ParseCodeImports(Parsed);

	const UNiagaraScript* OwnerScript = GetTypedOuter<UNiagaraScript>();
	TArray<FNiagaraCustomCodeImport> Resolved;
	for (const UE::Niagara::CustomCode::FImport& Import : Parsed)
	{
		// A pasted node still points at the call nodes of the graph it was copied from, so only this graph's are kept.
		const FNiagaraCustomCodeImport* Existing = bNewCallNodes ? nullptr : Imports.FindByPredicate([&Import, Graph](const FNiagaraCustomCodeImport& Candidate)
		{
			return Candidate.Path.Equals(Import.Path, ESearchCase::IgnoreCase) && Candidate.CallNode != nullptr && Candidate.CallNode->GetOuter() == Graph && Candidate.CallNode->FunctionScript != nullptr;
		});
		FNiagaraCustomCodeImport& Entry = Resolved.AddDefaulted_GetRef();
		Entry.Path = Import.Path;
		Entry.Alias = Import.Alias;

		UNiagaraScript* Script = Existing != nullptr ? Existing->CallNode->FunctionScript.Get() : LoadImportedScript(Import.Path, bAllowLoad);
		if (Script == nullptr)
		{
			// The compile reports the script missing.
			continue;
		}
		if (OwnerScript != nullptr && Script->GetUsage() == ENiagaraScriptUsage::Function)
		{
			TSet<const UNiagaraGraph*> Visited;
			if (Script == OwnerScript || GraphCallsScript(GetImportGraph(*Script), OwnerScript, Visited))
			{
				Entry.UnresolvedReason = TEXT("it calls back into the function this code is in.");
				continue;
			}
		}
		if (bAllowLoad)
		{
			Entry.UnresolvedReason = GetImportDisallowedReason(*Script);
			if (!Entry.UnresolvedReason.IsEmpty())
			{
				continue;
			}
		}

		// An edit moves a call node on to the version the script now exposes; loading keeps the saved one.
		if (Existing != nullptr && (!bAllowLoad || Existing->CallNode->SelectedScriptVersion == GetImportVersion(*Script)))
		{
			Entry.CallNode = Existing->CallNode;
			continue;
		}
		UNiagaraNodeFunctionCall* CallNode = NewObject<UNiagaraNodeFunctionCall>(Graph, NAME_None, RF_Transactional);
		CallNode->FunctionScript = Script;
		CallNode->SelectedScriptVersion = GetImportVersion(*Script);
		CallNode->CreateNewGuid();
		Entry.CallNode = CallNode;
	}

	bool bChanged = Resolved.Num() != Imports.Num();
	for (int32 Index = 0; !bChanged && Index < Resolved.Num(); ++Index)
	{
		bChanged = !Resolved[Index].Path.Equals(Imports[Index].Path, ESearchCase::CaseSensitive) || !Resolved[Index].Alias.Equals(Imports[Index].Alias, ESearchCase::CaseSensitive) || Resolved[Index].CallNode != Imports[Index].CallNode;
	}
	if (bChanged && bMarkRequiresSynchronization)
	{
		Modify();
	}
	Imports = MoveTemp(Resolved);
}

TArray<UNiagaraNodeFunctionCall*> UNiagaraNodeCustomCode::DuplicateImportCallNodesForCompilation()
{
	TArray<UNiagaraNodeFunctionCall*> CallNodes;
	UEdGraph* Graph = GetGraph();
	FString Hlsl;
	FText Error;
	// Code that does not compile is translated without its imports, which may name scripts that cannot be prepared.
	if (Graph == nullptr || !GetTranslationHlsl(Hlsl, Error))
	{
		return CallNodes;
	}
	for (FNiagaraCustomCodeImport& Import : Imports)
	{
		if (Import.CallNode == nullptr)
		{
			continue;
		}
		if (Import.CallNode->GetOuter() != Graph)
		{
			// As CreateCompilationCopy does for the graph's nodes, so the copy is not transactional.
			UNiagaraNodeFunctionCall* Source = Import.CallNode;
			Source->ClearFlags(RF_Transactional);
			Import.CallNode = DuplicateObject<UNiagaraNodeFunctionCall>(Source, Graph);
			Source->SetFlags(RF_Transactional);
		}
		CallNodes.Add(Import.CallNode);
	}
	return CallNodes;
}

void UNiagaraNodeCustomCode::GetImportedFunctions(TArray<UE::Niagara::CustomCode::FImportedFunction>& OutFunctions) const
{
	for (const FNiagaraCustomCodeImport& Import : Imports)
	{
		// One that did not resolve is left out, and the compile reports it missing.
		if (Import.CallNode == nullptr && Import.UnresolvedReason.IsEmpty())
		{
			continue;
		}
		UE::Niagara::CustomCode::FImportedFunction& Function = OutFunctions.AddDefaulted_GetRef();
		Function.Path = Import.Path;
		if (!Import.UnresolvedReason.IsEmpty())
		{
			Function.UnsupportedReason = Import.UnresolvedReason;
			continue;
		}
		DescribeImportedFunction(Import.CallNode->FunctionScript.Get(), Import.CallNode->GetCalledGraph(), Function);
	}
}

UNiagaraScript* UNiagaraNodeCustomCode::LoadImportedScript(const FString& Path, bool bAllowLoad)
{
	FString ObjectPath = Path;
	if (!ObjectPath.Contains(TEXT(".")))
	{
		ObjectPath = FString::Printf(TEXT("%s.%s"), *ObjectPath, *FPaths::GetBaseFilename(ObjectPath));
	}
	return bAllowLoad ? LoadObject<UNiagaraScript>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet) : FindObject<UNiagaraScript>(nullptr, *ObjectPath);
}

void UNiagaraNodeCustomCode::ResolveImportedFunctions(TConstArrayView<UE::Niagara::CustomCode::FImport> InImports, TArray<UE::Niagara::CustomCode::FImportedFunction>& OutFunctions)
{
	for (const UE::Niagara::CustomCode::FImport& Import : InImports)
	{
		// One that does not load is left out, and the compile reports it missing.
		if (const UNiagaraScript* Script = LoadImportedScript(Import.Path))
		{
			UE::Niagara::CustomCode::FImportedFunction& Function = OutFunctions.AddDefaulted_GetRef();
			Function.Path = Import.Path;
			DescribeImportedFunction(Script, NiagaraNodeCustomCodePrivate::GetImportGraph(*Script), Function);
			if (Function.UnsupportedReason.IsEmpty())
			{
				Function.UnsupportedReason = NiagaraNodeCustomCodePrivate::GetImportDisallowedReason(*Script);
			}
		}
	}
}

bool UNiagaraNodeCustomCode::AddImport(const UNiagaraScript& Script, UE::Niagara::CustomCode::FImportedFunction& OutFunction, FText& OutError)
{
	using namespace UE::Niagara::CustomCode;
	TArray<FImport> Existing;
	if (!IsGeneratedCode() || !ParseCodeImports(Existing))
	{
		OutError = IsGeneratedCode() ? LOCTEXT("AddImportMalformed", "Fix the import lines of the code first.") : FText::Format(LOCTEXT("AddImportLanguage", "{0} code cannot import function scripts."), GetLanguageDisplayName());
		return false;
	}

	FString Line;
	if (!GetImportLine(Script.GetPathName(), Line, OutError))
	{
		return false;
	}
	TArray<FImport> Added;
	FText ParseError;
	ParseImports(Line, Added, ParseError);
	TArray<FImportedFunction> Functions;
	ResolveImportedFunctions(Added, Functions);
	if (Added.Num() != 1 || Functions.Num() != 1)
	{
		OutError = FText::Format(LOCTEXT("AddImportMissing", "Cannot find the function script \"{0}\"."), FText::FromString(Script.GetPathName()));
		return false;
	}
	const FImport& Import = Added[0];
	OutFunction = Functions[0];
	FString Reason = OutFunction.UnsupportedReason;
	const UNiagaraScript* OwnerScript = GetTypedOuter<UNiagaraScript>();
	TSet<const UNiagaraGraph*> Visited;
	if (Reason.IsEmpty() && OwnerScript != nullptr && (&Script == OwnerScript || NiagaraNodeCustomCodePrivate::GraphCallsScript(NiagaraNodeCustomCodePrivate::GetImportGraph(Script), OwnerScript, Visited)))
	{
		Reason = TEXT("it calls back into the function this code is in.");
	}
	if (!Reason.IsEmpty())
	{
		OutError = FText::Format(LOCTEXT("AddImportUnsupported", "\"{0}\" cannot be imported: {1}"), FText::FromString(Import.Path), FText::FromString(Reason));
		return false;
	}

	for (const FImport& Other : Existing)
	{
		if (Other.Path.Equals(Import.Path, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (Other.Alias.Equals(Import.Alias, ESearchCase::CaseSensitive))
		{
			OutError = FText::Format(LOCTEXT("AddImportAliasTaken", "'{0}' is already the name of the import of \"{1}\"; two imports cannot end in the same name."), FText::FromString(Import.Alias), FText::FromString(Other.Path));
			return false;
		}
	}
	auto IsNamed = [&Import](const FNiagaraVariableBase& Pin) { return Pin.GetName().ToString().Equals(Import.Alias, ESearchCase::CaseSensitive); };
	if (Signature.Inputs.ContainsByPredicate(IsNamed) || Signature.Outputs.ContainsByPredicate(IsNamed))
	{
		OutError = FText::Format(LOCTEXT("AddImportPinTaken", "'{0}' is already the name of a pin; rename the pin to import \"{1}\"."), FText::FromString(Import.Alias), FText::FromString(Import.Path));
		return false;
	}

	// A local of the same name only shows when the code compiles with the import.
	const FString NewCode = Line + TEXT("\n") + Code;
	TArray<FImportedFunction> NewFunctions;
	GetImportedFunctions(NewFunctions);
	NewFunctions.Add(OutFunction);
	FCompileResult Result;
	CompileUsl(Signature, NewCode, NewFunctions, Result);
	const FString Declared = FString::Printf(TEXT("'%s' is already declared."), *Import.Alias);
	if (Result.Errors.ContainsByPredicate([&Declared](const FText& CompileError) { return CompileError.ToString().EndsWith(Declared); }))
	{
		OutError = FText::Format(LOCTEXT("AddImportLocalTaken", "'{0}' is already the name of a local in the code; rename it to import \"{1}\"."), FText::FromString(Import.Alias), FText::FromString(Import.Path));
		return false;
	}

	FScopedTransaction Transaction(LOCTEXT("AddImport", "Imported Function Script"));
	SetCode(NewCode);
	return true;
}

void UNiagaraNodeCustomCode::DescribeImportedFunction(const UNiagaraScript* Script, const UNiagaraGraph* CalledGraph, UE::Niagara::CustomCode::FImportedFunction& Function)
{
	if (Script == nullptr || CalledGraph == nullptr)
	{
		Function.UnsupportedReason = TEXT("the script has no graph.");
		return;
	}
	if (Script->GetUsage() != ENiagaraScriptUsage::Function)
	{
		Function.UnsupportedReason = TEXT("it is not a function script; modules and dynamic inputs cannot be imported.");
		return;
	}
	TSet<const UNiagaraGraph*> Visited;
	if (const UEdGraphNode* Unsupported = NiagaraNodeCustomCodePrivate::FindUnsupportedImportNode(CalledGraph, Visited))
	{
		const UNiagaraNodeInput* InputNode = Cast<UNiagaraNodeInput>(Unsupported);
		const FString What = InputNode != nullptr ? FString::Printf(TEXT("reads %s directly"), *InputNode->Input.GetName().ToString()) : FString(TEXT("uses a static switch"));
		const UNiagaraGraph* FoundGraph = Unsupported->GetTypedOuter<UNiagaraGraph>();
		const UNiagaraScript* FoundScript = FoundGraph != nullptr ? FoundGraph->GetTypedOuter<UNiagaraScript>() : nullptr;
		Function.UnsupportedReason = FoundGraph == CalledGraph ? FString::Printf(TEXT("it %s, which imports do not support yet."), *What)
			: FString::Printf(TEXT("the function %s it calls %s, which imports do not support yet."), FoundScript != nullptr ? *FoundScript->GetName() : TEXT("?"), *What);
		return;
	}

	// The parameters the translator gives the generated function, in its order: the compiled graph only has the inputs the
	// output node reaches.
	UNiagaraGraph::FFindInputNodeOptions Options;
	Options.bSort = true;
	Options.bFilterDuplicates = true;
	Options.bIncludeTranslatorConstants = false;
	Options.bFilterByScriptUsage = true;
	Options.TargetScriptUsage = ENiagaraScriptUsage::Function;
	TArray<UNiagaraNodeInput*> InputNodes;
	CalledGraph->FindInputNodes(InputNodes, Options);
	for (const UNiagaraNodeInput* InputNode : InputNodes)
	{
		const FNiagaraVariable& Input = InputNode->Input;
		if (InputNode->Usage != ENiagaraInputNodeUsage::Parameter || FNiagaraConstants::GetKnownConstant(Input.GetName(), false) != nullptr)
		{
			Function.UnsupportedReason = FString::Printf(TEXT("it reads %s directly, which imports do not support yet."), *Input.GetName().ToString());
			break;
		}
		if (!InputNode->IsExposed())
		{
			Function.UnsupportedReason = FString::Printf(TEXT("its input %s is not exposed, which imports do not support yet."), *Input.GetName().ToString());
			break;
		}
		if (!UE::Niagara::CustomCode::CanImportPinType(Input.GetType()))
		{
			Function.UnsupportedReason = FString::Printf(TEXT("its input %s is a %s, and custom code passes float, int and bool values of one to four components."), *Input.GetName().ToString(), *Input.GetType().GetName());
			break;
		}
		Function.Inputs.Add(Input);
	}
	if (!Function.UnsupportedReason.IsEmpty())
	{
		return;
	}
	TArray<FNiagaraVariable> Outputs;
	CalledGraph->GetOutputNodeVariables(ENiagaraScriptUsage::Function, Outputs);
	for (const FNiagaraVariable& Output : Outputs)
	{
		if (!UE::Niagara::CustomCode::CanImportPinType(Output.GetType()))
		{
			Function.UnsupportedReason = FString::Printf(TEXT("its output %s is a %s, and custom code passes float, int and bool values of one to four components."), *Output.GetName().ToString(), *Output.GetType().GetName());
			break;
		}
		Function.Outputs.Add(Output);
	}
}

void UNiagaraNodeCustomCode::UpdateTrustedHlsl() const
{
	const uint64 Key = ComputeTrustedHlslKey();
	if (bHasTrustedHlsl && Key == TrustedHlslKey)
	{
		return;
	}

	FString Hlsl;
	TArray<FText> Errors;
	const bool bCompiled = CompileCode(Hlsl, Errors);
	if (!bCompiled && Errors.IsEmpty())
	{
		// A failure is only ever told from a success by its errors.
		Errors.Add(LOCTEXT("CustomCodeFailedToCompile", "The code failed to compile."));
	}
	TrustedHlsl = bCompiled ? MoveTemp(Hlsl) : FString();
	TrustedHlslErrors = MoveTemp(Errors);
	TrustedHlslKey = Key;
	bHasTrustedHlsl = true;
}

FString UNiagaraNodeCustomCode::GetExpectedBody() const
{
	UpdateTrustedHlsl();
	// A failed compile still has to translate in a graph view, so it leaves a body that stops the shader compile with a
	// fixed message; the details go on the node rather than into the hlsl, where user text has no business being.
	return TrustedHlslErrors.IsEmpty() ? TrustedHlsl : FString(TEXT("#error Custom Code node has errors, see the node in the graph\n"));
}

bool UNiagaraNodeCustomCode::RecompileCode(bool bMarkRequiresSynchronization)
{
	if (!IsGeneratedCode())
	{
		return false;
	}
	const bool bBodyChanged = SetGeneratedCustomHlsl(GetExpectedBody(), bMarkRequiresSynchronization);
	CompileErrors = TrustedHlslErrors;
	UpdateCompileErrorMessage();
	return bBodyChanged;
}

bool UNiagaraNodeCustomCode::RestoreTamperedBody(const TCHAR* Context)
{
	if (!IsGeneratedCode() || CustomHlsl.Equals(GetExpectedBody(), ESearchCase::CaseSensitive))
	{
		return false;
	}

	// A change to an imported function changes how the code calls it, which is not tampering.
	if (Imports.IsEmpty())
	{
		UE_LOGF(LogNiagaraEditor, Warning, "%ls: the generated hlsl of %ls did not match its code and was regenerated.", Context, *GetPathName());
	}
	else
	{
		UE_LOGF(LogNiagaraEditor, Verbose, "%ls: the generated hlsl of %ls was regenerated, as its code or an imported function changed.", Context, *GetPathName());
	}
	RecompileCode(false);
	if (UNiagaraGraph* Graph = GetNiagaraGraph())
	{
		Graph->MarkGraphRequiresSynchronization(FString::Printf(TEXT("%s restored the generated hlsl of a Custom Code node"), Context));
	}
	return true;
}

void UNiagaraNodeCustomCode::RecompileCodeAndNotifyGraph()
{
	if (RecompileCode(true))
	{
		if (UNiagaraGraph* Graph = GetNiagaraGraph())
		{
			Graph->NotifyGraphNeedsRecompile();
		}
	}
}

void UNiagaraNodeCustomCode::UpdateCompileErrorMessage()
{
	const bool bHadMessage = bHasCompilerMessage;
	const FString PreviousMessage = ErrorMsg;

	if (CompileErrors.Num() > 0)
	{
		bHasCompilerMessage = true;
		ErrorType = EMessageSeverity::Error;
		ErrorMsg = FText::Join(FText::FromString(TEXT("\n")), CompileErrors).ToString();
	}
	else if (IsGeneratedCode() || bHadMessage)
	{
		bHasCompilerMessage = false;
		ErrorMsg.Reset();
	}

	// The node widget is pushed its banner rather than polling it, so a change has to be announced.
	if (bHasCompilerMessage != bHadMessage || !ErrorMsg.Equals(PreviousMessage, ESearchCase::CaseSensitive))
	{
		if (UEdGraph* Graph = GetGraph())
		{
			Graph->NotifyNodeChanged(this);
		}
	}
}

void UNiagaraNodeCustomCode::PostLoad()
{
	Super::PostLoad();
	// The imported functions are read to compile the code, so they have to be loaded first.
	for (const FNiagaraCustomCodeImport& Import : Imports)
	{
		if (Import.CallNode != nullptr)
		{
			Import.CallNode->ConditionalPostLoad();
			if (Import.CallNode->FunctionScript != nullptr)
			{
				Import.CallNode->FunctionScript->ConditionalPostLoad();
			}
		}
	}
	ResolveImports(false, false, false);
	if (IsGeneratedCode() && !RestoreTamperedBody(TEXT("Load")))
	{
		// Still needed when the body matched, for the errors shown on the node.
		RecompileCode(false);
	}
}

void UNiagaraNodeCustomCode::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);
	RestoreTamperedBody(TEXT("Save"));
}

void UNiagaraNodeCustomCode::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
	// Compilation duplicates graphs on the game thread and may translate the copies elsewhere, so the cache is filled here.
	if (IsGeneratedCode())
	{
		UpdateTrustedHlsl();
	}
}

void UNiagaraNodeCustomCode::PostEditImport()
{
	Super::PostEditImport();
	ResolveImports(false, true, true);
	RecompileCode(false);
}

void UNiagaraNodeCustomCode::PostEditUndo()
{
	Super::PostEditUndo();
	RecompileCode(true);
}

void UNiagaraNodeCustomCode::PostPasteNode()
{
	Super::PostPasteNode();
	ResolveImports(true, true, false);
	RecompileCode(true);
}

bool UNiagaraNodeCustomCode::RefreshFromExternalChanges()
{
	const bool bChanged = Super::RefreshFromExternalChanges();
	// After Super, which rewrites the node message for function call reasons that never apply to custom code.
	if (IsGeneratedCode())
	{
		// Picks up a script created since the code was written, without loading one.
		ResolveImports(true, false, false);
		UpdateCompileErrorMessage();
	}
	return bChanged;
}

bool UNiagaraNodeCustomCode::SetGeneratedCustomHlsl(const FString& InCustomHlsl, bool bMarkRequiresSynchronization)
{
	if (CustomHlsl.Equals(InCustomHlsl, ESearchCase::CaseSensitive))
	{
		return false;
	}

	// Not recorded or dirtied when regenerating on load, which would otherwise dirty every asset the compiler's output
	// changed for just by opening it.
	if (bMarkRequiresSynchronization)
	{
		Modify();
	}
	CustomHlsl = InCustomHlsl;
	if (bMarkRequiresSynchronization && GetOuter()->IsA<UNiagaraGraph>())
	{
		MarkNodeRequiresSynchronization(__FUNCTION__, true);
	}
	return true;
}

bool UNiagaraNodeCustomCode::IsShaderCodeShown() const
{
	return bIsShaderCodeShown;
}

void UNiagaraNodeCustomCode::SetShaderCodeShown(bool bInShown)
{
	if (bIsShaderCodeShown != bInShown)
	{
		Modify();
		bIsShaderCodeShown = bInShown;
		PostEditChange();
	}
}

void UNiagaraNodeCustomCode::GetIncludeFilePaths(TArray<FNiagaraCustomHlslInclude>& OutCustomHlslIncludeFilePaths) const
{
}

TSharedPtr<SGraphNode> UNiagaraNodeCustomCode::CreateVisualWidget()
{
	return SNew(SNiagaraGraphNodeCustomHlsl, this);
}

void UNiagaraNodeCustomCode::OnRenameNode(const FString& NewName)
{
	Signature.Name = *NewName;
	FunctionDisplayName = NewName;
}

FText UNiagaraNodeCustomCode::GetHlslText() const
{
	return FText::FromString(CustomHlsl);
}

void UNiagaraNodeCustomCode::OnCustomHlslTextCommitted(const FText& InText, ETextCommit::Type InType)
{
	FString NewValue = InText.ToString();
	if (!NewValue.Equals(CustomHlsl, ESearchCase::CaseSensitive))
	{
		FScopedTransaction Transaction(LOCTEXT("CustomHlslCommit", "Edited Custom Hlsl"));
		SetCustomHlsl(NewValue);
	}
}

FText UNiagaraNodeCustomCode::GetInlineEditorText() const
{
	return IsGeneratedCode() ? FText::FromString(Code) : GetHlslText();
}

void UNiagaraNodeCustomCode::OnInlineEditorTextCommitted(const FText& InText, ETextCommit::Type InType)
{
	if (!IsGeneratedCode())
	{
		OnCustomHlslTextCommitted(InText, InType);
		return;
	}
	const FString NewCode = InText.ToString();
	if (!NewCode.Equals(Code, ESearchCase::CaseSensitive))
	{
		FScopedTransaction Transaction(LOCTEXT("CustomCodeCommit", "Edited Custom Code"));
		SetCode(NewCode);
	}
}

FText UNiagaraNodeCustomCode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	if (TitleType == ENodeTitleType::FullTitle)
	{
		return FText::Format(LOCTEXT("CustomCodeFullTitle", "{0}\n{1}"), Super::GetNodeTitle(TitleType), GetLanguageDisplayName());
	}
	return Super::GetNodeTitle(TitleType);
}

FLinearColor UNiagaraNodeCustomCode::GetNodeTitleColor() const
{
	return UEdGraphSchema_Niagara::NodeTitleColor_CustomHlsl;
}

FText UNiagaraNodeCustomCode::GetTooltipText() const
{
	return LOCTEXT("CustomHlslTooltip", "Inserts the entered hlsl code into the translated script.");
}

bool UNiagaraNodeCustomCode::GetTokensFromString(const FString& InHlsl, TArray<FStringView>& OutTokens, bool IncludeComments, bool IncludeWhitespace)
{
	if (InHlsl.Len() == 0)
	{
		return false;
	}

	FString Separators = TEXT("!;/*+-%=)(?:, []<>\"\t\r\n{}");
	const int32 TargetLength = InHlsl.Len();

	int32 TokenStart = 0;
	bool TokenIsWhitespace = true;

	auto AddToken = [&](bool DoAdd, FStringView TokenString)
	{
		if (DoAdd && (!TokenIsWhitespace || IncludeWhitespace))
		{
			OutTokens.Add(TokenString);
		}
		
		// reset the meta data about the token
		TokenIsWhitespace = true;
	};

	for (int32 i = 0; i < TargetLength; )
	{
		int32 Index = INDEX_NONE;

		const bool bWhitespace = FChar::IsWhitespace(InHlsl[i]);

		// Determine if we are a splitter character or a regular character.
		if (Separators.FindChar(InHlsl[i], Index) && Index != INDEX_NONE)
		{
			// Commit the current token, if any.
			if (i > TokenStart)
			{
				AddToken(true, FStringView(InHlsl).Mid(TokenStart, i - TokenStart));
			}

			if (!bWhitespace)
			{
				TokenIsWhitespace = false;
			}

			if (InHlsl[i] == '/' && (i + 1 != TargetLength) && InHlsl[i + 1] == '/')
			{
				// Single-line comment, everything up to the end of the line becomes a token (including the comment start and the newline).
				int32 FoundEndIdx = InHlsl.Find("\n", ESearchCase::CaseSensitive, ESearchDir::FromStart, i + 2);
				if (FoundEndIdx == INDEX_NONE)
				{
					FoundEndIdx = TargetLength - 1;
				}

				AddToken(IncludeComments, FStringView(InHlsl).Mid(i, FoundEndIdx - i + 1));
				i = FoundEndIdx + 1;
			}
			else if (InHlsl[i] == '/' && (i + 1 != TargetLength) && InHlsl[i + 1] == '*')
			{
				// Multi-line comment, all of it becomes a single token, including the start and end markers.
				int32 FoundEndIdx = InHlsl.Find("*/", ESearchCase::CaseSensitive, ESearchDir::FromStart, i + 2);
				if (FoundEndIdx != INDEX_NONE)
				{
					// Include both characters of the terminator.
					FoundEndIdx += 1;
				}
				else
				{
					// This is an unterminated multi-line comment, but there's nothing we can do at this point.
					FoundEndIdx = TargetLength - 1;
				}

				AddToken(IncludeComments, FStringView(InHlsl).Mid(i, FoundEndIdx - i + 1));
				i = FoundEndIdx + 1;
			}
			else if (InHlsl[i] == '"')
			{
				// Strings in HLSL, what?
				// This is an extension used to support calling DI functions which have specifiers. The syntax is:
				//		DIName.Function<Specifier1="Value 1", Specifier2="Value 2">();
				// The string is considered a single token, including the quotation marks.
				int32 FoundEndIdx = InHlsl.Find("\"", ESearchCase::CaseSensitive, ESearchDir::FromStart, i + 1);
				if (FoundEndIdx == INDEX_NONE)
				{
					// Unterminated string. A very weird compiler error will follow, but there's nothing we can do at this point.
					FoundEndIdx = TargetLength - 1;
				}

				AddToken(true, FStringView(InHlsl).Mid(i, FoundEndIdx - i + 1));
				i = FoundEndIdx + 1;

			}
			else
			{
				AddToken(true, FStringView(InHlsl).Mid(i, 1));
				i++;
			}

			// Start a new token after the separator.
			TokenStart = i;
		}
		else
		{
			if (!bWhitespace)
			{
				TokenIsWhitespace = false;
			}

			// This character is part of a token, continue scanning.
			i++;
		}
	}

	// We may need to pull in the last chars from the end.
	if (TokenStart < TargetLength)
	{
		AddToken(true, FStringView(InHlsl).Mid(TokenStart));
	}
	return true;
}

bool UNiagaraNodeCustomCode::GetTokens(TArray<FStringView>& OutTokens, bool IncludeComments, bool IncludeWhitespace) const
{
	return GetTokensFromString(GetSourceHlsl(), OutTokens, IncludeComments, IncludeWhitespace);
}

const FString& UNiagaraNodeCustomCode::GetSourceHlsl() const
{
	if (IsGeneratedCode())
	{
		UpdateTrustedHlsl();
		return TrustedHlsl;
	}
	return CustomHlsl;
}

bool UNiagaraNodeCustomCode::GetTranslationHlsl(FString& OutHlsl, FText& OutError) const
{
	if (IsGeneratedCode())
	{
		UpdateTrustedHlsl();
		if (!TrustedHlslErrors.IsEmpty())
		{
			OutError = FText::Format(LOCTEXT("CustomCodeHasErrors", "Custom Code node '{0}' has errors: {1}"), GetNodeTitle(ENodeTitleType::ListView), FText::Join(FText::FromString(TEXT(" ")), TrustedHlslErrors));
			return false;
		}
		OutHlsl = TrustedHlsl;
		return true;
	}
	OutHlsl = CustomHlsl;
	return true;
}

void UNiagaraNodeCustomCode::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (IsGeneratedCode())
	{
		// Any property, not just Code: an edit to the stored body from script lands here too, and is undone. Only a
		// change to the body recompiles the graph, so toggling the code view does not.
		ResolveImports(true, true, false);
		RecompileCodeAndNotifyGraph();
		return;
	}

	bool bRequiresRecompilation = false;

	if (PropertyChangedEvent.Property)
	{
		const FName PropertyName = PropertyChangedEvent.Property->GetFName();
		if (PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraNodeCustomCode, CustomHlsl))
		{
			bRequiresRecompilation = true;
		}
	}

	if (bRequiresRecompilation)
	{
		RefreshFromExternalChanges();
		GetNiagaraGraph()->NotifyGraphNeedsRecompile();
	}
}

void UNiagaraNodeCustomCode::InitAsCustomHlslDynamicInput(const FNiagaraTypeDefinition& OutputType)
{
	Modify();
	ReallocatePins();
	RequestNewTypedPin(EGPD_Input, FNiagaraTypeDefinition::GetParameterMapDef(), FName("Map"));
	RequestNewTypedPin(EGPD_Output, OutputType, FName("CustomHLSLOutput"));
	ScriptUsage = ENiagaraScriptUsage::DynamicInput;
}

bool UNiagaraNodeCustomCode::CallsImpureDataInterfaceFunctions() const
{
	TArray<FString> ImpureFunctionNames;

	FPinCollectorArray InputPins;
	GetInputPins(InputPins);

	for (const UEdGraphPin* InputPin : InputPins)
	{
		FNiagaraTypeDefinition NiagaraType = UEdGraphSchema_Niagara::PinToTypeDefinition(InputPin, ENiagaraStructConversion::Simulation);
		if (NiagaraType.IsDataInterface())
		{
			if (UNiagaraDataInterface* DataInterfaceClass = CastChecked<UNiagaraDataInterface>(NiagaraType.GetClass()->GetDefaultObject(false)))
			{
				TArray<FNiagaraFunctionSignature> FunctionSignatures;
				DataInterfaceClass->GetFunctionSignatures(FunctionSignatures);

				for (const FNiagaraFunctionSignature& FunctionSignature : FunctionSignatures)
				{
					if (UE::Niagara::CustomCode::IsImpureDataInterfaceFunction(NiagaraType.GetClass(), FunctionSignature))
					{
						TStringBuilder<256> Builder;
						InputPin->PinName.AppendString(Builder);
						Builder.AppendChar(TCHAR('.'));
						FunctionSignature.Name.AppendString(Builder);

						ImpureFunctionNames.AddUnique(Builder.ToString());
					}
				}
			}
		}
	}

	if (!ImpureFunctionNames.IsEmpty())
	{
		TArray<FStringView> CustomHlslTokens;
		GetTokensFromString(GetSourceHlsl(), CustomHlslTokens, false, false);

		for (const FString& ImpureFunctionName : ImpureFunctionNames)
		{
			if (CustomHlslTokens.Contains(ImpureFunctionName))
			{
				return true;
			}
		}
	}

	return false;

}

bool UNiagaraNodeCustomCode::IsPinNameEditableUponCreation(const UEdGraphPin* GraphPinObj) const
{
	if (GraphPinObj == PinPendingRename && ScriptUsage != ENiagaraScriptUsage::DynamicInput)
	{
		return true;
	}
	else
	{
		return false;
	}
}

bool UNiagaraNodeCustomCode::IsPinNameEditable(const UEdGraphPin* GraphPinObj) const
{

	const UEdGraphSchema_Niagara* Schema = GetDefault<UEdGraphSchema_Niagara>();
	FNiagaraTypeDefinition TypeDef = Schema->PinToTypeDefinition(GraphPinObj);
	if (TypeDef.IsValid() && GraphPinObj &&  CanRenamePin(GraphPinObj) && ScriptUsage != ENiagaraScriptUsage::DynamicInput)
	{
		return true;
	}
	else
	{
		return false;
	}
}

bool UNiagaraNodeCustomCode::VerifyEditablePinName(const FText& InName, FText& OutErrorMessage, const UEdGraphPin* InGraphPinObj)  const
{
	// Check to see if the symbol has to be mangled to be valid hlsl. If it does, then prevent it from being 
	// valid. This helps clear up any ambiguity downstream in the translator.
	FString NewName = InName.ToString();
	FString SanitizedNewName = FNiagaraHlslTranslator::GetSanitizedSymbolName(NewName);

	if (NewName != SanitizedNewName || NewName.Len() == 0)
	{
		OutErrorMessage = FText::Format(LOCTEXT("InvalidPinName_Restricted", "Pin \"{0}\" cannot be renamed to \"{1}\". Certain words are restricted, as are spaces and special characters. Suggestion: \"{2}\""), InGraphPinObj->GetDisplayName(), InName, FText::FromString(SanitizedNewName));
		return false;
	}
	TSet<FName> Names;
	for (int32 i = 0; i < Pins.Num(); i++)
	{
		if (Pins[i] != InGraphPinObj)
			Names.Add(Pins[i]->GetFName());
	}
	if (Names.Contains(*NewName))
	{
		OutErrorMessage = FText::Format(LOCTEXT("InvalidPinName_Conflicts", "Pin \"{0}\" cannot be renamed to \"{1}\" as it conflicts with another name in use. Suggestion: \"{2}\""), InGraphPinObj->GetDisplayName(), InName, FText::FromName(FNiagaraUtilities::GetUniqueName(*SanitizedNewName, Names)));
		return false;
	}
	OutErrorMessage = FText::GetEmpty();
	return true;
}

bool UNiagaraNodeCustomCode::CommitEditablePinName(const FText& InName, UEdGraphPin* InGraphPinObj, bool bSuppressEvents, bool bShouldTransact)
{
	if (Pins.Contains(InGraphPinObj))
	{
		FScopedTransaction RenamePinTransaction(LOCTEXT("Rename Pin", "Renamed pin"), bShouldTransact);
		Modify();
		InGraphPinObj->Modify();

		FString OldPinName = InGraphPinObj->PinName.ToString();
		InGraphPinObj->PinName = *InName.ToString();
		InGraphPinObj->PinFriendlyName = InName;
		if (bSuppressEvents == false)
			OnPinRenamed(InGraphPinObj, OldPinName);

		return true;
	}
	return false;
}

bool UNiagaraNodeCustomCode::CancelEditablePinName(const FText& InName, UEdGraphPin* InGraphPinObj)
{
	if (InGraphPinObj == PinPendingRename)
	{
		PinPendingRename = nullptr;
	}
	return true;
}


/** Called when a new typed pin is added by the user. */
void UNiagaraNodeCustomCode::OnNewTypedPinAdded(UEdGraphPin*& NewPin)
{
	TSet<FName> Names;
	for (int32 i = 0; i < Pins.Num(); i++)
	{
		if (Pins[i] != NewPin)
			Names.Add(Pins[i]->GetFName());
	}
	FNameBuilder OriginalPinName(NewPin->GetFName());
	const FName SanitizedName = *FNiagaraHlslTranslator::GetSanitizedSymbolName(OriginalPinName.ToView());
	FName Name = FNiagaraUtilities::GetUniqueName(SanitizedName, Names);
	NewPin->PinName = Name;
	UNiagaraNodeWithDynamicPins::OnNewTypedPinAdded(NewPin);
	RebuildSignatureFromPins();
	PinPendingRename = NewPin;
	RecompileCodeAndNotifyGraph();
}

/** Called when a pin is renamed. */
void UNiagaraNodeCustomCode::OnPinRenamed(UEdGraphPin* RenamedPin, const FString& OldPinName)
{
	UNiagaraNodeWithDynamicPins::OnPinRenamed(RenamedPin, OldPinName);
	RebuildSignatureFromPins();
	RecompileCodeAndNotifyGraph();
}

/** Removes a pin from this node with a transaction. */
void UNiagaraNodeCustomCode::RemoveDynamicPin(UEdGraphPin* Pin)
{
	UNiagaraNodeWithDynamicPins::RemoveDynamicPin(Pin);
	RebuildSignatureFromPins();
	RecompileCodeAndNotifyGraph();
}

void UNiagaraNodeCustomCode::MoveDynamicPin(UEdGraphPin* Pin, int32 DirectionToMove)
{
	UNiagaraNodeWithDynamicPins::MoveDynamicPin(Pin, DirectionToMove);
	RebuildSignatureFromPins();
	RecompileCodeAndNotifyGraph();
}

void UNiagaraNodeCustomCode::BuildParameterMapHistory(FNiagaraParameterMapHistoryBuilder& OutHistory, bool bRecursive /*= true*/, bool bFilterForCompilation /*= true*/) const
{
	Super::BuildParameterMapHistory(OutHistory, bRecursive, bFilterForCompilation);
	if (!IsNodeEnabled() && OutHistory.GetIgnoreDisabled())
	{
		RouteParameterMapAroundMe(OutHistory, bRecursive);
		return;
	}

	TArray<FStringView> TokenViews;
	GetTokens(TokenViews, false, false);
	TArray<FString> Tokens;
	Tokens.Reset(TokenViews.Num());
	for (const FStringView View : TokenViews)
	{
		Tokens.Push(FString(View));
	}

	FPinCollectorArray InputPins;
	GetInputPins(InputPins);

	FPinCollectorArray OutputPins;
	GetOutputPins(OutputPins);

	int32 ParamMapIdx = INDEX_NONE;
	// This only works currently if the input pins are in the same order as the signature pins.
	if (InputPins.Num() == Signature.Inputs.Num() + 1 && OutputPins.Num() == Signature.Outputs.Num() + 1)// the add pin is extra
	{
		TArray<FNiagaraVariable> LocalVars;
		bool bHasParamMapInput = false;
		bool bHasParamMapOutput = false;
		for (int32 i = 0; i < InputPins.Num(); i++)
		{
			if (IsAddPin(InputPins[i]))
				continue;

			FNiagaraVariable Input = Signature.Inputs[i];
			if (Input.GetType() == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				bHasParamMapInput = true;
				if (InputPins[i]->LinkedTo.Num() != 0)
				{
					ParamMapIdx = OutHistory.TraceParameterMapOutputPin(InputPins[i]->LinkedTo[0]);
				}
			}
			else
			{
				LocalVars.Add(Input);
			}
		}

		for (int32 i = 0; i < OutputPins.Num(); i++)
		{
			if (IsAddPin(OutputPins[i]))
				continue;

			FNiagaraVariable Output = Signature.Outputs[i];
			if (Output.GetType() == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				bHasParamMapOutput = true;
				OutHistory.RegisterParameterMapPin(ParamMapIdx, OutputPins[i]);
			}
			else
			{
				LocalVars.Add(Output);
			}
		}

		TArray<FString> PossibleNamespaces;
		FNiagaraParameterUtilities::GetValidNamespacesForReading(OutHistory.GetBaseUsageContext(), 0, PossibleNamespaces);

		if ((bHasParamMapOutput || bHasParamMapInput) && ParamMapIdx != INDEX_NONE)
		{
			for (int32 i = 0; i < Tokens.Num(); i++)
			{
				bool bFoundLocal = false;
				if (INDEX_NONE != FNiagaraVariable::SearchArrayForPartialNameMatch(LocalVars, *Tokens[i]))
				{
					bFoundLocal = true;
				}

				if (!bFoundLocal && Tokens[i].Contains(TEXT("."))) // Only check tokens with namespaces in them..
				{
					for (const FString& ValidNamespace : PossibleNamespaces)
					{
						// There is one possible path here, one where we're using the namespace as-is from the valid list.
						if (Tokens[i].StartsWith(ValidNamespace, ESearchCase::CaseSensitive))
						{
							OutHistory.HandleExternalVariableRead(ParamMapIdx, *Tokens[i]);
						}
					}
				}
			}
		}
	}
}

// Hashes the comment-stripped source, as shader file hashes do, so the hash depends neither on comment text nor on line endings
FNiagaraCompileHash GetStrippedSourceHash(const TArray<ANSICHAR>& StrippedSource)
{
	return FNiagaraCompileHash::HashBuffer(MakeMemoryView(StrippedSource));
}

void UNiagaraNodeCustomCode::GatherExternalDependencyData(ENiagaraScriptUsage InUsage, const FGuid& InUsageId, FNiagaraScriptHashCollector& HashCollector) const
{
	// Through the call nodes, as a function call node in the graph would, so editing an imported function recompiles callers.
	for (const FNiagaraCustomCodeImport& Import : Imports)
	{
		if (Import.CallNode != nullptr)
		{
			Import.CallNode->GatherExternalDependencyData(InUsage, InUsageId, HashCollector);
		}
	}

	// Through GetIncludeFilePaths, so a subclass that hands the translator no includes is not hashed on them either.
	// Absolute paths are hashed ahead of virtual ones, the order this has always used, so existing compile ids hold.
	TArray<FNiagaraCustomHlslInclude> Includes;
	GetIncludeFilePaths(Includes);
	Includes.StableSort([](const FNiagaraCustomHlslInclude& A, const FNiagaraCustomHlslInclude& B) { return !A.bIsVirtual && B.bIsVirtual; });
	for (const FNiagaraCustomHlslInclude& Include : Includes)
	{
		if (Include.bIsVirtual)
		{
			FShaderSharedAnsiStringPtr StrippedSource;
			if (LoadShaderSourceFile(*Include.FilePath, SP_PCD3D_SM5, nullptr, nullptr, nullptr, &StrippedSource) && StrippedSource.IsValid())
			{
				HashCollector.AddHash(GetStrippedSourceHash(*StrippedSource), Include.FilePath);
			}
		}
		else if (FString FileContents; FFileHelper::LoadFileToString(FileContents, *Include.FilePath))
		{
			TArray<ANSICHAR> StrippedSource;
			ShaderConvertAndStripComments(FileContents, StrippedSource);
			HashCollector.AddHash(GetStrippedSourceHash(StrippedSource), Include.FilePath);
		}
	}
}

// Replace items in the tokens array if they start with the src string or optionally src string and a namespace delimiter
uint32 UNiagaraNodeCustomCode::ReplaceExactMatchTokens(TArray<FString>& Tokens, FStringView SrcString, FStringView ReplaceString, bool bAllowNamespaceSeparation)
{
	const int32 SrcLength = SrcString.Len();

	uint32 Count = 0;
	for (int32 i = 0; i < Tokens.Num(); i++)
	{
		if (FStringView(Tokens[i]).StartsWith(SrcString, ESearchCase::CaseSensitive))
		{
			const int32 TokenLength = Tokens[i].Len();

			if (TokenLength > SrcLength)
			{
				if (bAllowNamespaceSeparation && Tokens[i][SrcLength] == TCHAR('.'))
				{
					Tokens[i] = ReplaceString + Tokens[i].Mid(SrcLength);
					++Count;
				}
			}
			else
			{
				Tokens[i] = ReplaceString;
				++Count;
			}
		}
	}
	return Count;
}


bool UNiagaraNodeCustomCode::AllowNiagaraTypeForAddPin(const FNiagaraTypeDefinition& InType) const
{
	if (IsGeneratedCode())
	{
		// Map pins put the node in the execution chain; the code itself cannot touch the map yet.
		return UE::Niagara::CustomCode::IsSupportedPinType(InType) || InType == FNiagaraTypeDefinition::GetParameterMapDef();
	}
	return Super::AllowNiagaraTypeForAddPin(InType) || InType.IsDataInterface();
}

bool UNiagaraNodeCustomCode::AllowNiagaraTypeForAddPin(const FNiagaraTypeDefinition& InType, EEdGraphPinDirection InDirection) const
{
	if (IsGeneratedCode())
	{
		return AllowNiagaraTypeForAddPin(InType) && !(InDirection == EGPD_Output && InType.IsDataInterface());
	}
	if (AllowNiagaraTypeForAddPin(InType))
	{
		if (InType.IsStatic() && InDirection == EGPD_Output)
			return false;
		else
			return true;
	}
	return false;
}

bool UNiagaraNodeCustomCode::ReferencesVariable(const FNiagaraVariableBase& InVar) const
{
	// for now we'll just do a text search through the non-comment code strings to see if we can find
	// the name of the provided variable
	// todo - all variable references in custom code should be explicit and typed
	TArray<FStringView> Tokens;

	GetTokens(Tokens, false, false);

	const FString VariableName = InVar.GetName().ToString();

	for (const FStringView& Token : Tokens)
	{
		if (Token.Contains(VariableName))
		{
			return true;
		}
	}

	return false;
}

void UNiagaraNodeCustomCode::RebuildSignatureFromPins()
{
	Modify();
	FNiagaraFunctionSignature Sig = Signature;
	Sig.Inputs.Empty();
	Sig.Outputs.Empty();

	FPinCollectorArray InputPins;
	FPinCollectorArray OutputPins;
	GetInputPins(InputPins);
	GetOutputPins(OutputPins);

	const UEdGraphSchema_Niagara* Schema = Cast<UEdGraphSchema_Niagara>(GetSchema());

	for (UEdGraphPin* Pin : InputPins)
	{
		if (IsAddPin(Pin))
		{
			continue;
		}
		// Data interface and object inputs hold no inline value, so asking for a default would only warn.
		const FNiagaraTypeDefinition PinType = Schema->PinToTypeDefinition(Pin);
		const bool bNeedsValue = !PinType.IsDataInterface() && !PinType.IsUObject();
		Sig.Inputs.Add(Schema->PinToNiagaraVariable(Pin, bNeedsValue));
	}

	for (UEdGraphPin* Pin : OutputPins)
	{
		if (IsAddPin(Pin))
		{
			continue;
		}
		Sig.Outputs.Add(Schema->PinToNiagaraVariable(Pin, false));
	}

	Signature = Sig;
}

#undef LOCTEXT_NAMESPACE



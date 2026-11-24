// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraNodeCustomCode.h"

#include "CustomCode/NiagaraCustomCodeCompiler.h"
#include "EdGraphSchema_Niagara.h"
#include "Hash/xxhash.h"
#include "Misc/FileHelper.h"
#include "NiagaraEditorCommon.h"
#include "NiagaraGraph.h"
#include "NiagaraHlslTranslator.h"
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
	return Builder.Finalize().Hash;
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

	UE_LOGF(LogNiagaraEditor, Warning, "%ls: the generated hlsl of %ls did not match its code and was regenerated.", Context, *GetPathName());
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
	RecompileCode(true);
}

bool UNiagaraNodeCustomCode::RefreshFromExternalChanges()
{
	const bool bChanged = Super::RefreshFromExternalChanges();
	// After Super, which rewrites the node message for function call reasons that never apply to custom code.
	if (IsGeneratedCode())
	{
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



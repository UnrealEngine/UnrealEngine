// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeCustomCode.generated.h"

class UNiagaraScript;
struct FNiagaraCustomHlslInclude;

/**
 * A function whose body is written as code, in the language of the subclass. Hand written hlsl is compiled as written.
 * Every other language keeps its source in Code and is compiled by the editor, and for those the translator never reads
 * the stored CustomHlsl: it compiles Code itself, through GetTranslationHlsl, into a cache that is not a property, so
 * neither saved data nor reflection can reach what gets compiled. The stored body is then a copy for display, search and
 * the compile hash, regenerated on load, import, paste, undo, any property edit and save.
 *
 * Each language is its own class, so hosts that allow list classes can allow a language by allowing its node (see
 * UNiagaraEditorSettings::IsCustomCodeAllowed), and adding a language means adding a subclass: the graph menu and the
 * translator find it through this class.
 */
UCLASS(Abstract, MinimalAPI)
class UNiagaraNodeCustomCode : public UNiagaraNodeFunctionCall
{
	GENERATED_UCLASS_BODY()

public:
	// The concrete node classes, one per language, in name order.
	static NIAGARAEDITOR_API TArray<UClass*> GetNodeClasses();

	// The name of the language the node is written in, for its title and messages.
	virtual FText GetLanguageDisplayName() const PURE_VIRTUAL(UNiagaraNodeCustomCode::GetLanguageDisplayName, return FText::GetEmpty(););

	// Whether the graph menu offers the node. A node that needs something else loaded to compile says so here.
	virtual bool IsOfferedInGraphMenu() const
	{
		return true;
	}

	// Gives a node the graph menu has just created its starting code.
	virtual void SetDefaultCode()
	{
	}

	const FString& GetCustomHlsl() const;
	virtual void SetCustomHlsl(const FString& InCustomHlsl);

	// Whether the body is compiled by the editor from Code, rather than being hand written hlsl.
	virtual bool IsGeneratedCode() const
	{
		return false;
	}

	// The source of a generated language. Unused for hand written hlsl, whose source is the body itself.
	const FString& GetCode() const
	{
		return Code;
	}

	NIAGARAEDITOR_API void SetCode(const FString& InCode);

	// Errors from the last compile of Code. Always empty for hand written hlsl.
	const TArray<FText>& GetCompileErrors() const
	{
		return CompileErrors;
	}

	bool IsShaderCodeShown() const;
	void SetShaderCodeShown(bool bInShown);

	virtual void GetIncludeFilePaths(TArray<FNiagaraCustomHlslInclude>& OutCustomHlslIncludeFilePaths) const;

	/**
	 * The hlsl this node stands for, which tokens and data interface usage are read from. The stored body for hand written
	 * hlsl; for a generated language, what Code compiles to, so the stored copy is never what is analyzed or compiled.
	 */
	virtual const FString& GetSourceHlsl() const;

	/**
	 * The hlsl the translator compiles for this node, or false with the reason when Code does not compile. Game thread only.
	 */
	virtual bool GetTranslationHlsl(FString& OutHlsl, FText& OutError) const;

	//~ Begin UObject Interface
	virtual void PostLoad() override;
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
	virtual void PostDuplicate(bool bDuplicateForPIE) override;
	virtual void PostEditImport() override;
	virtual void PostEditUndo() override;
	//~ End UObject Interface

	virtual void PostPasteNode() override;
	virtual bool RefreshFromExternalChanges() override;

	UPROPERTY()
	ENiagaraScriptUsage ScriptUsage;

	virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;
	virtual void OnRenameNode(const FString& NewName) override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;

	FText GetHlslText() const;
	void OnCustomHlslTextCommitted(const FText& InText, ETextCommit::Type InType);

	/**
	 * The text the node's inline code editor shows and commits. Separate from GetHlslText because a subclass can author
	 * its body from some other source, and the hlsl itself is still what the clipboard and search text want.
	 */
	virtual FText GetInlineEditorText() const;
	virtual void OnInlineEditorTextCommitted(const FText& InText, ETextCommit::Type InType);

	bool GetTokens(TArray<FStringView>& OutTokens, bool IncludeComments = true, bool IncludeWhitespace = true) const;

	virtual void BuildParameterMapHistory(FNiagaraParameterMapHistoryBuilder& OutHistory, bool bRecursive = true, bool bFilterForCompilation = true) const override;
	virtual void GatherExternalDependencyData(ENiagaraScriptUsage InUsage, const FGuid& InUsageId, FNiagaraScriptHashCollector& HashCollector) const override;

	// Replace items in the tokens array if they start with the src string or optionally src string and a namespace delimiter
	static uint32 ReplaceExactMatchTokens(TArray<FString>& Tokens, FStringView SrcString, FStringView ReplaceString, bool bAllowNamespaceSeparation);

	virtual bool AllowNiagaraTypeForAddPin(const FNiagaraTypeDefinition& InType) const override;
	virtual bool AllowNiagaraTypeForAddPin(const FNiagaraTypeDefinition& InType, EEdGraphPinDirection InDirection) const override;

	virtual bool ReferencesVariable(const FNiagaraVariableBase& InVar) const;

	static bool GetTokensFromString(const FString& InHlsl, TArray<FStringView>& OutTokens, bool IncludeComments = true, bool IncludeWhitespace = true);

	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;

	void InitAsCustomHlslDynamicInput(const FNiagaraTypeDefinition& OutputType);

	bool CallsImpureDataInterfaceFunctions() const;

protected:
	virtual bool AllowDynamicPins() const override { return true; }
	virtual bool GetValidateDataInterfaces() const override { return false; }
	virtual bool VerifyEditablePinName(const FText& InName, FText& OutErrorMessage, const UEdGraphPin* InGraphPinObj) const override;
	virtual bool IsPinNameEditableUponCreation(const UEdGraphPin* Pin) const override;
	virtual bool IsPinNameEditable(const UEdGraphPin* Pin) const override;
	virtual bool CommitEditablePinName(const FText& InName, UEdGraphPin* InGraphPinObj, bool bSuppressEvents = false, bool bShouldTransact = true) override;
	virtual bool CancelEditablePinName(const FText& InName, UEdGraphPin* InGraphPinObj) override;

	virtual bool CanModifyPin(const UEdGraphPin* Pin) const override { return UNiagaraNodeWithDynamicPins::CanModifyPin(Pin); }
	virtual bool CanRenamePin(const UEdGraphPin* Pin) const override { return UNiagaraNodeWithDynamicPins::CanRenamePin(Pin); }
	virtual bool CanRemovePin(const UEdGraphPin* Pin) const override { return UNiagaraNodeWithDynamicPins::CanRemovePin(Pin); }
	virtual bool CanMovePin(const UEdGraphPin* Pin, int32 DirectionToMove) const override {	return UNiagaraNodeWithDynamicPins::CanMovePin(Pin, DirectionToMove); }

	/** Called when a new typed pin is added by the user. */
	virtual void OnNewTypedPinAdded(UEdGraphPin*& NewPin) override;

	/** Called when a pin is renamed. */
	virtual void OnPinRenamed(UEdGraphPin* RenamedPin, const FString& OldPinName) override;

	/** Removes a pin from this node with a transaction. */
	virtual void RemoveDynamicPin(UEdGraphPin* Pin) override;

	virtual void MoveDynamicPin(UEdGraphPin* Pin, int32 DirectionToMove) override;

	void RebuildSignatureFromPins();

	// Compiles Code against the signature, for a node whose code is generated. Returns false with the reasons in OutErrors
	// when the source is rejected.
	virtual bool CompileCode(FString& OutHlsl, TArray<FText>& OutErrors) const;

	/**
	 * Replaces the body without refreshing the node, for bodies generated from some other source. Unlike SetCustomHlsl
	 * this never reallocates pins, so it is safe from PostLoad and from inside the pin hooks. PostLoad passes false for
	 * bMarkRequiresSynchronization: the compile hash covers the body, so the script still recompiles. Returns whether the
	 * body changed.
	 */
	bool SetGeneratedCustomHlsl(const FString& InCustomHlsl, bool bMarkRequiresSynchronization);

	UEdGraphPin* PinPendingRename;

private:
	// The hand written body, or for a generated language a copy of what Code compiles to, which is never compiled itself.
	UPROPERTY(EditAnywhere, Category = "HLSL", meta = (MultiLine = true))
	FString CustomHlsl;

	UPROPERTY(EditAnywhere, Category = "Code", meta = (MultiLine = true))
	FString Code;

	// Not saved: rebuilt with the body every time the node loads.
	TArray<FText> CompileErrors;

	// What Code compiles to against the current pins. Not properties, see the class comment. Filled on first use and again
	// whenever Code or the pins no longer match the key they were compiled for.
	mutable FString TrustedHlsl;
	mutable TArray<FText> TrustedHlslErrors;
	mutable uint64 TrustedHlslKey = 0;
	mutable bool bHasTrustedHlsl = false;

	uint64 ComputeTrustedHlslKey() const;
	void UpdateTrustedHlsl() const;

	// The body CustomHlsl should hold for the current Code.
	FString GetExpectedBody() const;

	// Compiles Code against the current pins and stores the result as the body. Returns whether the body changed.
	bool RecompileCode(bool bMarkRequiresSynchronization);

	// Puts the stored body back when it does not match Code, and makes the graph recompile since anything compiled from the
	// stored body is suspect. Returns whether it had to.
	bool RestoreTamperedBody(const TCHAR* Context);

	// Recompiles a generated language after an edit, and has the graph recompile if the body changed.
	void RecompileCodeAndNotifyGraph();

	// Surfaces compile errors on the node, since the body still translates (to an #error) and would otherwise look valid.
	void UpdateCompileErrorMessage();

	// Is the shader code UI shown?
	UPROPERTY()
	bool bIsShaderCodeShown;
};

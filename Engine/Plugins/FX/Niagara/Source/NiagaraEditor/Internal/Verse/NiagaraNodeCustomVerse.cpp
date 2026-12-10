// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/NiagaraNodeCustomVerse.h"

#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "NiagaraGraph.h"
#include "ScopedTransaction.h"
#include "TimerManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraNodeCustomVerse)

#define LOCTEXT_NAMESPACE "NiagaraNodeCustomVerse"

namespace UE::Niagara::Verse::Private
{

static TSharedPtr<INiagaraVerseNodeCompiler> GVerseNodeCompiler;

}

void INiagaraVerseNodeCompiler::Register(TSharedRef<INiagaraVerseNodeCompiler> InCompiler)
{
	UE::Niagara::Verse::Private::GVerseNodeCompiler = InCompiler;
}

void INiagaraVerseNodeCompiler::Unregister(TSharedRef<INiagaraVerseNodeCompiler> InCompiler)
{
	if (UE::Niagara::Verse::Private::GVerseNodeCompiler == InCompiler)
	{
		UE::Niagara::Verse::Private::GVerseNodeCompiler.Reset();
	}
}

TSharedPtr<INiagaraVerseNodeCompiler> INiagaraVerseNodeCompiler::Get()
{
	return UE::Niagara::Verse::Private::GVerseNodeCompiler;
}

UNiagaraNodeCustomVerse::UNiagaraNodeCustomVerse(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Signature.Name = TEXT("Custom Verse");
	FunctionDisplayName = Signature.Name.ToString();
}

bool UNiagaraNodeCustomVerse::NeedsRecompile(const FString& InCustomVerse) const
{
	return bStructContextChanged || bSignatureChanged || !InCustomVerse.Equals(CompiledVerse, ESearchCase::CaseSensitive);
}

void UNiagaraNodeCustomVerse::RecompileVerseAndNotifyGraph()
{
	RecompileVerse();

	// Force the owning script to recompile so the freshly generated HLSL is picked up (SetCustomHlsl's
	// MarkNodeRequiresSynchronization alone can leave the shader built from the previous body).
	if (UNiagaraGraph* Graph = GetNiagaraGraph())
	{
		Graph->NotifyGraphNeedsRecompile();
	}
}

void UNiagaraNodeCustomVerse::RequestRecompileForSignatureChange()
{
	bSignatureChanged = true;
	UpdateVerseErrorMessage();

	// Coalesced, so building a generated node's pins one at a time costs one recompile rather than one per pin.
	if (bRecompilePending || GEditor == nullptr)
	{
		return;
	}
	bRecompilePending = true;
	GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,
		[this]()
		{
			bRecompilePending = false;
			if (NeedsRecompile(CustomVerse))
			{
				RecompileVerseAndNotifyGraph();
			}
		}));
}

void UNiagaraNodeCustomVerse::SetCustomVerse(const FString& InCustomVerse)
{
	if (NeedsRecompile(InCustomVerse))
	{
		Modify();
		CustomVerse = InCustomVerse;
		RecompileVerseAndNotifyGraph();
	}
}

void UNiagaraNodeCustomVerse::SetStructContext(const FNiagaraVerseNodeStructContext& InStructContext)
{
	Modify();
	StructContext = InStructContext;
	bStructContextChanged = true;
}

void UNiagaraNodeCustomVerse::RecompileVerse()
{
	const TSharedPtr<INiagaraVerseNodeCompiler> Compiler = INiagaraVerseNodeCompiler::Get();
	if (!Compiler.IsValid())
	{
		// The cached body is left alone rather than invalidated, so a node opened without the Verse plugin still
		// translates as it last did. CompiledVerse is not advanced, which is what keeps the node reported as stale.
		UpdateVerseErrorMessage();
		return;
	}

	bStructContextChanged = false;
	bSignatureChanged = false;
	LastCompileErrors.Reset();
	CompiledVerse = CustomVerse;

	FString GeneratedHlsl;
	if (Compiler->CompileVerseToHlsl(Signature, CustomVerse, StructContext, GeneratedHlsl, LastCompileErrors))
	{
		SetCustomHlsl(GeneratedHlsl);
	}
	else
	{
		// On failure, emit a body that keeps the generated function valid but flags the error at compile time.
		FString ErrorText;
		for (const FText& Error : LastCompileErrors)
		{
			// Errors run to several lines, and an uncommented continuation would be compiled as hlsl.
			ErrorText += TEXT("// ") + Error.ToString().Replace(TEXT("\n"), TEXT("\n// ")) + TEXT("\n");
		}
		SetCustomHlsl(ErrorText + TEXT("#error Custom Verse node failed to compile\n"));
	}

	UpdateVerseErrorMessage();
}

void UNiagaraNodeCustomVerse::UpdateVerseErrorMessage()
{
	const bool bHadMessage = bHasCompilerMessage;
	const FString PreviousMessage = ErrorMsg;

	if (NeedsRecompile(CustomVerse))
	{
		bHasCompilerMessage = true;
		ErrorType = EMessageSeverity::Error;
		ErrorMsg = LOCTEXT("CustomVerseStale", "The Verse source has not been compiled, so this node still translates as the hlsl it was last built from. Open this asset with the NiagaraVerse plugin enabled.").ToString();
	}
	else if (LastCompileErrors.Num() > 0)
	{
		bHasCompilerMessage = true;
		ErrorType = EMessageSeverity::Error;
		ErrorMsg = FText::Join(FText::FromString(TEXT("\n")), LastCompileErrors).ToString();
	}
	else
	{
		bHasCompilerMessage = false;
		ErrorMsg.Reset();
	}

	// The banner is pushed into the node widget rather than polled, and the recompile notification names no node, so
	// the graph panel ignores it. Without a notification of our own an edit that clears the error leaves the old
	// banner up, and the edit after that shows the state before it.
	if (bHasCompilerMessage != bHadMessage || !ErrorMsg.Equals(PreviousMessage, ESearchCase::CaseSensitive))
	{
		if (UEdGraph* Graph = GetGraph())
		{
			Graph->NotifyNodeChanged(this);
		}
	}
}

const FString& UNiagaraNodeCustomVerse::GetGeneratedHlsl() const
{
	return GetCustomHlsl();
}

void UNiagaraNodeCustomVerse::SetFunctionName(const FString& InName)
{
	OnRenameNode(InName);
}

FText UNiagaraNodeCustomVerse::GetInlineEditorText() const
{
	return FText::FromString(CustomVerse);
}

void UNiagaraNodeCustomVerse::OnInlineEditorTextCommitted(const FText& InText, ETextCommit::Type InType)
{
	const FString NewValue = InText.ToString();
	if (NeedsRecompile(NewValue))
	{
		FScopedTransaction Transaction(LOCTEXT("CustomVerseCommit", "Edited Custom Verse"));
		SetCustomVerse(NewValue);
	}
}

void UNiagaraNodeCustomVerse::PostLoad()
{
	Super::PostLoad();
	// After Super, which clears the message it owns, so a node that loads stale keeps saying so.
	UpdateVerseErrorMessage();
}

void UNiagaraNodeCustomVerse::OnNewTypedPinAdded(UEdGraphPin*& NewPin)
{
	Super::OnNewTypedPinAdded(NewPin);
	RequestRecompileForSignatureChange();
}

void UNiagaraNodeCustomVerse::OnPinRenamed(UEdGraphPin* RenamedPin, const FString& OldPinName)
{
	Super::OnPinRenamed(RenamedPin, OldPinName);
	RequestRecompileForSignatureChange();
}

void UNiagaraNodeCustomVerse::RemoveDynamicPin(UEdGraphPin* Pin)
{
	Super::RemoveDynamicPin(Pin);
	RequestRecompileForSignatureChange();
}

void UNiagaraNodeCustomVerse::MoveDynamicPin(UEdGraphPin* Pin, int32 DirectionToMove)
{
	Super::MoveDynamicPin(Pin, DirectionToMove);
	RequestRecompileForSignatureChange();
}

FText UNiagaraNodeCustomVerse::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return FText::FromString(FunctionDisplayName.IsEmpty() ? TEXT("Custom Verse") : FunctionDisplayName);
}

FText UNiagaraNodeCustomVerse::GetTooltipText() const
{
	return LOCTEXT("CustomVerseTooltip", "Authors a restricted subset of Verse that is compiled to HLSL and inserted into the translated script.");
}

FLinearColor UNiagaraNodeCustomVerse::GetNodeTitleColor() const
{
	return FLinearColor(0.2f, 0.5f, 0.9f);
}

void UNiagaraNodeCustomVerse::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UNiagaraNodeCustomVerse, CustomVerse))
	{
		RecompileVerseAndNotifyGraph();
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

#undef LOCTEXT_NAMESPACE

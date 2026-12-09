// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "NiagaraValidationRule.generated.h"

class FNiagaraSystemViewModel;
class UNiagaraStackEntry;

UENUM()
enum class ENiagaraValidationScope : uint8
{
	/** The rule only runs on project content, skipping assets owned by the engine or an engine plugin. */
	ProjectContentOnly,
	/** The rule runs on every asset, including engine and engine plugin content. */
	AllContent,
};

UENUM()
enum class ENiagaraValidationSeverity
{
	/** Just an info message for the user. */
	Info,
	/** Could be a potential problem, for example bad performance. */
	Warning,
	/** A problem that must be fixed for the content to be valid. */
	Error,
};

DECLARE_DELEGATE(FNiagaraValidationFixDelegate);

/** Delegate wrapper to automatically fix content that fails validation checks. */
struct FNiagaraValidationFix
{
	FNiagaraValidationFix() {}
	FNiagaraValidationFix(FText InDescription, FNiagaraValidationFixDelegate InFixDelegate)
	: Description(InDescription)
	, FixDelegate(InFixDelegate)
	{
	}
	
	FText Description;
	FNiagaraValidationFixDelegate FixDelegate;
};

struct FNiagaraValidationResult
{
	FNiagaraValidationResult() {}
	FNiagaraValidationResult(ENiagaraValidationSeverity InSeverity, FText InSummaryText, FText InDescription, TWeakObjectPtr<UObject> InSourceObject)
		: Severity(InSeverity), SummaryText(InSummaryText), Description(InDescription), SourceObject(InSourceObject) {}

	ENiagaraValidationSeverity Severity = ENiagaraValidationSeverity::Info;

	FText SummaryText;
	FText Description;
	TWeakObjectPtr<UObject> SourceObject;
	TArray<FNiagaraValidationFix> Fixes;
	TArray<FNiagaraValidationFix> Links;
};

struct FNiagaraValidationContext
{
	// the view model for the whole Niagara system
	TSharedPtr<FNiagaraSystemViewModel> ViewModel;

	// if set then this stack entry requested the validation
	UNiagaraStackEntry* Source = nullptr;

	// package of the asset under validation; callers that validate a duplicate must set this, as the view model's system is then transient
	FName SourcePackageName;
};

/**
Base class for system validation logic. 
These allow Niagara systems to be inspected for content validation either at save time or from a commandlet.
*/
UCLASS(abstract, EditInlineNew, MinimalAPI, Config=Editor)
class UNiagaraValidationRule : public UObject
{
	GENERATED_BODY()

public:
	bool IsEnabled() const { return bIsConfigDisabled == false && GetClass()->HasAnyClassFlags(CLASS_Deprecated) == false; }

	/** Returns true when the rule is enabled and its scope covers an asset in the given package. */
	NIAGARA_API bool ShouldRun(FName SourcePackageName) const;

#if WITH_EDITOR
	NIAGARA_API virtual void CheckValidity(const FNiagaraValidationContext& Context, TArray<FNiagaraValidationResult>& OutResults) const;
#endif

	NIAGARA_API static bool IsUEFNMode();

	/** Returns true if the package is owned by the engine or by a plugin shipped with the engine. */
	NIAGARA_API static bool IsEngineContent(FName PackageName);

protected:
	// Allows disabling validation rules from config
	UPROPERTY(Config)
	bool bIsConfigDisabled = false;

	/** Which content this rule is checked against. Engine content rarely follows project rules, so it is excluded by default. */
	UPROPERTY(EditAnywhere, Config, Category = Validation)
	ENiagaraValidationScope Scope = ENiagaraValidationScope::ProjectContentOnly;
};

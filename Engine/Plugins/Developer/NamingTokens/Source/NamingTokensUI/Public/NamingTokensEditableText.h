// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/MultiLineEditableText.h"
#include "NamingTokensEngineSubsystem.h"

#include "NamingTokensEditableText.generated.h"

class SNamingTokensEditableTextBox;
struct FEditableTextBoxStyle;

/**
 * Editable text for displaying tokenized strings in either their unevaluated or resolved form.
 */
UCLASS(MinimalAPI, Config = NamingTokens, DefaultConfig, ClassGroup = UI, meta = (Category = "NamingTokens UI", DisplayName = "Naming Tokens Text Block", PrioritizeCategories = "Content"))
class UNamingTokensEditableText : public UMultiLineEditableText
{
	GENERATED_BODY()

public:
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnPreEvaluateNamingTokens);
	
	NAMINGTOKENSUI_API UNamingTokensEditableText();
	
	/** Retrieve the evaluated text. */
	UFUNCTION(BlueprintCallable, Category=NamingTokens)
	NAMINGTOKENSUI_API const FText& GetResolvedText() const;

	/** Retrieve the raw token text. */
	UFUNCTION(BlueprintCallable, Category=NamingTokens)
	NAMINGTOKENSUI_API const FText& GetTokenizedText() const;

	/** Sets the argument style to use for the widget. */
	UFUNCTION(BlueprintSetter)
	NAMINGTOKENSUI_API void SetWidgetArgumentStyle(const FTextBlockStyle& InWidgetStyle);

	/** Set the contexts to use during evaluation. */
	UFUNCTION(BlueprintSetter)
	NAMINGTOKENSUI_API void SetContexts(const TArray<UObject*>& InContexts);
	
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	
protected:
	//~ Begin UWidget Interface
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void SynchronizeProperties() override;
	// End of UWidget

	//~ Begin UVisual Interface
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	// End UVisual Interface
	
private:
#if WITH_EDITOR
	/** If we're allowed to display the resolved text. */
	bool CanDisplayResolvedTextInEditor() const;
#endif

	/** Callback when we are evaluating tokens. */
	void OnPreEvaluateNamingTokensCallback();

protected:
	/** Set naming token filter args to use during token evaluation. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=NamingTokens)
	FNamingTokenFilterArgs FilterArgs;

public:
	/** Called before naming token evaluation. */
	UPROPERTY(BlueprintAssignable, Category="NamingTokens|Event")
	FOnPreEvaluateNamingTokens OnPreEvaluateNamingTokens;
	
private:
	/** The editable text slate widget. */
	TSharedPtr<SNamingTokensEditableTextBox> MyNamingTokensEditableText;

	/** The editable text box style we use. */
	TSharedPtr<FEditableTextBoxStyle> EditableTextBoxStyle;

	/** Contexts to include during our evaluation. */
	UPROPERTY(BlueprintReadWrite, BlueprintSetter=SetContexts, Category=NamingTokens, meta=(AllowPrivateAccess))
	TArray<TObjectPtr<UObject>> Contexts;
	
	/** The font to apply to the non-resolved tokens. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, BlueprintReadWrite, BlueprintSetter=SetWidgetArgumentStyle, Category=Appearance, meta=(AllowPrivateAccess))
	FTextBlockStyle ArgumentStyle;
	
	/** If this text box is configured for multiline. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category=Appearance, meta=(AllowPrivateAccess))
	bool bIsMultiline = true;

#if WITH_EDITORONLY_DATA
	/** If the resolved text should display while designing in the UMG window. If false, only the tokenized text will be displayed in the UMG designer. */
	UPROPERTY(EditAnywhere, AdvancedDisplay, Category=Appearance)
	bool bDisplayResolvedTextInDesigner = true;
#endif
};

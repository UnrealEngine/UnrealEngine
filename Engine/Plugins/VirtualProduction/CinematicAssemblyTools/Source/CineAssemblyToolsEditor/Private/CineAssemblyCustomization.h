// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"

#include "CineAssemblyNamingTokens.h"
#include "LeadingZeroNumericTypeInterface.h"
#include "NamingTokensEngineSubsystem.h"
#include "Styling/SlateTypes.h"
#include "UObject/TemplateString.h"

class UCineAssembly;
struct FAssemblyMetadataDesc;

/**
 * Detail customization for UCineAssembly
 */
class FCineAssemblyCustomization : public IDetailCustomization
{
public:
	/** Makes a new instance of this detail layout class for a specific detail view requesting it */
	static TSharedRef<IDetailCustomization> MakeInstance();

	//~ Begin IDetailCustomization interface */
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization interface */

private:
	/** Utility functions to customize each of the categories */
	void CustomizeDefaultCategory(IDetailLayoutBuilder& DetailBuilder);
	void CustomizeMetadataCategory(IDetailLayoutBuilder& DetailBuilder);
	void CustomizeSubsequenceCategory(IDetailLayoutBuilder& DetailBuilder);

	/** Creates the appropriate widget for a metadata field based on its type */
	TSharedRef<SWidget> MakeMetadataWidget(IDetailLayoutBuilder& DetailBuilder, const FAssemblyMetadataDesc& MetadataDesc);

	/**
	* Given a FAssemblyMetadataDesc, makes a STemplateStringEditableTextBox for a string value that has bEvaluateTokens set to true,
	* and a SMultiLineEditableTextBox for a string value that has bEvaluateTokens set to false.
	*/
	TSharedRef<SWidget> MakeStringValueWidget(const FAssemblyMetadataDesc& MetadataDesc);

	/** Checks if the customized CineAssembly contains a SubAssembly name in its list of assets to create */
	ECheckBoxState IsSubAssemblyChecked(int32 Index) const;

	/** Adds/Removes a SubAssembly name from the custmoized CineAssembly's list of SubAssemblies */
	void SubAssemblyCheckStateChanged(ECheckBoxState CheckBoxState, int32 Index);

	/** Builds the drop-down menu list of productions */
	TSharedRef<SWidget> BuildProductionNameMenu();

	/** Determines whether the input asset should be filtered out of an object picker widget, based on whether it is of the input schema type */
	bool ShouldFilterAssetBySchema(const FAssetData& InAssetData, FSoftObjectPath Schema);

	/** Used to specify which member of an FTemplateString is desired */
	enum class ETemplateStringType
	{
		Template,
		Resolved
	};

	/** Returns the template text for a SubAssembly */
	FText GetSubAssemblyTemplateName(int32 Index) const;

	/** Updates either the template text or resolved text for a SubAssembly */
	void SetSubAssemblyTemplateName(int32 Index, const FText& InText, ETemplateStringType InTemplateStringType);

	/** Returns the template text for a token string metadata property */
	FText GetMetadataTokenStringValue(const FString& InMetadataKey) const;

	/** Updates either the template text or resolved text for a token string metadata property */
	void SetMetadataTokenStringValue(const FString& InMetadataKey, const FText& InValue, ETemplateStringType InTemplateStringType);

private:
	/** The assembly being customized */
	UCineAssembly* CustomizedCineAssembly;

	/** Array of template names from the customized CineAssembly's schema */
	TArray<FTemplateString> SubAssemblyNames;

	/** The last time the naming tokens were updated */
	FDateTime LastTokenUpdateTime;

	/** Type interface for a numeric entry box that supports leading zeroes */
	TSharedPtr<FLeadingZeroNumericTypeInterface> LeadingZeroTypeInterface;

	/** Context object allowing cine assembly tokens to evaluate */
	TStrongObjectPtr<UCineAssemblyNamingTokensContext> NamingTokenContext;

	/** Filter allowing cine assembly tokens to evaluate without the namespace prefix */
	FNamingTokenFilterArgs FilterArgs;

	/** True if the metadata properties are read-only, false if they are editable */
	bool bIsMetadataReadOnly = true;

	/** True if the assembly is being configured (transient), false if viewing an existing assembly */
	bool bIsBeingConfigured = false;
};

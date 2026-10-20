// Copyright Epic Games, Inc. All Rights Reserved.

#include "DisplayClusterMoviePipelineEditorRenderPassNodeCustomization.h"

#include "Graph/Nodes/DisplayClusterMovieGraphDeferredPassNode.h"

#include "Customizations/Graph/MovieGraphConnectedPinUtils.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailPropertyRow.h"
#include "MovieRenderPipelineCoreModule.h"
#include "NamingTokensEngineSubsystem.h"
#include "PropertyHandle.h"
#include "SNamingTokensEditableTextBox.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DisplayClusterMoviePipelineEditorRenderPassNodeCustomization"

namespace UE::DisplayClusterMoviePipelineEditor::RenderPassNode
{
	/** Returns the value of the bool property, or InDefaultValue if it cannot be read (e.g. multiple values). */
	static bool GetBoolValue(const TSharedRef<IPropertyHandle>& InPropertyHandle, const bool bInDefaultValue)
	{
		bool bValue = false;

		return InPropertyHandle->GetValue(bValue) == FPropertyAccess::Success ? bValue : bInDefaultValue;
	}

	/**
	 * Returns true if the override toggle is enabled on all objects edited through the property handle.
	 * The toggles are InlineEditConditionToggle properties, for which the property editor creates no property nodes,
	 * so they cannot be read through a property handle and are read from the objects instead.
	 *
	 * @param InPropertyHandle        Property of the edited objects.
	 * @param InOverridePropertyName  Name of the bOverride_ toggle.
	 */
	static bool IsOverrideEnabled(const TSharedRef<IPropertyHandle>& InPropertyHandle, const FName InOverridePropertyName)
	{
		TArray<UObject*> OuterObjects;
		InPropertyHandle->GetOuterObjects(OuterObjects);

		if (OuterObjects.IsEmpty())
		{
			return false;
		}

		for (const UObject* OuterObject : OuterObjects)
		{
			const FBoolProperty* OverrideProperty = OuterObject ? FindFProperty<FBoolProperty>(OuterObject->GetClass(), InOverridePropertyName) : nullptr;
			if (!OverrideProperty || !OverrideProperty->GetPropertyValue_InContainer(OuterObject))
			{
				return false;
			}
		}

		return true;
	}

	/**
	 * Returns the value of the bool property as MRG applies it: MRG ignores a property whose override toggle is disabled,
	 * so InDefaultValue is used in that case. Upstream nodes are not taken into account.
	 *
	 * @param InPropertyHandle        Bool property.
	 * @param InOverridePropertyName  Name of the bOverride_ toggle of the property.
	 * @param bInDefaultValue         Default value of the property.
	 */
	static bool GetEffectiveBoolValue(const TSharedRef<IPropertyHandle>& InPropertyHandle, const FName InOverridePropertyName, const bool bInDefaultValue)
	{
		return IsOverrideEnabled(InPropertyHandle, InOverridePropertyName) ? GetBoolValue(InPropertyHandle, bInDefaultValue) : bInDefaultValue;
	}

	/**
	 * Enables the property row only while its MRG input pin is not connected and the given condition is met.
	 * The MRG connected pin lock handles only the default rows of top-level categories, so it does not reach these rows.
	 *
	 * @param InPropertyRow       Property row to set up.
	 * @param InPropertyHandle    Property of the row.
	 * @param InEnabledCondition  (opt) Additional condition to enable the row.
	 */
	static void SetPropertyRowEnabled(IDetailPropertyRow& InPropertyRow, const TSharedRef<IPropertyHandle>& InPropertyHandle, TFunction<bool()> InEnabledCondition = nullptr)
	{
		const TAttribute<bool> PinEnabled = UE::MovieRenderPipelineEditor::MakeConnectedPinEnabledAttribute(InPropertyHandle);

		InPropertyRow.IsEnabled(TAttribute<bool>::CreateLambda([PinEnabled, InEnabledCondition]()
		{
			return PinEnabled.Get(true) && (!InEnabledCondition || InEnabledCondition());
		}));
	}

	/**
	 * Replaces the value widget of the string property row with the naming tokens text box used by MRG
	 * for properties with the 'MrgTokenAutocomplete' metadata (only applied by MRG to the default rows of top-level categories).
	 *
	 * @param InPropertyRow     Property row to set up.
	 * @param InPropertyHandle  String property of the row.
	 */
	static void AddNamingTokensWidget(IDetailPropertyRow& InPropertyRow, const TSharedRef<IPropertyHandle>& InPropertyHandle)
	{
		// The MRG namespace in Naming Tokens is private, so it must be included explicitly for the MRG tokens to show up.
		FNamingTokenFilterArgs NamingTokenFilterArgs;
		NamingTokenFilterArgs.AdditionalNamespacesToInclude.Add(UMovieRenderPipelineNamingTokens::TokenNamespace);

		// Registered by the MRG editor module.
		const ISlateStyle* MovieRenderPipelineStyle = FSlateStyleRegistry::FindSlateStyle(TEXT("MovieRenderPipelineStyle"));

		InPropertyRow.CustomWidget()
			.PropertyHandleList({ InPropertyHandle })
			.NameContent()
			[
				InPropertyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(200.f)
			[
				SNew(SNamingTokensEditableTextBox)
				.Text_Lambda([WeakPropertyHandle = InPropertyHandle.ToWeakPtr()]()
				{
					FString Value;
					if (const TSharedPtr<IPropertyHandle> PropertyHandle = WeakPropertyHandle.Pin())
					{
						PropertyHandle->GetValue(Value);
					}

					return FText::FromString(Value);
				})
				.OnTextCommitted_Lambda([WeakPropertyHandle = InPropertyHandle.ToWeakPtr()](const FText& InNewText, ETextCommit::Type InCommitType)
				{
					if (const TSharedPtr<IPropertyHandle> PropertyHandle = WeakPropertyHandle.Pin())
					{
						PropertyHandle->SetValueFromFormattedString(InNewText.ToString());
					}
				})
				.Contexts({})
				.FilterArgs(NamingTokenFilterArgs)
				.NamespaceSuggestionPriority({ UMovieRenderPipelineNamingTokens::TokenNamespace })
				.IsReadOnly(false)
				.CanDisplayResolvedText(false)
				.AllowMultiLine(false)
				.EnableSuggestionDropdown(true)
				.TextBoxPadding(FMargin(4.f))
				.Style(MovieRenderPipelineStyle ? &MovieRenderPipelineStyle->GetWidgetStyle<FEditableTextBoxStyle>("MovieRenderPipeline.AutocompleteTextStyle") : nullptr)
				.ArgumentStyle(MovieRenderPipelineStyle ? &MovieRenderPipelineStyle->GetWidgetStyle<FTextBlockStyle>("MovieRenderPipeline.AutocompleteArgumentTextStyle") : nullptr)
			];
	}
}

void FDisplayClusterMoviePipelineEditorRenderPassNodeCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	using namespace UE::DisplayClusterMoviePipelineEditor::RenderPassNode;

	// Both nDisplay render pass nodes declare these properties with the same names.
	const TSharedRef<IPropertyHandle> ApplyWarpBlendHandle = DetailBuilder.GetProperty(
		GET_MEMBER_NAME_CHECKED(UDisplayClusterMovieGraphDeferredRenderPassNode, bApplyWarpBlend));
	const TSharedRef<IPropertyHandle> IncludeICVFXCamerasHandle = DetailBuilder.GetProperty(
		GET_MEMBER_NAME_CHECKED(UDisplayClusterMovieGraphDeferredRenderPassNode, bIncludeICVFXCameras));
	const TSharedRef<IPropertyHandle> IncludeLightCardsAndChromakeyHandle = DetailBuilder.GetProperty(
		GET_MEMBER_NAME_CHECKED(UDisplayClusterMovieGraphDeferredRenderPassNode, bIncludeLightCardsAndChromakey));

	// Not a property handle: see IsOverrideEnabled().
	const FName OverrideApplyWarpBlendName = GET_MEMBER_NAME_CHECKED(UDisplayClusterMovieGraphDeferredRenderPassNode, bOverride_bApplyWarpBlend);

	// Properties are not available (e.g. a mixed selection of different node types): keep the default layout.
	if (!ApplyWarpBlendHandle->IsValidHandle()
		|| !IncludeICVFXCamerasHandle->IsValidHandle()
		|| !IncludeLightCardsAndChromakeyHandle->IsValidHandle())
	{
		return;
	}

	// The properties are declared in this sub-category; the property editor places it inside the 'nDisplay' category
	// at the position of its properties. All rows below are custom rows, so they are shown in the order they are added.
	IDetailCategoryBuilder& WarpBlendCategory = DetailBuilder.EditCategory(TEXT("nDisplay|Warp Blend and ICVFX Content"));

	// 1. Apply Warp Blend, with a description of how the ICVFX content is output.
	SetPropertyRowEnabled(WarpBlendCategory.AddProperty(ApplyWarpBlendHandle), ApplyWarpBlendHandle);

	WarpBlendCategory.AddCustomRow(LOCTEXT("WarpBlendDescriptionFilter", "Warp Blend ICVFX Render Layer"))
		.WholeRowContent()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Margin(FMargin(24.f, 2.f, 0.f, 2.f))
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.AutoWrapText(true)
			.Text_Lambda([ApplyWarpBlendHandle, OverrideApplyWarpBlendName]()
			{
				return GetEffectiveBoolValue(ApplyWarpBlendHandle, OverrideApplyWarpBlendName, true)
					? LOCTEXT("WarpBlendEnabledDescription", "ICVFX Content composites onto Final Image with Warp Blend")
					: LOCTEXT("WarpBlendDisabledDescription", "ICVFX Content outputs as a separate Render Layer without Warp Blend");
			})
		];

	// 2. Include ICVFX Cameras
	SetPropertyRowEnabled(WarpBlendCategory.AddProperty(IncludeICVFXCamerasHandle), IncludeICVFXCamerasHandle);

	// 3. Include Light Cards and Chromakey: not tied to Include ICVFX Cameras, since light cards render without ICVFX cameras
	// (chromakey still requires them, which the runtime enforces).
	SetPropertyRowEnabled(WarpBlendCategory.AddProperty(IncludeLightCardsAndChromakeyHandle), IncludeLightCardsAndChromakeyHandle);
}

#undef LOCTEXT_NAMESPACE

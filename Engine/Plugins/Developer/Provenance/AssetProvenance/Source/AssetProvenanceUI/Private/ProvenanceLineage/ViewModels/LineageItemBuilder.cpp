// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ViewModels/LineageItemBuilder.h"

#include "Internationalization/Internationalization.h"
#include "Misc/AssertionMacros.h"
#include "Provenance/Data/Generic/AI/AIUsageDisclosure.h"
#include "Provenance/Data/Generic/AI/EHumanOversightLevel.h"
#include "Provenance/Data/Generic/EAllActionsIncluded.h"
#include "Provenance/Data/Generic/EProvenanceActionType.h"
#include "Provenance/Interface/Read/IGenericManifestReader.h"
#include "Provenance/Interface/Read/IProvenanceReader.h"
#include "Provenance/Interface/Read/IUnrealManifestReader.h"
#include "ProvenanceLineage/ViewModels/SourceTypeTexts.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI::LineageItemBuilderDetail
{
/** Newest first. Stops after NumManifests visits, so a malformed cycle cannot loop forever. */
static TArray<int32> GatherChain(const AssetProvenance::IProvenanceReader& InReader, int32 InRootManifestIndex)
{
	const int32 NumManifests = InReader.NumManifests();

	TArray<int32> Chain;
	int32 ManifestIndex = InRootManifestIndex >= 0 && InRootManifestIndex < NumManifests ? InRootManifestIndex : INDEX_NONE;
	while (ManifestIndex != INDEX_NONE && Chain.Num() < NumManifests)
	{
		Chain.Add(ManifestIndex);
		ManifestIndex = InReader.GetParentManifestIndex(ManifestIndex);
	}

	return Chain;
}

/** Returns the parent of InRootManifestIndex when it is an empty working manifest. @see IProvenanceReader::IsEmptyWorkingManifest */
static int32 SkipEmptyWorkingManifest(const AssetProvenance::IProvenanceReader& InReader, int32 InRootManifestIndex)
{
	return InReader.IsEmptyWorkingManifest(InRootManifestIndex) ? InReader.GetParentManifestIndex(InRootManifestIndex) : InRootManifestIndex;
}

static FText MakeManifestName(int32 InPosition, int32 InCount)
{
	const FText Number = FText::AsNumber(InCount - InPosition);
	if (InPosition == 0)
	{
		return FText::Format(LOCTEXT("LatestManifest", "Manifest {0} (latest)"), Number);
	}

	if (InPosition == InCount - 1)
	{
		return FText::Format(LOCTEXT("BaseManifest", "Manifest {0} (base)"), Number);
	}

	return FText::Format(LOCTEXT("Manifest", "Manifest {0}"), Number);
}

static FText MakeQuotedSingleLine(const FString& InText)
{
	FString SingleLine = InText.Replace(TEXT("\r\n"), TEXT(" "));
	SingleLine.ReplaceCharInline(TEXT('\n'), TEXT(' '));
	SingleLine.ReplaceCharInline(TEXT('\r'), TEXT(' '));
	return FText::Format(LOCTEXT("QuotedText", "\"{0}\""), FText::FromString(MoveTemp(SingleLine)));
}

static FText MakeActionTooltip(AssetProvenance::EProvenanceActionType InActionType)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EProvenanceActionType::Count) == 9, "Explain the new action type.");
	switch (InActionType)
	{
	case EProvenanceActionType::Created:
		return LOCTEXT("CreatedTooltip", "The content was created, not derived from anything else.");
	case EProvenanceActionType::Opened:
		return LOCTEXT("OpenedTooltip", "An existing asset was opened as the basis of this work.");
	case EProvenanceActionType::Placed:
		return LOCTEXT("PlacedTooltip", "Another item was placed into the content.");
	case EProvenanceActionType::Edited:
		return LOCTEXT("EditedTooltip", "The content was edited.");
	case EProvenanceActionType::Converted:
		return LOCTEXT("ConvertedTooltip", "The content was carried into a different file format.");
	case EProvenanceActionType::Transcoded:
		return LOCTEXT("TranscodedTooltip", "The content was encoded again without changing what it shows.");
	case EProvenanceActionType::AssetPathChanged:
	case EProvenanceActionType::EngineVersionChanged:
		return FText::GetEmpty();
	case EProvenanceActionType::Unknown:
		return LOCTEXT("UnknownTooltip", "An action this version of Unreal does not recognize. Another tool may have recorded it.");
	default:
		checkNoEntry();
		return FText::GetEmpty();
	}
}

/** Empty when the level is unstated. */
static FText MakeOversightText(AssetProvenance::EHumanOversightLevel InLevel)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EHumanOversightLevel::Count) == 4, "Name the new human oversight level.");
	switch (InLevel)
	{
	case EHumanOversightLevel::Unstated:
		return FText::GetEmpty();
	case EHumanOversightLevel::FullyAutonomous:
		return LOCTEXT("FullyAutonomous", "Fully autonomous: nobody reviewed the output.");
	case EHumanOversightLevel::PromptGuided:
		return LOCTEXT("PromptGuided", "Prompt guided: a person prompted or configured the model, but did not approve the output.");
	case EHumanOversightLevel::HumanValidated:
		return LOCTEXT("HumanValidated", "Human validated: a person reviewed the output and chose to keep it.");
	default:
		checkNoEntry();
		return FText::GetEmpty();
	}
}

static FText MakeModelName(const TOptional<AssetProvenance::FAIUsageDisclosure>& InDisclosure)
{
	const bool bNamed = InDisclosure.IsSet() && !InDisclosure->Model.ModelName.IsEmpty();
	return bNamed ? FText::FromString(InDisclosure->Model.ModelName) : LOCTEXT("UndisclosedModel", "Undisclosed model");
}

static FText MakeModelTooltip(const TOptional<AssetProvenance::FAIUsageDisclosure>& InDisclosure)
{
	if (!InDisclosure.IsSet())
	{
		return LOCTEXT("NoDisclosureTooltip", "The manifest does not say which AI model performed this action.");
	}

	const FString& ModelName = InDisclosure->Model.ModelName;
	const FText Summary = ModelName.IsEmpty()
		? LOCTEXT("UnnamedModelTooltip", "The AI model used was not named.")
		: FText::Format(LOCTEXT("ModelTooltip", "The AI model used was {0}."), FText::FromString(ModelName));

	TArray<FText> Lines = { Summary };

	const FString& ModelIdentifier = InDisclosure->Model.ModelIdentifier;
	if (!ModelIdentifier.IsEmpty())
	{
		Lines.Add(FText::Format(LOCTEXT("ModelIdentifier", "Identifier: {0}"), FText::FromString(ModelIdentifier)));
	}

	const FText Oversight = MakeOversightText(InDisclosure->Oversight);
	if (!Oversight.IsEmpty())
	{
		Lines.Add(FText::Format(LOCTEXT("ModelOversight", "Human oversight: {0}"), Oversight));
	}

	return FText::Join(FText::FromString(TEXT("\n")), Lines);
}

/** A manifest not written by Unreal discloses models per manifest, so only a single disclosure can name the action's model. */
static TOptional<AssetProvenance::FAIUsageDisclosure> FindSingleDisclosure(const AssetProvenance::IGenericManifestReader& InGeneric)
{
	const TArray<AssetProvenance::FAIUsageDisclosure> Disclosures = InGeneric.GetAIUsageDisclosures();
	if (Disclosures.Num() != 1)
	{
		return {};
	}

	return Disclosures[0];
}

static FText MakePromptText(
	const TOptional<AssetProvenance::FPrompt>& InPrompt, const TOptional<AssetProvenance::Sensitivity::FSensitiveURL>& InSensitivePromptUrl
	)
{
	if (InPrompt.IsSet())
	{
		return MakeQuotedSingleLine(InPrompt->Text);
	}

	return InSensitivePromptUrl.IsSet() ? LOCTEXT("PromptWithheld", "Prompt withheld") : LOCTEXT("NoPrompt", "No prompt attached");
}

static FText MakePromptTooltip(
	const TOptional<AssetProvenance::FPrompt>& InPrompt, const TOptional<AssetProvenance::Sensitivity::FSensitiveURL>& InSensitivePromptUrl
	)
{
	if (InPrompt.IsSet())
	{
		return FText::Format(LOCTEXT("PromptTooltip", "Used prompt: \"{0}\""), FText::FromString(InPrompt->Text));
	}

	return InSensitivePromptUrl.IsSet()
		? LOCTEXT("PromptWithheldTooltip", "The prompt was withheld. It is stored as sensitive data instead of in the manifest.")
		: LOCTEXT("NoPromptTooltip", "No prompt was attached to this action.");
}

static FLineageActionItem MakeItem(FText InActionName, TOptional<FSourceTypeTexts> InSourceType = {})
{
	FLineageActionItem Item;
	Item.ActionName = MoveTemp(InActionName);
	if (InSourceType.IsSet())
	{
		Item.SourceType = MoveTemp(InSourceType->Name);
		Item.SourceTypeTooltip = MoveTemp(InSourceType->Tooltip);
	}

	return Item;
}

static FLineageActionItem MakeDescribedItem(FText InActionName, const FString& InDescription, TOptional<FSourceTypeTexts> InSourceType = {})
{
	FLineageActionItem Item = MakeItem(MoveTemp(InActionName), MoveTemp(InSourceType));
	if (!InDescription.IsEmpty())
	{
		Item.Detail = MakeQuotedSingleLine(InDescription);
		Item.DetailTooltip = FText::Format(LOCTEXT("DescriptionTooltip", "Description of the action: \"{0}\""), FText::FromString(InDescription));
		Item.DetailKind = ELineageDetailKind::Description;
		Item.DetailFullText = InDescription;
	}

	return Item;
}

static FLineageActionItem MakeAIItem(
	FText InActionName,
	TOptional<FSourceTypeTexts> InSourceType,
	const TOptional<AssetProvenance::FAIUsageDisclosure>& InDisclosure,
	const TOptional<AssetProvenance::FPrompt>& InPrompt = {},
	const TOptional<AssetProvenance::Sensitivity::FSensitiveURL>& InSensitivePromptUrl = {}
	)
{
	FLineageActionItem Item = MakeItem(MoveTemp(InActionName), MoveTemp(InSourceType));
	Item.ModelName = MakeModelName(InDisclosure);
	Item.ModelTooltip = MakeModelTooltip(InDisclosure);
	Item.Detail = MakePromptText(InPrompt, InSensitivePromptUrl);
	Item.DetailTooltip = MakePromptTooltip(InPrompt, InSensitivePromptUrl);
	Item.DetailKind = ELineageDetailKind::Prompt;
	if (InPrompt.IsSet())
	{
		Item.DetailFullText = InPrompt->Text;
	}

	return Item;
}

template<typename SourceEnumType>
static TOptional<FSourceTypeTexts> MakeSourceTypeTextsIfSet(const TOptional<SourceEnumType>& InSourceType)
{
	if (!InSourceType.IsSet())
	{
		return {};
	}

	return MakeSourceTypeTexts(*InSourceType);
}

static FLineageActionItem MakeCreatedItem(
	const AssetProvenance::IUnrealManifestReader* InUnreal,
	const AssetProvenance::IGenericManifestReader& InGeneric,
	int32 InActionIndex,
	const FString& InDescription
	)
{
	using namespace AssetProvenance;

	const FText ActionName = LOCTEXT("Created", "Created");
	const TOptional<FCreationByAIActionData> ByAI = InUnreal ? InUnreal->GetCreationByAI(InActionIndex) : TOptional<FCreationByAIActionData>();
	if (ByAI.IsSet())
	{
		return MakeAIItem(ActionName, MakeAICreationSourceTypeTexts(), ByAI->Disclosure, ByAI->Prompt, ByAI->SensitivePromptUrl);
	}

	const TOptional<FCreationByHumanActionData> ByHuman = InUnreal
		? InUnreal->GetCreationByHuman(InActionIndex)
		: TOptional<FCreationByHumanActionData>();
	const TOptional<ECreationSourceType> SourceType = ByHuman.IsSet() ? ByHuman->SourceType : InGeneric.GetCreationType(InActionIndex);
	if (SourceType.IsSet())
	{
		return MakeDescribedItem(ActionName, InDescription, MakeSourceTypeTexts(*SourceType));
	}

	// A generative creation has no creation type, so being by AI is what identifies it.
	if (InGeneric.IsActionByAI(InActionIndex))
	{
		return MakeAIItem(ActionName, MakeAICreationSourceTypeTexts(), FindSingleDisclosure(InGeneric));
	}

	return MakeDescribedItem(ActionName, InDescription);
}

static FLineageActionItem MakeEditedItem(
	const AssetProvenance::IUnrealManifestReader* InUnreal,
	const AssetProvenance::IGenericManifestReader& InGeneric,
	int32 InActionIndex,
	const FString& InDescription
	)
{
	using namespace AssetProvenance;

	const FText ActionName = LOCTEXT("Edited", "Edited");
	const TOptional<FEditByAIActionData> ByAI = InUnreal ? InUnreal->GetEditByAI(InActionIndex) : TOptional<FEditByAIActionData>();
	if (ByAI.IsSet())
	{
		return MakeAIItem(ActionName, MakeSourceTypeTexts(ByAI->EditType), ByAI->Disclosure, ByAI->Prompt, ByAI->SensitivePromptUrl);
	}

	const TOptional<FEditByHumanActionData> ByHuman = InUnreal ? InUnreal->GetEditByHuman(InActionIndex) : TOptional<FEditByHumanActionData>();
	if (ByHuman.IsSet())
	{
		return MakeDescribedItem(ActionName, InDescription, MakeSourceTypeTexts(ByHuman->EditType));
	}

	if (InGeneric.IsActionByAI(InActionIndex))
	{
		const TOptional<FSourceTypeTexts> SourceType = MakeSourceTypeTextsIfSet(InGeneric.GetGenerativeEditType(InActionIndex));
		return MakeAIItem(ActionName, SourceType, FindSingleDisclosure(InGeneric));
	}

	const TOptional<FSourceTypeTexts> SourceType = MakeSourceTypeTextsIfSet(InGeneric.GetHumanEditType(InActionIndex));
	return MakeDescribedItem(ActionName, InDescription, SourceType);
}

/** Unset for the action types the lineage hides. */
static TOptional<FLineageActionItem> TryMakeActionItemOfType(
	AssetProvenance::EProvenanceActionType InActionType,
	const AssetProvenance::IUnrealManifestReader* InUnreal,
	const AssetProvenance::IGenericManifestReader& InGeneric,
	int32 InActionIndex,
	const FString& InDescription
	)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EProvenanceActionType::Count) == 9, "Decide how the lineage displays the new action type.");
	switch (InActionType)
	{
	case EProvenanceActionType::Created:
		return MakeCreatedItem(InUnreal, InGeneric, InActionIndex, InDescription);
	case EProvenanceActionType::Opened:
		return MakeDescribedItem(LOCTEXT("Opened", "Opened"), InDescription);
	case EProvenanceActionType::Placed:
		return MakeDescribedItem(LOCTEXT("Placed", "Placed"), InDescription);
	case EProvenanceActionType::Edited:
		return MakeEditedItem(InUnreal, InGeneric, InActionIndex, InDescription);
	case EProvenanceActionType::Converted:
		return MakeDescribedItem(LOCTEXT("Converted", "Converted"), InDescription);
	case EProvenanceActionType::Transcoded:
		return MakeDescribedItem(LOCTEXT("Transcoded", "Transcoded"), InDescription);
	case EProvenanceActionType::AssetPathChanged:
	case EProvenanceActionType::EngineVersionChanged:
		return {};
	case EProvenanceActionType::Unknown:
		return MakeDescribedItem(LOCTEXT("Unknown", "Unknown"), InDescription);
	default:
		checkNoEntry();
		return {};
	}
}

/** Unset for the action types the lineage hides. */
static TOptional<FLineageActionItem> TryMakeActionItem(
	const AssetProvenance::IUnrealManifestReader* InUnreal,
	const AssetProvenance::IGenericManifestReader& InGeneric,
	int32 InActionIndex,
	const FString& InDescription
	)
{
	using namespace AssetProvenance;

	// The Unreal reader first: the generic one reads Unreal's own action types as Unknown.
	const EProvenanceActionType ActionType = InUnreal ? InUnreal->GetActionType(InActionIndex) : InGeneric.GetActionType(InActionIndex);
	TOptional<FLineageActionItem> Item = TryMakeActionItemOfType(ActionType, InUnreal, InGeneric, InActionIndex, InDescription);
	if (Item.IsSet())
	{
		Item->ActionTooltip = MakeActionTooltip(ActionType);
	}

	return Item;
}

static FText MakeRelationshipText(AssetProvenance::EIngredientRelationship InRelationship)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EIngredientRelationship::Count) == 4, "Name the new ingredient relationship.");
	switch (InRelationship)
	{
	case EIngredientRelationship::ParentOf:
		return LOCTEXT("ParentOf", "Earlier version");
	case EIngredientRelationship::ComponentOf:
		return LOCTEXT("ComponentOf", "Placed into the content");
	case EIngredientRelationship::InputTo:
		return LOCTEXT("InputTo", "Input to the process");
	case EIngredientRelationship::Other:
		return LOCTEXT("OtherRelationship", "Related");
	default:
		checkNoEntry();
		return FText::GetEmpty();
	}
}

static FText MakeRelationshipTooltip(AssetProvenance::EIngredientRelationship InRelationship)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EIngredientRelationship::Count) == 4, "Explain the new ingredient relationship.");
	switch (InRelationship)
	{
	case EIngredientRelationship::ParentOf:
		return LOCTEXT("ParentOfTooltip", "The content is this ingredient, carried forward.");
	case EIngredientRelationship::ComponentOf:
		return LOCTEXT("ComponentOfTooltip", "The ingredient is part of the content.");
	case EIngredientRelationship::InputTo:
		return LOCTEXT("InputToTooltip", "The ingredient went into producing the content without ending up in it, such as a reference image given to a model.");
	case EIngredientRelationship::Other:
		return LOCTEXT("OtherRelationshipTooltip", "The manifest states a relationship this version of Unreal does not recognize.");
	default:
		checkNoEntry();
		return FText::GetEmpty();
	}
}

/** Empty when the manifest at InManifestIndex names no title or there is no such manifest. */
static FString ReadManifestTitle(const AssetProvenance::IProvenanceReader& InReader, int32 InManifestIndex)
{
	using namespace AssetProvenance;

	const IUnrealManifestReader* const Unreal = InReader.GetUnrealManifestReader(InManifestIndex);
	const IGenericManifestReader* const Generic = InReader.GetGenericManifestReader(InManifestIndex);
	const TOptional<FString> Title = Unreal ? Unreal->GetTitle() : Generic ? Generic->GetTitle() : TOptional<FString>();
	return Title.IsSet() ? *Title : FString();
}

/**
 * @param InGenericIngredientIndex Where IGenericManifestReader::GetIngredients reports the ingredient.
 * @param InLabel What the manifest calls the ingredient. May be empty.
 */
static FLineageIngredientItem MakeIngredientItem(
	const AssetProvenance::IProvenanceReader& InReader,
	int32 InManifestIndex,
	int32 InActionIndex,
	int32 InGenericIngredientIndex,
	const FString& InLabel,
	const FString& InDescription,
	AssetProvenance::EIngredientRelationship InRelationship
	)
{
	FLineageIngredientItem Item;
	Item.ManifestIndex = InReader.GetIngredientManifestIndex(InManifestIndex, InActionIndex, InGenericIngredientIndex);
	Item.Relationship = MakeRelationshipText(InRelationship);
	Item.RelationshipTooltip = MakeRelationshipTooltip(InRelationship);
	if (!InDescription.IsEmpty())
	{
		Item.Description = MakeQuotedSingleLine(InDescription);
		Item.DescriptionFullText = InDescription;
	}

	const FString ManifestTitle = Item.ManifestIndex != INDEX_NONE ? ReadManifestTitle(InReader, Item.ManifestIndex) : FString();
	Item.Title = !InLabel.IsEmpty() ? FText::FromString(InLabel)
		: !ManifestTitle.IsEmpty() ? FText::FromString(ManifestTitle)
		: LOCTEXT("UntitledIngredient", "Untitled ingredient");
	return Item;
}

/** Everything the action names but the version it continues and its prompt, which the action shows as its detail. */
static TArray<FLineageIngredientItem> BuildIngredients(
	const AssetProvenance::IProvenanceReader& InReader,
	int32 InManifestIndex,
	const AssetProvenance::IGenericManifestReader& InGeneric,
	int32 InActionIndex
	)
{
	using namespace AssetProvenance;

	TArray<FLineageIngredientItem> Items;
	const TArray<FGenericIngredientData> Ingredients = InGeneric.GetIngredients(InActionIndex);
	for (int32 Index = 0; Index < Ingredients.Num(); ++Index)
	{
		const FGenericIngredientData& Ingredient = Ingredients[Index];
		if (Ingredient.Relationship == EIngredientRelationship::ParentOf || Ingredient.bIsPrompt)
		{
			continue;
		}

		Items.Add(MakeIngredientItem(InReader, InManifestIndex, InActionIndex, Index, Ingredient.Label, Ingredient.Description, Ingredient.Relationship));
	}

	return Items;
}

static AssetProvenance::FBaseActionData ReadActionData(
	const AssetProvenance::IUnrealManifestReader* InUnreal, const AssetProvenance::IGenericManifestReader& InGeneric, int32 InActionIndex
	)
{
	if (InUnreal)
	{
		return InUnreal->GetActionData(InActionIndex);
	}

	return InGeneric.GetActionData(InActionIndex);
}

/** Empty when the manifest does not say. */
static FText MakeAllActionsIncludedText(AssetProvenance::EAllActionsIncluded InAllIncluded)
{
	using namespace AssetProvenance;

	static_assert(static_cast<int32>(EAllActionsIncluded::Count) == 3, "Name the new all actions included statement.");
	switch (InAllIncluded)
	{
	case EAllActionsIncluded::Unstated:
		return FText::GetEmpty();
	case EAllActionsIncluded::Yes:
		return LOCTEXT("AllActionsIncludedYes", "stated complete");
	case EAllActionsIncluded::No:
		return LOCTEXT("AllActionsIncludedNo", "stated incomplete");
	default:
		checkNoEntry();
		return FText::GetEmpty();
	}
}

/** Empty when the manifest does not say. Ends with the C2PA allActionsIncluded value the statement corresponds to. */
static FText MakeAllActionsIncludedTooltip(AssetProvenance::EAllActionsIncluded InAllIncluded)
{
	using namespace AssetProvenance;

	FText Statement;
	const TCHAR* C2paValue = nullptr;
	static_assert(static_cast<int32>(EAllActionsIncluded::Count) == 3, "Explain the new all actions included statement.");
	switch (InAllIncluded)
	{
	case EAllActionsIncluded::Unstated:
		return FText::GetEmpty();
	case EAllActionsIncluded::Yes:
		Statement = LOCTEXT(
			"AllActionsIncludedYesTooltip",
			"The manifest states that these are all the actions performed on the asset since the version it continues. "
			"This is a claim by the signer; Unreal does not verify it."
			);
		C2paValue = TEXT("true");
		break;
	case EAllActionsIncluded::No:
		Statement = LOCTEXT(
			"AllActionsIncludedNoTooltip",
			"The manifest states that actions may have been performed on the asset that it does not list."
			);
		C2paValue = TEXT("false");
		break;
	default:
		checkNoEntry();
		return FText::GetEmpty();
	}

	const FText C2paReference = FText::Format(
		LOCTEXT("AllActionsIncludedC2paTooltip", "C2PA equivalent: {0} = {1}"),
		FText::AsCultureInvariant(TEXT("allActionsIncluded")),
		FText::AsCultureInvariant(C2paValue)
		);
	return FText::Join(FText::FromString(TEXT("\n")), Statement, C2paReference);
}

static FLineageManifestItem BuildManifest(const AssetProvenance::IProvenanceReader& InReader, int32 InManifestIndex, int32 InPosition, int32 InCount)
{
	using namespace AssetProvenance;

	FLineageManifestItem Manifest;
	Manifest.Name = MakeManifestName(InPosition, InCount);
	// Every manifest but the active one was signed by whoever produced it.
	Manifest.bIsUnsigned = InManifestIndex == InReader.GetActiveManifestIndex();

	const IGenericManifestReader* Generic = InReader.GetGenericManifestReader(InManifestIndex);
	if (!Generic)
	{
		return Manifest;
	}

	const IUnrealManifestReader* Unreal = InReader.GetUnrealManifestReader(InManifestIndex);
	const TOptional<FString> Title = Unreal ? Unreal->GetTitle() : Generic->GetTitle();
	if (Title.IsSet() && !Title->IsEmpty())
	{
		Manifest.Title = FText::FromString(*Title);
	}

	const EAllActionsIncluded AllIncluded = Unreal ? Unreal->GetAllActionsIncluded() : Generic->GetAllActionsIncluded();
	Manifest.AllActionsIncluded = MakeAllActionsIncludedText(AllIncluded);
	Manifest.AllActionsIncludedTooltip = MakeAllActionsIncludedTooltip(AllIncluded);

	const int32 NumActions = Unreal ? Unreal->NumActions() : Generic->NumActions();
	for (int32 ActionIndex = NumActions - 1; ActionIndex >= 0; --ActionIndex)
	{
		// Hidden actions still count toward the manifest's time.
		const FBaseActionData Data = ReadActionData(Unreal, *Generic, ActionIndex);
		if (Data.TimeUtc.IsSet() && (!Manifest.TimeUtc.IsSet() || *Data.TimeUtc > *Manifest.TimeUtc))
		{
			Manifest.TimeUtc = Data.TimeUtc;
		}

		TOptional<FLineageActionItem> Item = TryMakeActionItem(Unreal, *Generic, ActionIndex, Data.Description);
		if (Item.IsSet())
		{
			Item->TimeUtc = Data.TimeUtc;
			Item->Ingredients = BuildIngredients(InReader, InManifestIndex, *Generic, ActionIndex);
			Manifest.Actions.Add(MoveTemp(*Item));
		}
	}

	// Numbered once the hidden actions are gone, so the numbers have no gaps.
	for (int32 Index = 0; Index < Manifest.Actions.Num(); ++Index)
	{
		FLineageActionItem& Action = Manifest.Actions[Index];
		Action.Number = Manifest.Actions.Num() - Index;
		Action.NumberTooltip = FText::Format(
			LOCTEXT("NumberTooltip", "The {0}{0}|ordinal(one=st,two=nd,few=rd,other=th) action of this manifest."), Action.Number
			);
	}

	return Manifest;
}
}

namespace UE::AssetProvenanceUI
{
TArray<FLineageManifestItem> BuildLineageManifests(const AssetProvenance::IProvenanceReader& InReader, int32 InRootManifestIndex)
{
	using namespace LineageItemBuilderDetail;

	const int32 NewestManifestIndex = SkipEmptyWorkingManifest(InReader, InRootManifestIndex);
	const TArray<int32> Chain = GatherChain(InReader, NewestManifestIndex);

	TArray<FLineageManifestItem> Manifests;
	Manifests.Reserve(Chain.Num());
	for (int32 Position = 0; Position < Chain.Num(); ++Position)
	{
		Manifests.Add(BuildManifest(InReader, Chain[Position], Position, Chain.Num()));
	}

	return Manifests;
}

FText MakeManifestCrumbTitle(const AssetProvenance::IProvenanceReader* InReader, int32 InManifestIndex)
{
	const FString Title = InReader ? LineageItemBuilderDetail::ReadManifestTitle(*InReader, InManifestIndex) : FString();
	return Title.IsEmpty() ? LOCTEXT("ThisAsset", "This asset") : FText::FromString(Title);
}
}

#undef LOCTEXT_NAMESPACE

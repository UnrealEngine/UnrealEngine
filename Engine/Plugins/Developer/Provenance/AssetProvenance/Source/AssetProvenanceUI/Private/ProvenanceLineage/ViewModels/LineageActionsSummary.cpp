// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ViewModels/LineageActionsSummary.h"

#include "Containers/Array.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"

namespace UE::AssetProvenanceUI::LineageActionsSummaryDetail
{
/** Returns InText with every line break replaced by a space. */
static FString MakeSingleLine(const FText& InText)
{
	FString SingleLine = InText.ToString().Replace(TEXT("\r\n"), TEXT(" "));
	SingleLine.ReplaceCharInline(TEXT('\n'), TEXT(' '));
	SingleLine.ReplaceCharInline(TEXT('\r'), TEXT(' '));
	return SingleLine;
}

static FString MakeActionSummary(const FLineageActionItem& InAction)
{
	TArray<FString> Parts;
	if (!InAction.DetailFullText.IsEmpty())
	{
		Parts.Add(InAction.Detail.ToString());
	}

	if (!InAction.Ingredients.IsEmpty())
	{
		TArray<FString> Titles;
		Titles.Reserve(InAction.Ingredients.Num());
		for (const FLineageIngredientItem& Ingredient : InAction.Ingredients)
		{
			Titles.Add(MakeSingleLine(Ingredient.Title));
		}

		Parts.Add(TEXT("ingredients: ") + FString::Join(Titles, TEXT(", ")));
	}

	const FString ActionName = InAction.ActionName.ToString();
	return Parts.IsEmpty() ? ActionName : FString::Printf(TEXT("%s (%s)"), *ActionName, *FString::Join(Parts, TEXT("; ")));
}
}

namespace UE::AssetProvenanceUI
{
FString MakeManifestActionsSummary(const FLineageManifestItem& InManifest)
{
	using namespace LineageActionsSummaryDetail;

	if (InManifest.Actions.IsEmpty())
	{
		return TEXT("(no actions)");
	}

	TArray<FString> Summaries;
	Summaries.Reserve(InManifest.Actions.Num());
	for (int32 Index = InManifest.Actions.Num() - 1; Index >= 0; --Index)
	{
		Summaries.Add(MakeActionSummary(InManifest.Actions[Index]));
	}

	return FString::Join(Summaries, TEXT(", "));
}

FString MakeLineageActionsSummary(TConstArrayView<FLineageManifestItem> InManifests)
{
	using namespace LineageActionsSummaryDetail;

	TArray<FString> Lines;
	Lines.Reserve(InManifests.Num());
	for (int32 Index = InManifests.Num() - 1; Index >= 0; --Index)
	{
		const FLineageManifestItem& Manifest = InManifests[Index];
		const FString Name = Manifest.Title.IsSet()
			? FString::Printf(TEXT("%s \u00B7 %s"), *Manifest.Name.ToString(), *MakeSingleLine(*Manifest.Title))
			: Manifest.Name.ToString();
		Lines.Add(FString::Printf(TEXT("%s: %s"), *Name, *MakeManifestActionsSummary(Manifest)));
	}

	return FString::Join(Lines, LINE_TERMINATOR);
}
}

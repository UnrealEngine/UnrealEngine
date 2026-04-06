// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "SplitGameplayTagsCommandlet.generated.h"

/**
 * One-shot migration commandlet that splits the monolithic DefaultGameplayTags.ini
 * into per-prefix tag list files under Config/Tags/, reducing Perforce merge
 * conflict surface area.
 *
 * Tags are grouped by their top-level namespace prefix (the first node before the
 * first dot). Prefixes with fewer than MinTags entries are folded into a catch-all
 * GameplayTags_Misc.ini rather than creating dozens of near-empty files.
 *
 * Output files use the [/Script/GameplayTags.GameplayTagsList] section and the
 * GameplayTagList=(Tag=...) format (no leading '+') expected by UGameplayTagsList,
 * matching the format of existing files already in Config/Tags/.
 *
 * All non-tag content in DefaultGameplayTags.ini is preserved in place:
 * settings, CategoryRemapping, GameplayTagTableList, and GameplayTagRedirects
 * entries are not touched.
 *
 * Usage:
 *   UnrealEditor.exe <Project> -run=SplitGameplayTags [options]
 *
 *   -DryRun          Report what would be done without writing any files.
 *   -NoSort          Preserve original tag order within output files.
 *                    Default: sort alphabetically for deterministic P4 diffs.
 *   -MinTags=N       Minimum tag count for a prefix to get its own file.
 *                    Default: 50. Lower values produce more, smaller files.
 *   -OutputDir=<p>   Target directory for split files (default: Config/Tags/).
 *   -SourceIni=<p>   Source ini to split (default: Config/DefaultGameplayTags.ini).
 *
 * After running: p4 add Config/Tags/GameplayTags_*.ini, then submit both the
 * new files and the modified DefaultGameplayTags.ini in a single changelist.
 */
UCLASS()
class USplitGameplayTagsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	USplitGameplayTagsCommandlet();
	virtual int32 Main(const FString& Params) override;

private:
	/**
	 * Extracts the tag name value from a raw +GameplayTagList=(Tag="...",DevComment="...") line.
	 * Returns an empty string if the line cannot be parsed.
	 */
	static FString ExtractTagName(const FString& Line);

	/** Returns the first dot-separated node of TagName (i.e. the top-level prefix). */
	static FString GetTopLevelPrefix(const FString& TagName);

	/**
	 * Converts a DefaultGameplayTags.ini tag line to the format used in Config/Tags split files.
	 * Strips the leading '+' from "+GameplayTagList=(...)" -> "GameplayTagList=(...)".
	 */
	static FString ToTagListLine(const FString& DefaultTagLine);
};

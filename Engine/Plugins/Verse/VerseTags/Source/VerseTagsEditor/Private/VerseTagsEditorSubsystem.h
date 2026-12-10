// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"

#include "VerseTagsEditorSubsystem.generated.h"

class AActor;

/** A Verse tag the tag picker offers. */
USTRUCT(BlueprintType)
struct FVerseTagInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "VerseTags")
	FString VersePath;

	/** The name the Details panel shows. */
	UPROPERTY(BlueprintReadOnly, Category = "VerseTags")
	FString DisplayName;

	/** Empty for a root tag. Anything with this tag also matches its parent. */
	UPROPERTY(BlueprintReadOnly, Category = "VerseTags")
	FString ParentVersePath;

	/** False for an abstract tag; add one of its descendants instead. */
	UPROPERTY(BlueprintReadOnly, Category = "VerseTags")
	bool bCanBeAdded = false;
};

/** Lists Verse tags and edits them on actors. Not Actor tags; entity tags are on SceneGraphEditorSubsystem. */
UCLASS(MinimalAPI)
class UVerseTagsEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}

	virtual UObject* ResolveToolDispatchTarget() const override;

	/**
	 * The tags the Details panel offers in the current level, parents first. Empty while a Verse build updates them.
	 * @param NameFilter Case-insensitive substring of the Verse path or display name.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "VerseTags")
	TArray<FVerseTagInfo> ListTags(const FString& NameFilter = TEXT("")) const;

	/** Stored tags only, without the ancestors they imply. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "VerseTags")
	TArray<FString> GetActorTags(AActor* Actor) const;

	/** Loaded actors in the current level, sorted by label. A tag also matches its descendants. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "VerseTags")
	TArray<AActor*> FindActorsWithTags(const TArray<FString>& Tags, bool bMatchAll) const;

	/**
	 * Adds to the first editable Verse Tag Markup component, creating one if needed. A tag replaces its ancestors there;
	 * one already held, directly or through a descendant, is skipped. Returns the resulting tags.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "VerseTags")
	TArray<FString> AddActorTags(AActor* Actor, const TArray<FString>& Tags);

	/**
	 * Removes each tag and its descendants, in order, re-adding a directly held tag's parent if it can be added and no
	 * other tag implies it. Each tag must be held; one held only through a descendant must be addable. Returns the
	 * resulting tags.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "VerseTags")
	TArray<FString> RemoveActorTags(AActor* Actor, const TArray<FString>& Tags);
};

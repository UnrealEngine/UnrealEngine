// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "GameplayTagContainer.h"

#include "GameplayTagRedirectors.generated.h"

/** A single redirect from a deleted tag to the new tag that should replace it */
USTRUCT()
struct FGameplayTagRedirect
{
	GENERATED_BODY()

public:
	FGameplayTagRedirect() { }

	UPROPERTY(EditAnywhere, Category = GameplayTags)
	FName OldTagName;

	UPROPERTY(EditAnywhere, Category = GameplayTags)
	FName NewTagName;

	friend inline bool operator==(const FGameplayTagRedirect& A, const FGameplayTagRedirect& B)
	{
		return A.OldTagName == B.OldTagName && A.NewTagName == B.NewTagName;
	}

	// This enables lookups by old tag name via FindByKey
	bool operator==(FName OtherOldTagName) const
	{
		return OldTagName == OtherOldTagName;
	}
};

class FGameplayTagRedirectors
{
public:
	static FGameplayTagRedirectors& Get();

	/** Sees if the tag name should be redirected to a different tag, returns null if there is no active redirect */
	const FGameplayTag* RedirectTag(const FName& InTagName) const;

	/** Adds redirects from the specified source. Faster than refreshing the entire list */
	void AddRedirectsFromSource(const struct FGameplayTagSource* Source);

	/** Refreshes the redirect map after a config change */
	void RefreshTagRedirects();

private:
	FGameplayTagRedirectors();

	/** Adds a list of tag redirects to the map */
	void AddRedirects(const TArray<FGameplayTagRedirect>& Redirects);

	/** The map of ini-configured tag redirectors */
	TMap<FName, FGameplayTag> TagRedirects;
};

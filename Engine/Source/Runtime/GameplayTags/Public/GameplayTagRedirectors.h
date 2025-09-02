// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "Misc/TransactionallySafeCriticalSection.h"
#include "GameplayTagContainer.h"

#include "GameplayTagRedirectors.generated.h"

#if WITH_EDITOR
class FBlake3;
#endif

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

	/** This class can be accessed by both the game thread and the async loading thread.Lock() / Unlock() must be used when calling unsafe functions. */
	void Lock() 
	{
		Mutex.Lock();
	}

	/** This class can be accessed by both the game thread and the async loading thread.Lock() / Unlock() must be used when calling unsafe functions. */
	void Unlock()
	{
		Mutex.Unlock();
	}

	/** Sees if the tag name should be redirected to a different tag, returns false if there is no active redirect */
	bool RedirectTag(const FName& InTagName, FGameplayTag& OutTag) const;

	/** Sees if the tag name should be redirected to a different tag, returns false if there is no active redirect. Not thread safe. Lock should be called prior to use that function */
	bool RedirectTagThreadUnsafe(const FName& InTagName, FGameplayTag& OutTag) const;

	/** Adds redirects from the specified source. Faster than refreshing the entire list */
	void AddRedirectsFromSource(const struct FGameplayTagSource* Source);

	/** Refreshes the redirect map after a config change */
	void RefreshTagRedirects();

#if WITH_EDITOR
	/** Update the hasher with a deterministic hash of the existing redirects. Used for e.g. IncrementalCook keys. */
	void Hash(FBlake3& Hasher);
#endif

private:
	FGameplayTagRedirectors();

	/** Adds a list of tag redirects to the map */
	void AddRedirects(const TArray<FGameplayTagRedirect>& Redirects);

	/** The map of ini-configured tag redirectors */
	TMap<FName, FGameplayTag> TagRedirects;

	/** TagRedirects can be accessed from multiple threads */
	mutable FTransactionallySafeCriticalSection Mutex;
};

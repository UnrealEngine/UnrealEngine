// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ObjectMacros.h"

#include "VerseAccessSpecifier.generated.h"

UENUM()
enum class EVerseAccessSpecifier
{
	Unspecified UMETA(Hidden),
	Public UMETA(DisplayName = "public"),
	Protected UMETA(DisplayName = "protected"),
	Internal UMETA(DisplayName = "internal"),
	Scoped UMETA(DisplayName = "scoped"),
	Private UMETA(DisplayName = "private"),
	EpicInternal UMETA(DisplayName = "epic_internal"),
	Count UMETA(Hidden)
};

/**
 * Pairs an access specifier with the verse paths that scope its access. The two must travel
 * together since scoped paths are only meaningful when the access is EVerseAccessSpecifier::Scoped.
 */
USTRUCT()
struct FVerseAccessSpecifier
{
	GENERATED_BODY()

	FVerseAccessSpecifier() = default;

	FVerseAccessSpecifier(EVerseAccessSpecifier InAccess, TArray<FString> InScopes = {})
		: Access(InAccess)
		, AccessScopes(MoveTemp(InScopes))
	{
	}

	[[nodiscard]] EVerseAccessSpecifier GetAccess() const { return Access; }
	[[nodiscard]] TConstArrayView<FString> GetAccessScopes() const { return AccessScopes; }

private:
	UPROPERTY()
	EVerseAccessSpecifier Access = EVerseAccessSpecifier::Unspecified;

	UPROPERTY()
	TArray<FString> AccessScopes;
};

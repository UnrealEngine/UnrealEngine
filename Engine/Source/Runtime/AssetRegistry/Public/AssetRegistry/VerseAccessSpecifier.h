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
	Public,
	Protected,
	Internal,
	Scoped,
	Private,
	EpicInternal,
	Count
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
	EVerseAccessSpecifier Access = EVerseAccessSpecifier::Private;

	UPROPERTY()
	TArray<FString> AccessScopes;
};

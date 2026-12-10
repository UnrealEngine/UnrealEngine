// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tag.h"
#include "TagKey.h"

class UVerseTagBase;
struct FVerseTagInstanceContainer;

class FVerseTagInstanceContainerTypeInfoIterator
{
public:
	VERSETAGS_API FVerseTagInstanceContainerTypeInfoIterator(const FVerseTagInstanceContainer& InContainer);

	VERSETAGS_API FVerseTagInstanceContainerTypeInfoIterator& operator++();

	VERSETAGS_API FVerseTagTypeInfo operator* () const;

	VERSETAGS_API operator bool() const;

private:
	bool IsValid() const;

	TMap<int64, TObjectPtr<UVerseTagBase>>::TConstIterator It;
};

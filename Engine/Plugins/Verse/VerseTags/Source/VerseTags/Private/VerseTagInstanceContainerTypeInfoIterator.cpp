// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagInstanceContainerTypeInfoIterator.h"

#include "VerseTagTypeInfo.h"
#include "VerseTagInstanceContainer.h"

FVerseTagInstanceContainerTypeInfoIterator::FVerseTagInstanceContainerTypeInfoIterator(const FVerseTagInstanceContainer& InContainer)
: It(InContainer.InternalTags.CreateConstIterator())
{
}

FVerseTagInstanceContainerTypeInfoIterator& FVerseTagInstanceContainerTypeInfoIterator::operator++()
{
	++It;
	return *this;
}

FVerseTagTypeInfo FVerseTagInstanceContainerTypeInfoIterator::operator*() const
{
	if (!IsValid())
	{
		return FVerseTagTypeInfo();
	}

	const UVerseTagBase* TagInstance = It.Value();
	if (TagInstance == nullptr)
	{
		return FVerseTagTypeInfo();
	}

	const TSubclassOf<UVerseTagBase> Subclass = TagInstance->GetClass();
	return FVerseTagTypeInfo(Subclass);
}

FVerseTagInstanceContainerTypeInfoIterator::operator bool() const
{
	return IsValid();
}

bool FVerseTagInstanceContainerTypeInfoIterator::IsValid() const
{
	return (bool)It;
}

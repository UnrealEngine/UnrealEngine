// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "AutoRTFM/Defines.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "Internationalization/IBreakIterator.h"

#if UE_ENABLE_ICU

THIRD_PARTY_INCLUDES_START
	#include <unicode/brkiter.h>
THIRD_PARTY_INCLUDES_END

/**
 * Manages the lifespan of ICU break iterators
 */
class FICUBreakIteratorManager
{
public:
	static void Create();
	static void Destroy();
	static bool IsInitialized();
	static FICUBreakIteratorManager& Get();

	/**
	 * These can be called inside an AutoRTFM transaction. ICU isn't instrumented, so the iterators are cloned, and the map of
	 * allocated iterators is written, only in the open.
	 * An abort frees the owner of an iterator that closed code created in the transaction without destroying it,
	 * so the abort destroys the iterator.
	 * An abort brings back the owner of an iterator that closed code destroys in the transaction,
	 * so that iterator is destroyed only when the transaction commits.
	 * An iterator that open code creates or destroys is created or destroyed at once, because an abort doesn't undo open code.
	 */
	TWeakPtr<icu::BreakIterator> CreateCharacterBoundaryIterator();
	TWeakPtr<icu::BreakIterator> CreateWordBreakIterator();
	TWeakPtr<icu::BreakIterator> CreateLineBreakIterator();
	void DestroyIterator(TWeakPtr<icu::BreakIterator>& InIterator);

	/**
	 * Gives the iterator new text. Inside a transaction the iterator gets an open copy of the text, because ICU frees its text
	 * in the open. Closed code in a transaction moves InOutIterator to a new iterator instead of replacing the text of the old
	 * one, so nothing reads the old text, which may be a view that is no longer valid. An abort gives the owner the old
	 * iterator back as it was, and a commit destroys it.
	 */
	void SetText(TWeakPtr<icu::BreakIterator>& InOutIterator, FString&& InString);
	void SetTextRef(TWeakPtr<icu::BreakIterator>& InOutIterator, FStringView InString);

	/**
	 * Inside a transaction, registers an abort handler that gives the ICU iterator back the position that it has now.
	 * Call it in the open for closed callers, before an ICU call that moves the iterator: an abort doesn't undo that call,
	 * but the owner of an iterator that survives the abort expects the position it had before the transaction.
	 */
	AUTORTFM_OPEN static void RestoreOnAbort(const TSharedRef<icu::BreakIterator>& InIterator);

private:
	/** Clones the default culture's iterator of the given type (an EBreakIteratorType) */
	TWeakPtr<icu::BreakIterator> CreateIterator(const uint8 InBreakIteratorType);
	AUTORTFM_OPEN TWeakPtr<icu::BreakIterator> CreateIteratorInTheOpen(const uint8 InBreakIteratorType, const bool bInDestroyOnAbort);
	/** Clones the culture's iterator that InIterator was cloned from, and gives the clone a copy of the text */
	AUTORTFM_OPEN TWeakPtr<icu::BreakIterator> CreateIteratorWithTextInTheOpen(const TWeakPtr<icu::BreakIterator>& InIterator, FStringView InString);
	/** Call with AllocatedIteratorsCS held */
	TSharedRef<icu::BreakIterator> AddIterator(const TSharedRef<const icu::BreakIterator>& InPrototype, const bool bInDestroyOnAbort);
	AUTORTFM_OPEN void DestroyIteratorInTheOpen(const TWeakPtr<icu::BreakIterator>& InIterator);

	struct FAllocatedIterator
	{
		TSharedPtr<icu::BreakIterator> Iterator;
		/** The culture's iterator that this one was cloned from */
		TSharedPtr<const icu::BreakIterator> Prototype;
	};

	static FICUBreakIteratorManager* Singleton;
	FCriticalSection AllocatedIteratorsCS;
	TMap<const icu::BreakIterator*, FAllocatedIterator> AllocatedIterators;
};

/**
 * Wraps an ICU break iterator instance inside our own break iterator API.
 * ICU isn't instrumented by AutoRTFM, so the ICU calls run in the open.
 * Inside a transaction, a closed call that moves the ICU iterator registers an abort handler that restores its position,
 * and a closed call that replaces the text moves to a new ICU iterator, so an iterator that survives an abort carries on
 * from where it was. Calls from open code aren't undone.
 */
class FICUBreakIterator : public IBreakIterator
{
public:
	FICUBreakIterator(TWeakPtr<icu::BreakIterator>&& InICUBreakIteratorHandle);
	virtual ~FICUBreakIterator();

	virtual void SetString(FString&& InString) override;
	virtual void SetStringRef(FStringView InString) override;

	virtual int32 GetCurrentPosition() const override;

	virtual int32 ResetToBeginning() override;
	virtual int32 ResetToEnd() override;

	virtual int32 MoveToPrevious() override;
	virtual int32 MoveToNext() override;
	virtual int32 MoveToCandidateBefore(const int32 InIndex) override;
	virtual int32 MoveToCandidateAfter(const int32 InIndex) override;

protected:
	TSharedRef<icu::BreakIterator> GetInternalBreakIterator() const;

private:
	TWeakPtr<icu::BreakIterator> ICUBreakIteratorHandle;
};

#endif

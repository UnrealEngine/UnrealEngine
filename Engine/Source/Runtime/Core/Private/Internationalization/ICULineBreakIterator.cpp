// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"
#include "Internationalization/IBreakIterator.h"
#include "Internationalization/BreakIterator.h"

#if UE_ENABLE_ICU
#include "AutoRTFM.h"
#include "Internationalization/ICUBreakIterator.h"
#include "Internationalization/ICUTextCharacterIterator.h"
#include "HAL/IConsoleManager.h"

enum class EHangulTextWrappingMethod : uint8
{
	/** Wrap per-syllable (default Geumchik wrapping) */
	PerSyllable = 0,

	/** Wrap per-word (preferred native wrapping) */
	PerWord,
};

static TAutoConsoleVariable<int32> CVarHangulTextWrappingMethod(
	TEXT("Localization.HangulTextWrappingMethod"),
	static_cast<int32>(EHangulTextWrappingMethod::PerWord),
	TEXT("0: PerSyllable, 1: PerWord (default)."),
	ECVF_Default
	);

EHangulTextWrappingMethod GetHangulTextWrappingMethod()
{
	const int32 HangulTextWrappingMethodAsInt = CVarHangulTextWrappingMethod.AsVariable()->GetInt();
	if (HangulTextWrappingMethodAsInt >= static_cast<int32>(EHangulTextWrappingMethod::PerSyllable) && HangulTextWrappingMethodAsInt <= static_cast<int32>(EHangulTextWrappingMethod::PerWord))
	{
		return static_cast<EHangulTextWrappingMethod>(HangulTextWrappingMethodAsInt);
	}
	return EHangulTextWrappingMethod::PerWord;
}

FORCEINLINE bool IsHangul(const UChar32 InChar)
{
	return InChar >= 0xAC00 && InChar <= 0xD7A3;
}

class FICULineBreakIterator : public IBreakIterator
{
public:
	FICULineBreakIterator();
	virtual ~FICULineBreakIterator();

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
	int32 MoveToPreviousImpl();
	int32 MoveToNextImpl();

	/**
	 * ICU isn't instrumented by AutoRTFM, so these run in the open. They return the new position, which the closed callers
	 * store, so an abort restores it with the rest of this iterator. Every search starts from a position that it is given,
	 * so where an aborted search leaves the ICU iterator doesn't matter.
	 */
	AUTORTFM_OPEN int32 FindPrevious(const int32 InPosition) const;
	AUTORTFM_OPEN int32 FindNext(const int32 InPosition) const;
	AUTORTFM_OPEN int32 FindFirst() const;
	AUTORTFM_OPEN int32 FindLast() const;

	TSharedRef<icu::BreakIterator> GetInternalLineBreakIterator() const;

private:
	TWeakPtr<icu::BreakIterator> ICULineBreakIteratorHandle;
	int32 CurrentPosition;
};

FICULineBreakIterator::FICULineBreakIterator()
	: ICULineBreakIteratorHandle(FICUBreakIteratorManager::Get().CreateLineBreakIterator())
	, CurrentPosition(0)
{
}

FICULineBreakIterator::~FICULineBreakIterator()
{
	if (FICUBreakIteratorManager::IsInitialized())
	{
		// This assumes that FICULineBreakIterator owns the iterators, and that nothing ever copies an FICULineBreakIterator instance
		FICUBreakIteratorManager::Get().DestroyIterator(ICULineBreakIteratorHandle);
	}
}

void FICULineBreakIterator::SetString(FString&& InString)
{
	FICUBreakIteratorManager::Get().SetText(ICULineBreakIteratorHandle, MoveTemp(InString));
	ResetToBeginning();
}

void FICULineBreakIterator::SetStringRef(FStringView InString)
{
	FICUBreakIteratorManager::Get().SetTextRef(ICULineBreakIteratorHandle, InString);
	ResetToBeginning();
}

int32 FICULineBreakIterator::GetCurrentPosition() const
{
	return CurrentPosition;
}

int32 FICULineBreakIterator::ResetToBeginning()
{
	CurrentPosition = FindFirst();
	return CurrentPosition;
}

int32 FICULineBreakIterator::ResetToEnd()
{
	CurrentPosition = FindLast();
	return CurrentPosition;
}

int32 FICULineBreakIterator::FindFirst() const
{
	TSharedRef<icu::BreakIterator> LineBrkIt = GetInternalLineBreakIterator();
	return static_cast<FICUTextCharacterIterator&>(LineBrkIt->getText()).InternalIndexToSourceIndex(LineBrkIt->first());
}

int32 FICULineBreakIterator::FindLast() const
{
	TSharedRef<icu::BreakIterator> LineBrkIt = GetInternalLineBreakIterator();
	return static_cast<FICUTextCharacterIterator&>(LineBrkIt->getText()).InternalIndexToSourceIndex(LineBrkIt->last());
}

int32 FICULineBreakIterator::MoveToPrevious()
{
	return MoveToPreviousImpl();
}

int32 FICULineBreakIterator::MoveToNext()
{
	return MoveToNextImpl();
}

int32 FICULineBreakIterator::MoveToCandidateBefore(const int32 InIndex)
{
	CurrentPosition = InIndex;
	return MoveToPreviousImpl();
}

int32 FICULineBreakIterator::MoveToCandidateAfter(const int32 InIndex)
{
	CurrentPosition = InIndex;
	return MoveToNextImpl();
}

int32 FICULineBreakIterator::MoveToPreviousImpl()
{
	CurrentPosition = FindPrevious(CurrentPosition);
	return CurrentPosition;
}

int32 FICULineBreakIterator::FindPrevious(const int32 InPosition) const
{
	TSharedRef<icu::BreakIterator> LineBrkIt = GetInternalLineBreakIterator();
	FICUTextCharacterIterator& CharIt = static_cast<FICUTextCharacterIterator&>(LineBrkIt->getText());

	int32 InternalPosition = CharIt.SourceIndexToInternalIndex(InPosition);

	// For Hangul using per-word wrapping, we walk back to the first Hangul character in the word and use that as the starting point for the 
	// line-break iterator, as this will correctly handle the remaining Geumchik wrapping rules, without also causing per-syllable wrapping
	if (GetHangulTextWrappingMethod() == EHangulTextWrappingMethod::PerWord)
	{
		CharIt.setIndex32(InternalPosition);

		if (IsHangul(CharIt.current32()))
		{
			// Walk to the start of the Hangul characters
			while (CharIt.hasPrevious() && IsHangul(CharIt.previous32()))
			{
				InternalPosition = CharIt.getIndex();
			}
		}
	}

	InternalPosition = LineBrkIt->preceding(InternalPosition);
	return CharIt.InternalIndexToSourceIndex(InternalPosition);
}

int32 FICULineBreakIterator::MoveToNextImpl()
{
	CurrentPosition = FindNext(CurrentPosition);
	return CurrentPosition;
}

int32 FICULineBreakIterator::FindNext(const int32 InPosition) const
{
	TSharedRef<icu::BreakIterator> LineBrkIt = GetInternalLineBreakIterator();
	FICUTextCharacterIterator& CharIt = static_cast<FICUTextCharacterIterator&>(LineBrkIt->getText());

	int32 InternalPosition = CharIt.SourceIndexToInternalIndex(InPosition);

	// For Hangul using per-word wrapping, we walk forward to the last Hangul character in the word and use that as the starting point for the 
	// line-break iterator, as this will correctly handle the remaining Geumchik wrapping rules, without also causing per-syllable wrapping
	if (GetHangulTextWrappingMethod() == EHangulTextWrappingMethod::PerWord)
	{
		CharIt.setIndex32(InternalPosition);

		if (IsHangul(CharIt.current32()))
		{
			// Walk to the end of the Hangul characters
			while (CharIt.hasNext() && IsHangul(CharIt.next32()))
			{
				InternalPosition = CharIt.getIndex();
			}
		}
	}

	InternalPosition = LineBrkIt->following(InternalPosition);
	return CharIt.InternalIndexToSourceIndex(InternalPosition);
}

TSharedRef<icu::BreakIterator> FICULineBreakIterator::GetInternalLineBreakIterator() const
{
	return ICULineBreakIteratorHandle.Pin().ToSharedRef();
}

TSharedRef<IBreakIterator> FBreakIterator::CreateLineBreakIterator()
{
	return MakeShareable(new FICULineBreakIterator());
}


TSharedRef<IBreakIterator> FBreakIterator::GetLineBreakIterator()
{
	static thread_local TSharedPtr<IBreakIterator> CachedLineBreakIterator;
	if (!CachedLineBreakIterator.IsValid())
	{
		CachedLineBreakIterator = MakeShareable(new FICULineBreakIterator());
	}

	check(CachedLineBreakIterator.IsValid());
	return CachedLineBreakIterator.ToSharedRef();
}

#endif

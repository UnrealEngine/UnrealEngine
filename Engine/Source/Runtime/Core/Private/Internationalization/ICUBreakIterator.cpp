// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/ICUBreakIterator.h"
#include "AutoRTFM.h"
#include "Misc/ScopeLock.h"
#include "Internationalization/Internationalization.h"

#if UE_ENABLE_ICU
#include "Internationalization/ICUTextCharacterIterator.h"
#include "Internationalization/ICUCulture.h"

FICUBreakIteratorManager* FICUBreakIteratorManager::Singleton = nullptr;

void FICUBreakIteratorManager::Create()
{
	check(!Singleton);
	Singleton = new FICUBreakIteratorManager();
}

void FICUBreakIteratorManager::Destroy()
{
	check(Singleton);
	delete Singleton;
	Singleton = nullptr;
}

bool FICUBreakIteratorManager::IsInitialized()
{
	return Singleton != nullptr;
}

FICUBreakIteratorManager& FICUBreakIteratorManager::Get()
{
	check(Singleton);
	return *Singleton;
}

TWeakPtr<icu::BreakIterator> FICUBreakIteratorManager::CreateCharacterBoundaryIterator()
{
	return CreateIterator(static_cast<uint8>(EBreakIteratorType::Grapheme));
}

TWeakPtr<icu::BreakIterator> FICUBreakIteratorManager::CreateWordBreakIterator()
{
	return CreateIterator(static_cast<uint8>(EBreakIteratorType::Word));
}

TWeakPtr<icu::BreakIterator> FICUBreakIteratorManager::CreateLineBreakIterator()
{
	return CreateIterator(static_cast<uint8>(EBreakIteratorType::Line));
}

TWeakPtr<icu::BreakIterator> FICUBreakIteratorManager::CreateIterator(const uint8 InBreakIteratorType)
{
	// An abort frees an owner that closed code makes in the transaction without destroying it
	const bool bDestroyOnAbort = AutoRTFM::IsClosed();

	// AutoRTFM::Open hands the weak pointer to the closed as a closed copy, whose reference an abort releases
	return AutoRTFM::Open([this, InBreakIteratorType, bDestroyOnAbort]()
	{
		return CreateIteratorInTheOpen(InBreakIteratorType, bDestroyOnAbort);
	});
}

TWeakPtr<icu::BreakIterator> FICUBreakIteratorManager::CreateIteratorInTheOpen(const uint8 InBreakIteratorType, const bool bInDestroyOnAbort)
{
	const EBreakIteratorType BreakIteratorType = static_cast<EBreakIteratorType>(InBreakIteratorType);

	// The lock also serializes the culture's lazy creation of the iterator it clones
	FScopeLock ScopeLock(&AllocatedIteratorsCS);
	return AddIterator(FInternationalization::Get().GetDefaultCulture()->Implementation->GetBreakIterator(BreakIteratorType), bInDestroyOnAbort);
}

TWeakPtr<icu::BreakIterator> FICUBreakIteratorManager::CreateIteratorWithTextInTheOpen(const TWeakPtr<icu::BreakIterator>& InIterator, FStringView InString)
{
	TSharedPtr<icu::BreakIterator> Iterator;
	{
		FScopeLock ScopeLock(&AllocatedIteratorsCS);
		// Cloning the iterator itself would read its text
		const TSharedRef<const icu::BreakIterator> Prototype = AllocatedIterators.FindChecked(InIterator.Pin().Get()).Prototype.ToSharedRef();
		Iterator = AddIterator(Prototype, /*bInDestroyOnAbort*/true);
	}
	Iterator->adoptText(new FICUTextCharacterIterator(FString(InString))); // ICUBreakIterator takes ownership of this instance
	return Iterator;
}

TSharedRef<icu::BreakIterator> FICUBreakIteratorManager::AddIterator(const TSharedRef<const icu::BreakIterator>& InPrototype, const bool bInDestroyOnAbort)
{
	TSharedRef<icu::BreakIterator> Iterator = MakeShareable(InPrototype->clone());
	AllocatedIterators.Add(&Iterator.Get(), FAllocatedIterator{ Iterator, InPrototype });

	if (bInDestroyOnAbort)
	{
		// The handler holds a weak pointer, so it skips an iterator that open code destroys before the abort,
		// even when a newer iterator has the same address
		AutoRTFM::OnAbort<AutoRTFM::EOpenBehavior::SameAsClosed>([this, WeakIterator = TWeakPtr<icu::BreakIterator>(Iterator)]()
		{
			DestroyIteratorInTheOpen(WeakIterator);
		});
	}
	return Iterator;
}

void FICUBreakIteratorManager::DestroyIterator(TWeakPtr<icu::BreakIterator>& InIterator)
{
	// An abort brings back an owner that closed code destroys in the transaction, so its iterator waits for the commit
	const bool bWaitForCommit = AutoRTFM::IsClosed();
	UE_AUTORTFM_OPEN
	{
		if (bWaitForCommit)
		{
			AutoRTFM::OnCommit<AutoRTFM::EOpenBehavior::SameAsClosed>([this, WeakIterator = InIterator]()
			{
				DestroyIteratorInTheOpen(WeakIterator);
			});
		}
		else
		{
			DestroyIteratorInTheOpen(InIterator);
		}
	};
	InIterator.Reset();
}

void FICUBreakIteratorManager::DestroyIteratorInTheOpen(const TWeakPtr<icu::BreakIterator>& InIterator)
{
	if (TSharedPtr<icu::BreakIterator> Iterator = InIterator.Pin())
	{
		FScopeLock ScopeLock(&AllocatedIteratorsCS);
		AllocatedIterators.Remove(Iterator.Get());
	}
}

void FICUBreakIteratorManager::SetText(TWeakPtr<icu::BreakIterator>& InOutIterator, FString&& InString)
{
	if (AutoRTFM::IsTransactional())
	{
		SetTextRef(InOutIterator, InString);
	}
	else
	{
		InOutIterator.Pin().ToSharedRef()->adoptText(new FICUTextCharacterIterator(MoveTemp(InString))); // ICUBreakIterator takes ownership of this instance
	}
}

void FICUBreakIteratorManager::SetTextRef(TWeakPtr<icu::BreakIterator>& InOutIterator, FStringView InString)
{
	if (AutoRTFM::IsClosed())
	{
		// The abort destroys the new iterator and rolls InOutIterator back, and the commit destroys the old one
		TWeakPtr<icu::BreakIterator> NewIterator = AutoRTFM::Open([this, &InOutIterator, InString]()
		{
			return CreateIteratorWithTextInTheOpen(InOutIterator, InString);
		});
		DestroyIterator(InOutIterator);
		InOutIterator = MoveTemp(NewIterator);
	}
	else if (AutoRTFM::IsTransactional())
	{
		// Open code inside a transaction: the view may point into memory that an abort frees or rolls back
		InOutIterator.Pin().ToSharedRef()->adoptText(new FICUTextCharacterIterator(FString(InString))); // ICUBreakIterator takes ownership of this instance
	}
	else
	{
		InOutIterator.Pin().ToSharedRef()->adoptText(new FICUTextCharacterIterator(InString)); // ICUBreakIterator takes ownership of this instance
	}
}

void FICUBreakIteratorManager::RestoreOnAbort(const TSharedRef<icu::BreakIterator>& InIterator)
{
	AutoRTFM::OnAbort<AutoRTFM::EOpenBehavior::SameAsClosed>([WeakIterator = TWeakPtr<icu::BreakIterator>(InIterator), Position = InIterator->current()]()
	{
		// The iterator is gone when it was created in the transaction and its abort handler has destroyed it
		if (TSharedPtr<icu::BreakIterator> Iterator = WeakIterator.Pin())
		{
			// ICU's current position is always a boundary of the text, even after a move returns DONE,
			// so this moves the iterator back to it
			Iterator->isBoundary(Position);
		}
	});
}

namespace UE::Internationalization::Private
{
	/**
	 * Runs InMove on the ICU iterator in the open and returns the source index of the boundary that it returns.
	 * When the caller is closed, an abort moves the iterator back.
	 */
	template <typename MoveType>
	int32 MoveICUBreakIterator(const TWeakPtr<icu::BreakIterator>& InHandle, MoveType&& InMove)
	{
		const bool bRestoreOnAbort = AutoRTFM::IsClosed();
		return AutoRTFM::Open([&InHandle, &InMove, bRestoreOnAbort]()
		{
			TSharedRef<icu::BreakIterator> BrkIt = InHandle.Pin().ToSharedRef();
			if (bRestoreOnAbort)
			{
				FICUBreakIteratorManager::RestoreOnAbort(BrkIt);
			}
			FICUTextCharacterIterator& CharIt = static_cast<FICUTextCharacterIterator&>(BrkIt->getText());
			return CharIt.InternalIndexToSourceIndex(InMove(*BrkIt, CharIt));
		});
	}
}

FICUBreakIterator::FICUBreakIterator(TWeakPtr<icu::BreakIterator>&& InICUBreakIteratorHandle)
	: ICUBreakIteratorHandle(InICUBreakIteratorHandle)
{
}

FICUBreakIterator::~FICUBreakIterator()
{
	if (FICUBreakIteratorManager::IsInitialized())
	{
		// This assumes that FICUBreakIterator owns the iterator, and that nothing ever copies an FICUBreakIterator instance
		FICUBreakIteratorManager::Get().DestroyIterator(ICUBreakIteratorHandle);
	}
}

void FICUBreakIterator::SetString(FString&& InString)
{
	FICUBreakIteratorManager::Get().SetText(ICUBreakIteratorHandle, MoveTemp(InString));
	ResetToBeginning();
}

void FICUBreakIterator::SetStringRef(FStringView InString)
{
	FICUBreakIteratorManager::Get().SetTextRef(ICUBreakIteratorHandle, InString);
	ResetToBeginning();
}

int32 FICUBreakIterator::GetCurrentPosition() const
{
	return AutoRTFM::Open([&]()
	{
		TSharedRef<icu::BreakIterator> BrkIt = GetInternalBreakIterator();
		const int32 InternalIndex = BrkIt->current();
		return static_cast<FICUTextCharacterIterator&>(BrkIt->getText()).InternalIndexToSourceIndex(InternalIndex);
	});
}

int32 FICUBreakIterator::ResetToBeginning()
{
	return UE::Internationalization::Private::MoveICUBreakIterator(ICUBreakIteratorHandle,
		[](icu::BreakIterator& BrkIt, FICUTextCharacterIterator&) { return BrkIt.first(); });
}

int32 FICUBreakIterator::ResetToEnd()
{
	return UE::Internationalization::Private::MoveICUBreakIterator(ICUBreakIteratorHandle,
		[](icu::BreakIterator& BrkIt, FICUTextCharacterIterator&) { return BrkIt.last(); });
}

int32 FICUBreakIterator::MoveToPrevious()
{
	return UE::Internationalization::Private::MoveICUBreakIterator(ICUBreakIteratorHandle,
		[](icu::BreakIterator& BrkIt, FICUTextCharacterIterator&) { return BrkIt.previous(); });
}

int32 FICUBreakIterator::MoveToNext()
{
	return UE::Internationalization::Private::MoveICUBreakIterator(ICUBreakIteratorHandle,
		[](icu::BreakIterator& BrkIt, FICUTextCharacterIterator&) { return BrkIt.next(); });
}

int32 FICUBreakIterator::MoveToCandidateBefore(const int32 InIndex)
{
	return UE::Internationalization::Private::MoveICUBreakIterator(ICUBreakIteratorHandle,
		[InIndex](icu::BreakIterator& BrkIt, FICUTextCharacterIterator& CharIt) { return BrkIt.preceding(CharIt.SourceIndexToInternalIndex(InIndex)); });
}

int32 FICUBreakIterator::MoveToCandidateAfter(const int32 InIndex)
{
	return UE::Internationalization::Private::MoveICUBreakIterator(ICUBreakIteratorHandle,
		[InIndex](icu::BreakIterator& BrkIt, FICUTextCharacterIterator& CharIt) { return BrkIt.following(CharIt.SourceIndexToInternalIndex(InIndex)); });
}

TSharedRef<icu::BreakIterator> FICUBreakIterator::GetInternalBreakIterator() const
{
	return ICUBreakIteratorHandle.Pin().ToSharedRef();
}

#endif

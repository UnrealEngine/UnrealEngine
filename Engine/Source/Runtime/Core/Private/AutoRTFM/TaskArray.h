// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Utils.h"

namespace AutoRTFM
{

template<typename T> class TBackwards final
{
	T& Obj;
public:
	TBackwards(T& Obj) : Obj(Obj) {}
	auto begin() { return Obj.rbegin(); }
	auto end() { return Obj.rend(); }
};

template<typename InKeyType, typename InValType>
struct TTaskArrayKeyValuePair
{
	InKeyType Key;
	InValType Val;

	TTaskArrayKeyValuePair() = default;
	TTaskArrayKeyValuePair(const InKeyType& Key, const InValType& Val) : Key(Key), Val(Val) {}
	TTaskArrayKeyValuePair(InKeyType&& Key, InValType&& Val) : Key(MoveTemp(Key)), Val(MoveTemp(Val)) {}
};

template<typename InElementType>
class TTaskArray final
{
	using SKey = const void*;

	using KeyedElementType = TBitArray<>;

	using PairType = TTaskArrayKeyValuePair<SKey*, InElementType*>;

	struct FInternalArray final
	{
		using IsKeyedArrayType = TBitArray<>;
		using KeyArrayType = TArray<SKey>;
		using ElementArrayType = TArray<InElementType>;
		using SizeType = typename ElementArrayType::SizeType;

		// This iterator is just a zip of the two data structures that make up the array.
		template<typename IsKeyedIterType, typename KeyIterType, typename ElementIterType> struct TIterator final
		{
			explicit TIterator(IsKeyedIterType IsKeyedIter, KeyIterType KeyIter, ElementIterType ElementIter) :
				IsKeyedIter(IsKeyedIter), KeyIter(KeyIter), ElementIter(ElementIter) {}

			PairType operator*() const
			{
				if (*IsKeyedIter)
				{
					return PairType(&*KeyIter, &*ElementIter);
				}
				else
				{
					return PairType(nullptr, &*ElementIter);
				}
			}

			TIterator& operator++()
			{
				// We only bump the key iterator if we are currently on a keyed iterator!
				if (*IsKeyedIter)
				{
					++KeyIter;
				}
				++IsKeyedIter;
				++ElementIter;
				return *this;
			}

			bool operator!=(const TIterator& Other) const
			{
				return (Other.IsKeyedIter != IsKeyedIter) || (Other.KeyIter != KeyIter) || (Other.ElementIter != ElementIter);
			}

		private:
			IsKeyedIterType IsKeyedIter;
			KeyIterType KeyIter;
			ElementIterType ElementIter;
		};

		IsKeyedArrayType IsKeyed;
		KeyArrayType Keys;
		ElementArrayType Elements;
		
		void AddKeyed(const SKey Key, const InElementType& Element)
		{
			IsKeyed.Add(true);
			Keys.Add(Key);
			Elements.Add(Element);
		}

		void AddKeyed(const SKey Key, InElementType&& Element)
		{
			IsKeyed.Add(true);
			Keys.Add(Key);
			Elements.Add(MoveTemp(Element));
		}

		void AddElement(const InElementType& Element)
		{
			IsKeyed.Add(false);
			Elements.Add(Element);
		}

		void AddElement(InElementType&& Element)
		{
			IsKeyed.Add(false);
			Elements.Add(MoveTemp(Element));
		}

		bool IsEmpty() const
		{
			const bool bResult = Elements.IsEmpty();
			ASSERT(bResult == IsKeyed.IsEmpty());
			return bResult;
		}

		SizeType Num() const
		{
			const SizeType Num = Elements.Num();
			ASSERT(Num == IsKeyed.Num());
			return Num;
		}

		void Empty()
		{
			IsKeyed.Empty();
			Keys.Empty();
			Elements.Empty();
		}

		using FIterator = TIterator<IsKeyedArrayType::FIterator, typename KeyArrayType::RangedForIteratorType, typename ElementArrayType::RangedForIteratorType>;
		using FConstIterator = TIterator<IsKeyedArrayType::FConstIterator, typename KeyArrayType::RangedForConstIteratorType, typename ElementArrayType::RangedForConstIteratorType>;
		using FReverseIterator = TIterator<IsKeyedArrayType::FReverseIterator, typename KeyArrayType::RangedForReverseIteratorType, typename ElementArrayType::RangedForReverseIteratorType>;
		using FConstReverseIterator = TIterator<IsKeyedArrayType::FConstReverseIterator, typename KeyArrayType::RangedForConstReverseIteratorType, typename ElementArrayType::RangedForConstReverseIteratorType>;
		
		FIterator begin() { return TIterator(IsKeyed.begin(), Keys.begin(), Elements.begin()); }
		FIterator end() { return TIterator(IsKeyed.end(), Keys.end(), Elements.end()); }

		FConstIterator begin() const { return TIterator(IsKeyed.begin(), Keys.begin(), Elements.begin()); }
		FConstIterator end() const { return TIterator(IsKeyed.end(), Keys.end(), Elements.end()); }

		FReverseIterator rbegin() { return TIterator(IsKeyed.rbegin(), Keys.rbegin(), Elements.rbegin()); }
		FReverseIterator rend() { return TIterator(IsKeyed.rend(), Keys.rend(), Elements.rend()); }

		FConstReverseIterator rbegin() const { return TIterator(IsKeyed.rbegin(), Keys.rbegin(), Elements.rbegin()); }
		FConstReverseIterator rend() const { return TIterator(IsKeyed.rend(), Keys.rend(), Elements.rend()); }
	};

public:
	TTaskArray() = default;

    bool IsEmpty() const { return Latest.IsEmpty() && Stash.IsEmpty(); }

    void Add(InElementType&& Value)
    {
		Latest.AddElement(MoveTemp(Value));
    }

	void Add(const InElementType& Value)
	{
		Latest.AddElement(Value);
	}

	void AddKeyed(SKey Key, InElementType&& Value)
    {
		ASSERT(Key != SKey{});
		Latest.AddKeyed(MoveTemp(Key), MoveTemp(Value));
		KeyedElements.FindOrAdd(Key).Add(false);
    }

	void AddKeyed(SKey Key, const InElementType& Value)
    {
		ASSERT(Key != SKey{});
		Latest.AddKeyed(MoveTemp(Key), Value);
		KeyedElements.FindOrAdd(Key).Add(false);
    }

	bool DeleteKey(SKey Key)
	{
		ASSERT(Key != SKey{});

		KeyedElementType* const KeyedElement = KeyedElements.Find(Key);

		if (UNLIKELY(nullptr == KeyedElement))
		{
			return false;
		}

		return INDEX_NONE != KeyedElement->FindAndSetLastZeroBit();
	}

	bool DeleteAllMatchingKeys(SKey Key)
	{
		ASSERT(Key != SKey{});

		KeyedElementType* const KeyedElement = KeyedElements.Find(Key);

		if (UNLIKELY(nullptr == KeyedElement))
		{
			return false;
		}

		for (FBitReference Bit : *KeyedElement)
		{
			Bit = true; //-V714 PVS doesn't seem to understand that `FBitReference` is backed by a ref so this assignment does change the underlying value.
		}

		return !KeyedElement->IsEmpty();
	}

    void AddAll(TTaskArray&& Other)
    {
        Canonicalize();

        for (FInternalArray& StashedVectorBox : Other.Stash)
        {
            Stash.Push(MoveTemp(StashedVectorBox));
        }
        Other.Stash.Empty();

        if (!Other.Latest.IsEmpty())
        {
            Stash.Push(MoveTemp(Other.Latest));
			Other.Latest = FInternalArray{};
        }

		for (auto& Pair : Other.KeyedElements)
		{
			KeyedElementType& KeyedElement = KeyedElements.FindOrAdd(Pair.Key);
			
			for (FBitReference Bit : Pair.Value)
			{
				KeyedElement.Add(Bit);
			}
		}
		Other.KeyedElements.Empty();
    }

    template<typename FunctorType>
    void ForEachForward(const FunctorType& Func)
    {
        for (FInternalArray& StashedVectorBox : Stash)
        {
            for (PairType Pair : StashedVectorBox)
            {
				ForwardProcessEntry(Pair, Func);
            }
        }

        for (PairType Pair : Latest)
        {
			ForwardProcessEntry(Pair, Func);
        }
    }

    template<typename FunctorType>
    void ForEachBackward(const FunctorType& Func)
    {
		for (PairType Pair : TBackwards(Latest))
		{
			BackwardProcessEntry(Pair, Func);
		}

		for (FInternalArray& StashedVectorBox : TBackwards(Stash))
		{
			for (PairType Pair : TBackwards(StashedVectorBox))
			{
				BackwardProcessEntry(Pair, Func);
			}
		}
    }

    void Reset()
    {
        Latest.Empty();
        Stash.Empty();
		KeyedElements.Empty();
    }

    size_t Num() const
    {
		typename FInternalArray::SizeType Result = Latest.Num();

        for (typename FInternalArray::SizeType Index = 0; Index < Stash.Num(); Index++)
        {
            const FInternalArray& StashedVector = Stash[Index];
            Result += StashedVector.Num();
        }

		return static_cast<size_t>(Result);
    }

private:
	UE_NONCOPYABLE(TTaskArray)

    // We don't want to do this too often; currently we just do it where it's asymptitically relevant like AddAll. This doesn't
    // logically change the TaskArray but it changes its internal representation. Hence the use of `mutable` and hence why this
    // method is `const`.
    void Canonicalize() const
    {
        if (!Latest.IsEmpty())
        {
			Stash.Push(MoveTemp(Latest));
			Latest = FInternalArray{};
		}
    }

	template<typename FunctorType>
	void ForwardProcessEntry(PairType Pair, const FunctorType& Func)
	{
		if (Pair.Key)
		{
			KeyedElementType* const KeyedElement = KeyedElements.Find(*Pair.Key);

			// We don't support keyed elements in the forward iterator (yet?).
			ASSERT(!KeyedElement);
		}

		Func(*Pair.Val);
	}

	template<typename FunctorType>
	void BackwardProcessEntry(PairType Pair, const FunctorType& Func)
	{
		if (Pair.Key)
		{
			KeyedElementType* const KeyedElement = KeyedElements.Find(*Pair.Key);

			const int32 Num = KeyedElement->Num();

			if (0 < Num)
			{
				const bool bLast = (*KeyedElement)[Num - 1];
				KeyedElement->RemoveAt(Num - 1);

				if (bLast)
				{
					static TFunction<void()> EmptyFunctor = [] {};

					// We have a deferred signal to pop this element, so do it now.
					*Pair.Key = SKey{};
					Pair.Val->Reset();
					*Pair.Val = EmptyFunctor;
					return;
				}
			}
		}

		ASSERT(Pair.Val);
		Func(*Pair.Val);
	}
    
    mutable FInternalArray Latest;
    mutable TArray<FInternalArray> Stash;
	mutable TMap<SKey, KeyedElementType> KeyedElements;
};

} // namespace AutoRTFM

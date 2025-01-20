// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Utils.h"
#include <type_traits>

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

	struct FBitMaskPerKeyType 
	{
		TBitArray<> Bits;
		int32 InitialIndex = 0;

		void RemoveFirst()
		{
			checkSlow(InitialIndex < Bits.Num());
			InitialIndex++;
		}

		void RemoveLast()
		{
			checkSlow(InitialIndex < Bits.Num());
			Bits.SetNumUninitialized(Bits.Num() - 1);
		}

		bool BitAt(int32 Index) const
		{
			return Bits[InitialIndex + Index];
		}

		int32 Num() const
		{
			return Bits.Num() - InitialIndex;
		}

		bool IsEmpty() const
		{
			return InitialIndex == Bits.Num();
		}
	};

	using PairType = TTaskArrayKeyValuePair<SKey*, InElementType*>;

	struct FInternalArray final
	{
		using IsKeyedArrayType = TBitArray<>;
		using KeyArrayType = TArray<SKey>;
		using ElementArrayType = TArray<InElementType>;
		using SizeType = typename ElementArrayType::SizeType;

		// This iterator is just a zip of the data structures that make up the array.
		template<typename IsKeyedIterType, typename KeyIterType, typename ElementIterType> struct TIterator final
		{
			explicit TIterator(IsKeyedIterType IsKeyedIter, KeyIterType KeyIter, ElementIterType ElementIter) :
				IsKeyedIter(IsKeyedIter), KeyIter(KeyIter), ElementIter(ElementIter) {}

			PairType operator*() const
			{
				SKey* const Key = (*IsKeyedIter) ? &*KeyIter : nullptr;
				return PairType(Key, &*ElementIter);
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

			bool operator==(const TIterator& Other) const
			{
				return !(*this != Other);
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
		
		void Add(const SKey Key, const InElementType& Element)
		{
			IsKeyed.Add(true);
			Keys.Add(Key);
			Elements.Add(Element);
		}

		void Add(const SKey Key, InElementType&& Element)
		{
			IsKeyed.Add(true);
			Keys.Add(Key);
			Elements.Add(MoveTemp(Element));
		}

		void Add(const InElementType& Element)
		{
			IsKeyed.Add(false);
			Elements.Add(Element);
		}

		void Add(InElementType&& Element)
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

		void Reset()
		{
			IsKeyed.Reset();
			Keys.Reset();
			Elements.Reset();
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
		Latest.Add(MoveTemp(Value));
    }

	void Add(const InElementType& Value)
	{
		Latest.Add(Value);
	}

	void AddKeyed(SKey Key, InElementType&& Value)
    {
		ASSERT(Key != SKey{});
		Latest.Add(MoveTemp(Key), MoveTemp(Value));
		BitMasksPerKey.FindOrAdd(Key).Bits.Add(false);
    }

	void AddKeyed(SKey Key, const InElementType& Value)
    {
		ASSERT(Key != SKey{});
		Latest.Add(MoveTemp(Key), Value);
		BitMasksPerKey.FindOrAdd(Key).Bits.Add(false);
    }

	bool DeleteKey(SKey Key)
	{
		ASSERT(Key != SKey{});

		FBitMaskPerKeyType* const KeyedElement = BitMasksPerKey.Find(Key);

		if (UNLIKELY(nullptr == KeyedElement))
		{
			return false;
		}

		return KeyedElement->Bits.FindAndSetLastZeroBit() >= KeyedElement->InitialIndex;
	}

	bool DeleteAllMatchingKeys(SKey Key)
	{
		ASSERT(Key != SKey{});

		FBitMaskPerKeyType* const KeyedElement = BitMasksPerKey.Find(Key);

		if (UNLIKELY(nullptr == KeyedElement))
		{
			return false;
		}

		if (KeyedElement->Num() == 0)
		{
			return false;
		}

		KeyedElement->Bits.SetRange(KeyedElement->InitialIndex, KeyedElement->Num(), true);
		return true;
	}

    void AddAll(TTaskArray&& Other)
    {
        Canonicalize();

        for (FInternalArray& StashedVectorBox : Other.Stash)
        {
            Stash.Push(MoveTemp(StashedVectorBox));
        }
        Other.Stash.Reset();

        if (!Other.Latest.IsEmpty())
        {
            Stash.Push(MoveTemp(Other.Latest));
			Other.Latest = FInternalArray{};
        }

		for (auto& Pair : Other.BitMasksPerKey)
		{
			const SKey& OtherKey = Pair.Key;
			FBitMaskPerKeyType& KeyedElement = BitMasksPerKey.FindOrAdd(OtherKey);

			const FBitMaskPerKeyType& OtherBitMask = Pair.Value;
			int OtherNumBits = OtherBitMask.Num();

			KeyedElement.Bits.AddRange(OtherBitMask.Bits, OtherBitMask.Num(), OtherBitMask.InitialIndex);
		}
		Other.BitMasksPerKey.Reset();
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
        Latest.Reset();
        Stash.Reset();
		BitMasksPerKey.Reset();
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

	UE_NONCOPYABLE(TTaskArray)

private:
    // We don't want to do this too often, as it'll involve a few allocations.
    void Canonicalize()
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
			FBitMaskPerKeyType* const KeyedElement = BitMasksPerKey.Find(*Pair.Key);

			if (KeyedElement && KeyedElement->Num() > 0)
			{
				const bool bFirst = KeyedElement->BitAt(0);
				KeyedElement->RemoveFirst();

				if (bFirst)
				{
					// We have a deferred signal to pop this element, so do it now.
					*Pair.Key = SKey{};
					if constexpr (std::is_invocable_v<InElementType>)
					{
						static const TFunction<void()> EmptyFunctor = [] {};
						Pair.Val->Reset();
						*Pair.Val = EmptyFunctor;
					}
					else
					{
						*Pair.Val = {};
					}
					return;
				}
			}
		}

		Func(*Pair.Val);
	}

	template<typename FunctorType>
	void BackwardProcessEntry(PairType Pair, const FunctorType& Func)
	{
		if (Pair.Key)
		{
			FBitMaskPerKeyType* const KeyedElement = BitMasksPerKey.Find(*Pair.Key);
			if (!KeyedElement)
			{
				return;
			}

			const int32 Num = KeyedElement->Num();

			if (Num > 0)
			{
				const bool bLast = KeyedElement->BitAt(Num - 1);
				KeyedElement->RemoveLast();

				if (bLast)
				{
					// We have a deferred signal to pop this element, so do it now.
					*Pair.Key = SKey{};
					if constexpr (std::is_invocable_v<InElementType>)
					{
						static const TFunction<void()> EmptyFunctor = [] {};
						Pair.Val->Reset();
						*Pair.Val = EmptyFunctor;
					}
					else
					{
						*Pair.Val = {};
					}

					return;
				}
			}
		}

		ASSERT(Pair.Val);
		Func(*Pair.Val);
	}
    
    FInternalArray Latest;
    TArray<FInternalArray> Stash;
	TMap<SKey, FBitMaskPerKeyType> BitMasksPerKey;
};

} // namespace AutoRTFM

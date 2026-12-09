// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/BuiltInAttributeTypes.h"
#include "UAF/ValueRuntime/ValueBundle.h"

#define UE_API UAF_API

namespace UE::UAF
{
	class FPoseValueBundle;

	/**
	 * Holds one float weight per bound value, for a blend mask or an additive.
	 * Each attribute type of the named set maps to one weight map with the key (AttributeType -> FFloatAnimationAttribute).
	 * The value transformers look up their per-value weights by this key.
	 * Only bound values carry weights, because an unbound map collection is keyed by value type only.
	 * FWeightValueBundle adds no data members and FValueBundle has no vtable, so From() can cast any FValueBundle to FWeightValueBundle.
	 * A pose bundle and a weight bundle share the key of the float curve map, so the casts and assignments from FPoseValueBundle are deleted.
	 */
	class FWeightValueBundle : public FValueBundle
	{
	public:
		/** Builds an empty weight bundle that allocates its maps with ReallocFun. */
		FWeightValueBundle(const FNamedSetSchema& NamedSet, FReallocFun ReallocFun);

		using FValueBundle::operator=;

		/** A pose bundle holds values, not weights. */
		FWeightValueBundle& operator=(const FPoseValueBundle& Pose) = delete;

		/** @copydoc operator=(const FPoseValueBundle&) */
		FWeightValueBundle& operator=(FPoseValueBundle&& Pose) = delete;

		/** Lets TOptional store its unset state inside the bundle, with no extra flag. */
		constexpr static bool bHasIntrusiveUnsetOptionalState = true;
		using IntrusiveUnsetOptionalStateType = FWeightValueBundle;

		explicit FWeightValueBundle(FIntrusiveUnsetOptionalState Tag)
			: FValueBundle(Tag)
		{
		}

		[[nodiscard]] bool operator==(FIntrusiveUnsetOptionalState Tag) const
		{
			return FValueBundle::operator==(Tag);
		}

		/**
		 * Sets every weight of every typed set to Weight.
		 * Replaces every bound map with one weight map per typed set of the named set.
		 * Keeps the unbound maps.
		 */
		UE_API void InitWeights(float Weight);

		/**
		 * Returns the weights for AttributeType.
		 * Returns nullptr when this bundle holds no weight map for AttributeType.
		 * The FAttributeSetIndex of the AttributeType typed set indexes the weight map.
		 *
		 * Example: Read the weight of a bone by name
		 * @code
		 *   if (const TBoundValueMap<FFloatAnimationAttribute>* BoneWeights = Weights.FindWeights<FBoneTransformAnimationAttribute>())
		 *   {
		 *       const FAttributeSetIndex HeadIndex = BoneWeights->GetTypedSet().FindIndex(FName(TEXT("head")));
		 *       if (HeadIndex.IsValid())
		 *       {
		 *           const float HeadWeight = BoneWeights->GetValue(HeadIndex).Value;
		 *       }
		 *   }
		 * @endcode
		 */
		template<class AttributeType>
		[[nodiscard]] TBoundValueMap<FFloatAnimationAttribute>* FindWeights();

		/** @copydoc FindWeights() */
		template<class AttributeType>
		[[nodiscard]] const TBoundValueMap<FFloatAnimationAttribute>* FindWeights() const;

		/** @copydoc FindWeights() */
		[[nodiscard]] TBoundValueMap<FFloatAnimationAttribute>* FindWeights(const UScriptStruct* AttributeType);

		/** @copydoc FindWeights() */
		[[nodiscard]] const TBoundValueMap<FFloatAnimationAttribute>* FindWeights(const UScriptStruct* AttributeType) const;

		/**
		 * Finds or adds the weights for AttributeType.
		 * Keeps the weights of a weight map that exists.
		 * A new weight map starts with every weight at zero.
		 * Returns nullptr when the named set holds no attribute of AttributeType.
		 */
		template<class AttributeType>
		[[nodiscard]] TBoundValueMap<FFloatAnimationAttribute>* FindOrAddWeights();

		/** @copydoc FindOrAddWeights() */
		[[nodiscard]] TBoundValueMap<FFloatAnimationAttribute>* FindOrAddWeights(const UScriptStruct* AttributeType);

		/**
		 * Finds or adds the weights for AttributeType, and sets every weight to Weight.
		 * Returns nullptr when the named set holds no attribute of AttributeType.
		 */
		template<class AttributeType>
		TBoundValueMap<FFloatAnimationAttribute>* FillWeights(float Weight);

		/** @copydoc FillWeights() */
		TBoundValueMap<FFloatAnimationAttribute>* FillWeights(const UScriptStruct* AttributeType, float Weight);

		/**
		 * Casts a FValueBundle reference to a FWeightValueBundle.
		 * Does not check that Bundle holds weight maps.
		 * The transformers ignore a bound map that has no weight key, and use their default weight for it.
		 */
		[[nodiscard]] static FWeightValueBundle& From(FValueBundle& Bundle);

		/** @copydoc From(FValueBundle&) */
		[[nodiscard]] static const FWeightValueBundle& From(const FValueBundle& Bundle);

		/** A pose bundle holds values, not weights. */
		static FWeightValueBundle& From(FPoseValueBundle& Pose) = delete;

		/** @copydoc From(FPoseValueBundle&) */
		static const FWeightValueBundle& From(const FPoseValueBundle& Pose) = delete;

	private:
		/** Returns the key (AttributeType -> FFloatAnimationAttribute) of the weight map for AttributeType. */
		template<class AttributeType>
		[[nodiscard]] static FAttributeMappingKey MakeWeightMappingKey();

		/** @copydoc MakeWeightMappingKey() */
		[[nodiscard]] static FAttributeMappingKey MakeWeightMappingKey(const UScriptStruct* AttributeType);
	};

	static_assert(sizeof(FWeightValueBundle) == sizeof(FValueBundle), "Types must have the same size to allow casting usage in From(..)");

	/** A weight bundle that allocates its maps on the heap. */
	class FWeightValueBundleHeap : public FWeightValueBundle
	{
	public:
		FWeightValueBundleHeap() = delete;

		/** Builds an empty weight bundle for NamedSet. */
		explicit FWeightValueBundleHeap(const FNamedSetSchema& NamedSet);

		using FWeightValueBundle::operator=;

		/** Lets TOptional store its unset state inside the bundle, with no extra flag. */
		constexpr static bool bHasIntrusiveUnsetOptionalState = true;
		using IntrusiveUnsetOptionalStateType = FWeightValueBundleHeap;

		explicit FWeightValueBundleHeap(FIntrusiveUnsetOptionalState Tag)
			: FWeightValueBundle(Tag)
		{
		}

		[[nodiscard]] bool operator==(FIntrusiveUnsetOptionalState Tag) const
		{
			return FWeightValueBundle::operator==(Tag);
		}
	};

	/**
	 * A weight bundle that allocates its maps on FMemStack.
	 * Keep an FMemMark alive longer than the bundle.
	 */
	class FWeightValueBundleStack : public FWeightValueBundle
	{
	public:
		FWeightValueBundleStack() = delete;

		/** Builds an empty weight bundle for NamedSet. */
		explicit FWeightValueBundleStack(const FNamedSetSchema& NamedSet);

		using FWeightValueBundle::operator=;

		/** Lets TOptional store its unset state inside the bundle, with no extra flag. */
		constexpr static bool bHasIntrusiveUnsetOptionalState = true;
		using IntrusiveUnsetOptionalStateType = FWeightValueBundleStack;

		explicit FWeightValueBundleStack(FIntrusiveUnsetOptionalState Tag)
			: FWeightValueBundle(Tag)
		{
		}

		[[nodiscard]] bool operator==(FIntrusiveUnsetOptionalState Tag) const
		{
			return FWeightValueBundle::operator==(Tag);
		}
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline FWeightValueBundle::FWeightValueBundle(const FNamedSetSchema& InNamedSet, FReallocFun InReallocFun)
		: FValueBundle(InNamedSet, InReallocFun)
	{
	}

	template<class AttributeType>
	inline FAttributeMappingKey FWeightValueBundle::MakeWeightMappingKey()
	{
		return FAttributeMappingKey::MakeFromTo<AttributeType, FFloatAnimationAttribute>();
	}

	inline FAttributeMappingKey FWeightValueBundle::MakeWeightMappingKey(const UScriptStruct* AttributeType)
	{
		return FAttributeMappingKey::MakeFromTo(AttributeType, FFloatAnimationAttribute::StaticStruct());
	}

	template<class AttributeType>
	inline TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FindWeights()
	{
		return GetBoundValueMaps().Find<FFloatAnimationAttribute>(MakeWeightMappingKey<AttributeType>());
	}

	template<class AttributeType>
	inline const TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FindWeights() const
	{
		return GetBoundValueMaps().Find<FFloatAnimationAttribute>(MakeWeightMappingKey<AttributeType>());
	}

	inline TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FindWeights(const UScriptStruct* AttributeType)
	{
		return GetBoundValueMaps().Find<FFloatAnimationAttribute>(MakeWeightMappingKey(AttributeType));
	}

	inline const TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FindWeights(const UScriptStruct* AttributeType) const
	{
		return GetBoundValueMaps().Find<FFloatAnimationAttribute>(MakeWeightMappingKey(AttributeType));
	}

	template<class AttributeType>
	inline TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FindOrAddWeights()
	{
		return GetBoundValueMaps().FindOrAdd<FFloatAnimationAttribute>(MakeWeightMappingKey<AttributeType>());
	}

	inline TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FindOrAddWeights(const UScriptStruct* AttributeType)
	{
		return GetBoundValueMaps().FindOrAdd<FFloatAnimationAttribute>(MakeWeightMappingKey(AttributeType));
	}

	template<class AttributeType>
	inline TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FillWeights(float Weight)
	{
		TBoundValueMap<FFloatAnimationAttribute>* Weights = FindOrAddWeights<AttributeType>();
		if (Weights != nullptr)
		{
			Weights->FillWithValue(FFloatAnimationAttribute{ Weight });
		}
		return Weights;
	}

	inline TBoundValueMap<FFloatAnimationAttribute>* FWeightValueBundle::FillWeights(const UScriptStruct* AttributeType, float Weight)
	{
		TBoundValueMap<FFloatAnimationAttribute>* Weights = FindOrAddWeights(AttributeType);
		if (Weights != nullptr)
		{
			Weights->FillWithValue(FFloatAnimationAttribute{ Weight });
		}
		return Weights;
	}

	inline FWeightValueBundle& FWeightValueBundle::From(FValueBundle& Bundle)
	{
		return static_cast<FWeightValueBundle&>(Bundle);
	}

	inline const FWeightValueBundle& FWeightValueBundle::From(const FValueBundle& Bundle)
	{
		return static_cast<const FWeightValueBundle&>(Bundle);
	}

	inline FWeightValueBundleHeap::FWeightValueBundleHeap(const FNamedSetSchema& NamedSet)
		: FWeightValueBundle(NamedSet, &FAllocatorTypeTrait<FDefaultAllocator>::Realloc)
	{
	}

	inline FWeightValueBundleStack::FWeightValueBundleStack(const FNamedSetSchema& NamedSet)
		: FWeightValueBundle(NamedSet, &FAllocatorTypeTrait<TMemStackAllocator<>>::Realloc)
	{
	}

	static_assert(sizeof(TOptional<FWeightValueBundle>) == sizeof(FWeightValueBundle));
	static_assert(sizeof(TOptional<FWeightValueBundleHeap>) == sizeof(FWeightValueBundleHeap));
	static_assert(sizeof(TOptional<FWeightValueBundleStack>) == sizeof(FWeightValueBundleStack));
} // namespace UE::UAF

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/Attributes/AttributeSetMap.h"
#include "UAF/Attributes/Transformers/Transformer.h"

#define UE_API UAF_API

namespace UE::UAF
{
	// A global registry to store attribute runtime metadata
	class FAttributeRuntimeRegistry
	{
	public:
		UE_NONCOPYABLE(FAttributeRuntimeRegistry);	// We disallow copy/move semantics

		using SetMapConstructorFun = TFunctionRef<FAttributeSetMap*(const FAttributeSetMap::FConstructArgs& Args)>;

		// Returns the set map registry instance
		[[nodiscard]] static UE_API FAttributeRuntimeRegistry& Get();

		// Constructs a set map from its UStruct value type
		[[nodiscard]] UE_API FAttributeSetMap* ConstructSetMap(const FAttributeSetMap::FConstructArgs& Args) const;

		// Returns the map of known attribute value transformers
		[[nodiscard]] UE_API FAttributeValueTransformerMapPtr GetTransformerMap() const;

		// Registers a set map of the specified value type
		template<class ValueType>
		void RegisterSetMapInitializer();

		template<class TransformerSpecializationType>
		bool RegisterAttributeValueTransformer();

	private:
		UE_API FAttributeRuntimeRegistry();
		UE_API void RegisterSetMapInitializer(UScriptStruct* ValueType, SetMapConstructorFun Initializer);
		UE_API bool RegisterAttributeValueTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc);

		// Initialize/destroy the global registry
		static UE_API void Init();
		static UE_API void Destroy();

		// A map of ValueType -> Set Map constructors
		// This is used for indirect construction when we have a UScriptStruct value type
		TMap<UScriptStruct*, SetMapConstructorFun> SetMapInitializers;
		mutable FRWLock SetMapInitializerLock;

		// A shared pointer to a map of transformer name -> transformer list (a transformer per value type)
		FAttributeValueTransformerMapPtr TransformerMap;
		mutable FRWLock TransformerMapLock;

		friend class FAnimNextModuleImpl;
	};

	//////////////////////////////////////////////////////////////////////////
	// Implementation

	template<class ValueType>
	inline void FAttributeRuntimeRegistry::RegisterSetMapInitializer()
	{
		RegisterSetMapInitializer(ValueType::StaticStruct(), [](const FAttributeSetMap::FConstructArgs& Args)
			{
				typename TAttributeSetMap<ValueType>::FConstructArgs TypedArgs(Args.TypedSet, Args.ValueType, Args.ReallocFun);

				return MakeAttributeSetMap<ValueType>(Args);
			});
	}

	template<class TransformerSpecializationType>
	inline bool FAttributeRuntimeRegistry::RegisterAttributeValueTransformer()
	{
		using TransformerType = typename TransformerSpecializationType::TransformerType;
		using ValueType = typename TransformerSpecializationType::ValueType;
		using FTransformFunc = typename TransformerType::FTransformFunc;

		static_assert(std::is_base_of_v<FAttributeValueTransformer, TransformerType>, "Specified transformer must derive from FAttributeValueTransformer and provide the necessary API");

		const FName TransformerName = TransformerType::TransformerName;
		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();

		// Signature must match our transformer
		FTransformFunc SpecializedTransformFunc = &TransformerSpecializationType::Transform;

#ifdef _MSC_VER
	#pragma warning(push)
	#pragma warning(disable : 4191) // unsafe conversion from 'function pointer type A' to 'function pointer type B'
#endif

		// Cast to a raw dummy function pointer type that we exclusively use for storage
		// The transformer is responsible for casting it back to the original type it specifies
		auto RawSpecializedTransformFunc = reinterpret_cast<FRawTransformerFunc>(SpecializedTransformFunc);

#ifdef _MSC_VER
	#pragma warning(pop)
#endif

		return RegisterAttributeValueTransformer(TransformerName, ValueTypeStruct, RawSpecializedTransformFunc);
	}
}

#undef UE_API

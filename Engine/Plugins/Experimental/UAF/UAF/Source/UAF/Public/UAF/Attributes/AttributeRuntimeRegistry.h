// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/Attributes/AttributeMap.h"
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

		using SetMapConstructorFun = TFunction<FAttributeSetMap*(const FAttributeSetMap::FConstructArgs& Args)>;
		using MapConstructorFun = TFunction<FAttributeMap*(FReallocFun ReallocFun)>;

		// Returns the set map registry instance
		[[nodiscard]] static UE_API FAttributeRuntimeRegistry& Get();

		// Constructs a set map from its UStruct value type
		[[nodiscard]] UE_API FAttributeSetMap* ConstructSetMap(const FAttributeSetMap::FConstructArgs& Args) const;

		// Constructs a name/value map from its UStruct value type
		[[nodiscard]] UE_API FAttributeMap* ConstructMap(UScriptStruct* ValueType, FReallocFun ReallocFun) const;

		// Returns the map of known attribute value transformers
		[[nodiscard]] UE_API FAttributeValueTransformerMapPtr GetTransformerMap() const;

		// Registers a set map of the specified value type
		template<class ValueType>
		void RegisterSetMapInitializer();

		// Registers a name/value map of the specified value type
		template<class ValueType>
		void RegisterMapInitializer();

		template<class TransformerSpecializationType>
		bool RegisterAttributeValueTransformer();

	private:
		UE_API FAttributeRuntimeRegistry();
		UE_API void RegisterSetMapInitializer(UScriptStruct* ValueType, SetMapConstructorFun Initializer);
		UE_API void RegisterMapInitializer(UScriptStruct* ValueType, MapConstructorFun Initializer);
		UE_API bool RegisterAttributeValueSetMapTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc);
		UE_API bool RegisterAttributeValueMapTransformer(FName TransformerName, UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc);

		// Initialize/destroy the global registry
		static UE_API void Init();
		static UE_API void Destroy();

		// A map of ValueType -> Set Map constructors
		// This is used for indirect construction when we have a UScriptStruct value type
		TMap<UScriptStruct*, SetMapConstructorFun> SetMapInitializers;
		mutable FRWLock SetMapInitializerLock;

		// A map of ValueType -> Map constructors
		// This is used for indirect construction when we have a UScriptStruct value type
		TMap<UScriptStruct*, MapConstructorFun> MapInitializers;
		mutable FRWLock MapInitializerLock;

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

	template<class ValueType>
	inline void FAttributeRuntimeRegistry::RegisterMapInitializer()
	{
		RegisterMapInitializer(ValueType::StaticStruct(), [](FReallocFun ReallocFun)
			{
				return MakeAttributeMap<ValueType>(ReallocFun);
			});
	}

	template<class TransformerSpecializationType>
	inline bool FAttributeRuntimeRegistry::RegisterAttributeValueTransformer()
	{
		using TransformerCppType = typename TransformerSpecializationType::TransformerType;
		using ValueType = typename TransformerSpecializationType::ValueType;

		static_assert(std::is_base_of_v<FAttributeValueTransformer, TransformerCppType>, "Specified transformer must derive from FAttributeValueTransformer and provide the necessary API");

		const FName TransformerName = TransformerCppType::TransformerName;
		UScriptStruct* ValueTypeStruct = ValueType::StaticStruct();

		bool bSuccess = false;

		if constexpr (requires { &TransformerSpecializationType::TransformSetMap; })
		{
			// Signature must match our transformer
			using FTransformSetMapFunc = typename TransformerCppType::FTransformSetMapFunc;
			FTransformSetMapFunc SpecializedTransformFunc = &TransformerSpecializationType::TransformSetMap;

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

			bSuccess |= RegisterAttributeValueSetMapTransformer(TransformerName, ValueTypeStruct, RawSpecializedTransformFunc);
		}

		if constexpr (requires { &TransformerSpecializationType::TransformMap; })
		{
			// Signature must match our transformer
			using FTransformMapFunc = typename TransformerCppType::FTransformMapFunc;
			FTransformMapFunc SpecializedTransformFunc = &TransformerSpecializationType::TransformMap;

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

			bSuccess |= RegisterAttributeValueMapTransformer(TransformerName, ValueTypeStruct, RawSpecializedTransformFunc);
		}

		// Returns true if we registered with at least one transformer type
		return bSuccess;
	}
}

#undef UE_API

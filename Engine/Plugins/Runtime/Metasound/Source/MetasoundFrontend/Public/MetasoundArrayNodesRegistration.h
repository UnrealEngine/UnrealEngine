// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundArrayNodes.h"
#include "MetasoundArrayShuffleNode.h"
#include "MetasoundArrayRandomNode.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundNodeRegistrationMacro.h"

#include <type_traits>

namespace Metasound
{
	template<typename ... ElementType>
	struct TEnableArrayNodes
	{
		static constexpr bool Value = true;
	};

	namespace MetasoundArrayNodesPrivate
	{
		// TArrayNodeSupport acts as a configuration sturct to determine whether
		// a particular TArrayNode can be instantiated for a specific ArrayType.
		//
		// Some ArrayNodes require that the array elements have certain properties
		// such as default element constructors, element copy constructors, etc.
		template<typename ArrayType>
		struct TArrayNodeSupport
		{
		private:
			using ElementType = typename MetasoundArrayNodesPrivate::TArrayElementType<ArrayType>::Type;

			static constexpr bool bIsElementParsableAndAssignable = TIsParsable<ElementType>::Value && std::is_copy_assignable<ElementType>::value;

			static constexpr bool bEnabled = TEnableArrayNodes<ElementType>::Value;

		public:
			
			// Array num is supported for all array types.
			static constexpr bool bIsArrayNumSupported = bEnabled;

			// Array last index is supported for all array types.
			static constexpr bool bIsArrayLastIndexSupported = bEnabled;

			// Element must be default parsable to create get operator because a
			// value must be returned even if the index is invalid. Also values are
			// assigned by copy.
			static constexpr bool bIsArrayGetSupported = bEnabled && bIsElementParsableAndAssignable;

			// Element must be copy assignable to set the value.
			static constexpr bool bIsArraySetSupported = bEnabled && std::is_copy_assignable<ElementType>::value && std::is_copy_constructible<ElementType>::value;

			// Elements must be copy constructible
			static constexpr bool bIsArrayConcatSupported = bEnabled && std::is_copy_constructible<ElementType>::value;

			// Elements must be copy constructible
			static constexpr bool bIsArraySubsetSupported = bEnabled && std::is_copy_constructible<ElementType>::value;

			// Array shuffle is supported for all types that get is supported for.
			static constexpr bool bIsArrayShuffleSupported = bEnabled && bIsElementParsableAndAssignable;

			// Random get is supported for all types that get is supported for.
			static constexpr bool bIsArrayRandomGetSupported = bEnabled && bIsElementParsableAndAssignable;
		};
	}

	namespace Frontend
	{
		/** Registers all available array nodes which can be instantiated for the given
		 * ArrayType. Some nodes cannot be instantiated due to limitations of the 
		 * array elements.
		 */
// Editor builds record the line of each registration below, so the MetaSound editor can open it for an array node.
#if WITH_EDITORONLY_DATA
#define UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(NodeType) Frontend::RegisterNode<NodeType>(InModuleInfo, Frontend::FNodeClassSourceLocation{ TEXT(__FILE__), __LINE__ })
#else
#define UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(NodeType) Frontend::RegisterNode<NodeType>(InModuleInfo)
#endif

		template<typename ArrayType>
		bool RegisterArrayNodes(const FModuleInfo& InModuleInfo)
		{
			using namespace MetasoundArrayNodesPrivate;

			bool bSuccess = true;

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArrayNumSupported)
			{
				using FNumNodeType = typename Metasound::TArrayNumNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FNumNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArrayGetSupported)
			{
				using FGetNodeType = typename Metasound::TArrayGetNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FGetNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArraySetSupported)
			{
				using FSetNodeType = typename Metasound::TArraySetNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FSetNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArraySubsetSupported)
			{
				using FSubsetNodeType = typename Metasound::TArraySubsetNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FSubsetNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArrayConcatSupported)
			{
				using FConcatNodeType = typename Metasound::TArrayConcatNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FConcatNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArrayShuffleSupported)
			{
				using FShuffleNodeType = typename Metasound::TArrayShuffleNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FShuffleNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArrayRandomGetSupported)
			{
				using FRandomGetNodeType = typename Metasound::TArrayRandomGetNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FRandomGetNodeType);
			}

			if constexpr (TArrayNodeSupport<ArrayType>::bIsArrayLastIndexSupported)
			{
				using FLastIndexNodeType = typename Metasound::TArrayLastIndexNode<ArrayType>;
				bSuccess = bSuccess && UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE(FLastIndexNodeType);
			}

			return bSuccess;
		}

#undef UE_METASOUND_PRIVATE_REGISTER_ARRAY_NODE

		UE_INTERNAL
		METASOUNDFRONTEND_API bool UnregisterArrayNodes(const FName& InArrayDataTypeName, const FModuleInfo& InModuleInfo);
	}
}


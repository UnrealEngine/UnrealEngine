// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE
{
	namespace Anim 
	{
		template<class BoneIndexType, typename InAllocator>
		struct TAttributeContainer;
		
		/** Helper struct to wrap and template operate raw memory, lifetime is tied to TAttributeContainer it was retrieved from.
		 * User is responsible for correct typing when retrieving memory using templated type definition. */	
		struct FAttributeReference
		{
			FAttributeReference() = default;
		
			/** Returns typed ptr to memory */
			template <typename Type>
			FORCEINLINE Type* GetPtr()
			{
				return (Type*)StructMemory;
			}

			template<typename Type>
			FORCEINLINE Type& GetRef() { return *GetPtr<Type>(); }

			/** Returns typed const ptr to memory */
			template <typename Type>
			FORCEINLINE const Type* GetPtr() const
			{
				return (const Type*)StructMemory;
			}

			/** Returns typed const reference to memory */
			template<typename Type>
			FORCEINLINE const Type& GetRef() const { return *GetPtr<Type>(); }

		protected:
			FAttributeReference(uint8* InStructMemory)
			{
				StructMemory = InStructMemory;
			}
			
			uint8* StructMemory = nullptr;

			template<class BoneIndexType, typename InAllocator>
			friend struct TAttributeContainer;
		};
	}
}

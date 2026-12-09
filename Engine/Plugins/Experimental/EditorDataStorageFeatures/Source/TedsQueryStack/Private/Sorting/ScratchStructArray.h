// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Misc/NotNull.h"
#include "StructUtils/StructArrayView.h"
#include "UObject/Class.h"

namespace UE::Editor::DataStorage::QueryStack::Sorting
{
	/**
	 * Owns a contiguous array of instances of a struct whose type is only known at runtime, in a single allocation with one
	 * batched construction and one batched destruction.
	 *
	 * The stored struct may not contain object references. Nothing traces this memory for garbage collection, so a UObject only
	 * kept alive by an instance in here would be collected. Store a resolved value such as a name or path instead.
	 */
	class FScratchStructArray
	{
	public:
		FScratchStructArray() = default;
		~FScratchStructArray();

		FScratchStructArray(const FScratchStructArray&) = delete;
		FScratchStructArray& operator=(const FScratchStructArray&) = delete;
		FScratchStructArray(FScratchStructArray&& Other);
		FScratchStructArray& operator=(FScratchStructArray&& Other);

		/** Allocates and constructs Count instances of the provided type. Anything previously stored is destroyed first. */
		void Initialize(TNotNull<const UScriptStruct*> InScriptStruct, int32 InCount);
		/** Destroys all instances and releases the allocation. */
		void Reset();
		/**
		 * Hands the contents to a background task to be destroyed there and leaves this array empty. Destruction walks a pointer to
		 * a separate allocation per element for anything holding a string or a container, which at large row counts costs more than
		 * a frame can absorb, and nothing reads the scratch once the sort that owns it has finished.
		 */
		void ResetAsync();

		bool IsEmpty() const;
		int32 Num() const;
		const UScriptStruct* GetScriptStruct() const;

		void* GetData(int32 Index);
		const void* GetData(int32 Index) const;

		/**
		 * Returns the whole array as a typed view, validating the type once so callers can index without paying for a check per
		 * element. StructType has to be the stored type exactly rather than a base of it, because a view strides by
		 * sizeof(StructType) while the allocation strides by the stored type's size.
		 */
		template<typename StructType>
		TArrayView<StructType> GetTyped();
		template<typename StructType>
		TConstArrayView<StructType> GetTyped() const;

		FStructArrayView GetView();
		FConstStructArrayView GetConstView() const;

	private:
		void CheckIsExactType(const UScriptStruct* RequestedType) const;

		const UScriptStruct* ScriptStruct = nullptr;
		uint8* Data = nullptr;
		int32 Stride = 0;
		int32 Count = 0;
	};

	//
	// Implementations
	//

	template<typename StructType>
	TArrayView<StructType> FScratchStructArray::GetTyped()
	{
		CheckIsExactType(TBaseStructure<StructType>::Get());
		return TArrayView<StructType>(reinterpret_cast<StructType*>(Data), Count);
	}

	template<typename StructType>
	TConstArrayView<StructType> FScratchStructArray::GetTyped() const
	{
		CheckIsExactType(TBaseStructure<StructType>::Get());
		return TConstArrayView<StructType>(reinterpret_cast<const StructType*>(Data), Count);
	}
} // namespace UE::Editor::DataStorage::QueryStack::Sorting

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/NumericLimits.h"
#include "Templates/RefCounting.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FProperty;
class UObject;

// Serialize callstack recording for engine tools that diff saved bytes, e.g. the cook's -diffonly mode
namespace UE::ArchiveStackTrace
{
/** Indent and line break placeholders in FCallstacks text, replace them with the output's own formatting before printing */
extern COREUOBJECT_API const TCHAR* const IndentToken;
extern COREUOBJECT_API const TCHAR* const NewLineToken;

/**
 * Key for the data that is stored per unique callstack by FCallstacks.
 * Each FCallstackAtOffset constructs the key based on c++ callstack and other data from the serialize
 * call. If the key does not already exist, more information is collected and stored under the key.
 */
struct FCallstackKey
{
	UObject* SerializedObject = nullptr;
	FProperty* SerializedProperty = nullptr;
	uint32 CppCallstackHash = MAX_uint32;
	bool operator==(const FCallstackKey& Other) const
	{
		return Other.SerializedObject == SerializedObject &&
			Other.SerializedProperty == SerializedProperty &&
			Other.CppCallstackHash == CppCallstackHash;
	}
	friend uint32 GetTypeHash(const FCallstackKey& Key)
	{
		return HashCombineFastTypes(Key.SerializedObject, Key.SerializedProperty, Key.CppCallstackHash);
	}
};

/**
 * Records which object, property, debug data stack and optionally c++ callstack wrote each byte range of a saving
 * archive. A stack tracing archive calls Add from its Serialize override, and the owner of the archive maps the offsets
 * of byte differences back to the Serialize calls that wrote them.
 */
class FCallstacks
{
public:
	/** Struct to hold the actual Serialize call callstack and any associated data */
	struct FCallstackData : public FRefCountedObject
	{
		/** Full callstack */
		TUniquePtr<ANSICHAR[]> Callstack;
		/** The object being serialized. Not a GC reference, the owner of the FCallstacks keeps it alive while recording. */
		UObject* SerializedObject = nullptr;
		/** The currently serialized property */
		FProperty* SerializedProp = nullptr;
		/** Hash of this->Callstack. */
		uint32 CppCallstackHash = MAX_uint32;

		FCallstackData() = default;
		COREUOBJECT_API FCallstackData(TUniquePtr<ANSICHAR[]>&& InCallstack, uint32 InCppCallstackHash, UObject* InSerializedObject, FProperty* InSerializedProperty);
		FCallstackData(FCallstackData&&) = delete; // FRefCountedObject doesn't allow it
		FCallstackData(const FCallstackData&) = delete;

		FCallstackData& operator=(FCallstackData&&) = delete; // FRefCountedObject doesn't allow it
		FCallstackData& operator=(const FCallstackData&) = delete;

		/** Converts the callstack and associated data to human readable string */
		COREUOBJECT_API FString ToString(const TCHAR* CallstackCutoffText) const;

		/** Clone the callstack data */
		COREUOBJECT_API TRefCountPtr<FCallstackData> Clone() const;
		/** Get the key under which this FCallstackData is stored. */
		COREUOBJECT_API FCallstackKey GetKey() const;
		COREUOBJECT_API FString GetObjectName() const;
		COREUOBJECT_API FString GetPropertyName() const;
		/** Returns the archive debug data stack recorded after the c++ callstack, or an empty string if there is none */
		COREUOBJECT_API FString GetDebugDataStackText() const;
	};

	/** Offset and callstack pair */
	struct FCallstackAtOffset
	{
		/**
		 * Offset of a block written by Serialize call. Equal to SerializeCallOffset unless the block was split by a
		 * separate Serialize call.
		 */
		int64 Offset = -1;
		/**
		 * Length of a block written by Serialize call. Equal to SerializeCallLength unless the block was split by a
		 * separate Serialize call.
		 */
		int64 Length = -1;
		/** The offset written to by the Serialize call. */
		int64 SerializeCallOffset = -1;
		/** The length written by the Serialize call. */
		int64 SerializeCallLength = -1;
		/** Callstack data of the Serialize call, shared by all calls with the same FCallstackKey */
		TRefCountPtr<FCallstackData> Callstack;
		/** Collected inside of a scope that indicates diff should be recorded but logging should be suppressed */
		bool bSuppressLogging = false;
	};

	COREUOBJECT_API FCallstacks();

	/** Returns the number of recorded blocks, see FCallstackAtOffset */
	int32 Num() const
	{
		return CallstackAtOffsetMap.Num();
	}
	COREUOBJECT_API void Reset();

	/** Capture and append the current callstack. */
	COREUOBJECT_API void Add(
		int64 Offset,
		int64 Length,
		UObject* SerializedObject,
		FProperty* SerializedProperty,
		TArrayView<const FName> DebugDataStack,
		bool bIsCollectingCallstacks,
		bool bCollectCurrentCallstack,
		int32 StackIgnoreCount);

	/**
	 * Remove offset->callstack entries reported for a range of offsets. Only removes entries that start within the
	 * range, does not remove entries that start before the range but end in or after it.
	 */
	COREUOBJECT_API void RemoveRange(int64 StartOffset, int64 Length);

	/** Append other offset->callstacks entries and callstacks they refer to. */
	COREUOBJECT_API void Append(const FCallstacks& Other, int64 OtherStartOffset);

	/**
	 * Returns the index of the last block starting at or before Offset, searching from MinOffsetIndex, or INDEX_NONE.
	 * The block need not reach Offset, compare Offset with its Offset + Length.
	 */
	COREUOBJECT_API int32 GetCallstackIndexAtOffset(int64 Offset, int32 MinOffsetIndex = 0, int64* OutOffsetEnd = nullptr) const;

	/** Returns the block at an index returned by GetCallstackIndexAtOffset */
	const FCallstackAtOffset& GetCallstack(int32 CallstackIndex) const
	{
		return CallstackAtOffsetMap[CallstackIndex];
	}

	const TRefCountPtr<FCallstackData>& GetCallstackData(const FCallstackAtOffset& CallstackOffset) const
	{
		return CallstackOffset.Callstack;
	}

	int64 GetEndOffset() const
	{
		return EndOffset;
	}

private:
	/** Adds a unique callstack to UniqueCallstacks map */
	TRefCountPtr<FCallstackData> AddUniqueCallstack(const FCallstackKey& Key);

	/** List of offsets and their respective callstacks */
	TArray<FCallstackAtOffset> CallstackAtOffsetMap;
	/** Contains all unique callstacks for all Serialize calls */
	TMap<FCallstackKey, TRefCountPtr<FCallstackData>> UniqueCallstacks;
	/** Maximum size of the stack trace */
	static constexpr int32 StackTraceSize = 65535;
	/** Buffer for getting the current stack trace */
	TUniquePtr<ANSICHAR[]> StackTrace;
	/** Callstack associated with the previous Serialize call */
	uint32 PreviousCppCallstackHash;
	/**
	 * Optimizes callstack comparison. If false the Cpp callstack has not changed and does not need to be compared when
	 * checking whether the current UniqueCallstackHash has changed.
	 */
	bool bCppCallstackDirty;

	/** Total serialized bytes */
	int64 EndOffset;
};

} // namespace UE::ArchiveStackTrace

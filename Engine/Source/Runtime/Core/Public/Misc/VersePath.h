// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Experimental - DO NOT USE

#include "Containers/Utf8String.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Logging/LogMacros.h"

#include <atomic>

struct FClangKeepDebugInfo;

DECLARE_LOG_CATEGORY_EXTERN(LogVersePathTable, Log, All);

namespace UE::Core
{
/**
 * A weak path handle that does not hold a reference to the path record and may become stale.
 */
struct FWeakVersePath
{
	/**
	 * Returns true unless the path handle is an invalid handle. DOES NOT check to see if the handle is fresh or stale.
	 * To determine if a weak handle is fresh, construct a strong handle and check it for validity.
	 * Example:
	 *   if (FStrongVersePath StrongHandle { WeakHandle }) { Handle is fresh } else { WeakHandle is stale or invalid }
	 */
	[[nodiscard]]
	constexpr bool IsValidHandle() const noexcept
	{
		return Index != InvalidIndex;
	}

	explicit constexpr operator bool() const noexcept
	{
		return IsValidHandle();
	}

	[[nodiscard]]
	friend constexpr bool operator ==(FWeakVersePath, FWeakVersePath) noexcept = default;

	[[nodiscard]]
	friend uint32 GetTypeHash(FWeakVersePath Handle) noexcept
	{
		return HashCombineFast(Handle.Index, Handle.Generation);
	}

	/**
	 * Constructs and returns the string representation of the path.
	 * 
	 * @return An empty string if the path handle is invalid or stale; otherwise, the string representation of the path.
	 */
	[[nodiscard]]
	CORE_API FUtf8String ToString() const;

	/**
	 * Appends the string representation of the path to the provided Builder.
	 * Does nothing if the path handle is invalid or stale.
	 * 
	 * @param Builder: The StringBuilder to which the string representation of the path is appended
	 * @return Builder, the reference to the StringBuilder that was passed in
	 */
	CORE_API FUtf8StringBuilderBase& ToString(FUtf8StringBuilderBase& Builder) const;

	/**
	 * Returns a handle to the parent ("up one level") of the path.
	 * Returns an invalid handle if the path handle is invalid or stale or is a handle to the global root path "/".
	 * 
	 * Examples:
	 *   "/verse.org/A/B" -> "/verse.org/A"
	 *   "/verse.org/A"   -> "/verse.org"
	 *   "/verse.org"     -> "/"
	 *   "/"              -> <invalid handle>
	 */
	[[nodiscard]]
	CORE_API FWeakVersePath GetParent() const;

	/**
	 * Returns a handle to the terminal path element's nested (referenced) path if applicable.
	 * Returns an invalid handle if the path handle is invalid or stale or if the path has no terminal nested (referenced) path.
	 * 
	 * Examples:
	 *   "/example.com/(/verse.org/A:)B" -> "/verse.org/A"
	 *   "/example.com/B"                -> <invalid handle>
	 */
	[[nodiscard]]
	CORE_API FWeakVersePath GetNested() const;

	/**
	 * Returns the identifier for the last element of the path.
	 * Returns an empty string if the path handle is invalid or stale or is a handle to the global root path "/".
	 * 
	 * Examples:
	 *   "/example.com/A/B"              -> "B"
	 *   "/example.com/(/verse.org/A:)B" -> "B"
	 *   "/verse.org"                    -> "verse.org"
	 *   "/"                             -> ""
	 */
	[[nodiscard]]
	CORE_API FUtf8StringView GetElementID() const;

	static constexpr uint32 InvalidIndex = 0x00FF'FFFFu;
	uint32 Index : 24;
	uint32 Generation : 8;
};

inline constexpr FWeakVersePath InvalidVersePathHandle { FWeakVersePath::InvalidIndex };
inline constexpr FWeakVersePath GlobalVersePathRootHandle { 0 }; // "/"

/**
 * The selectable grammar to use when parsing Verse paths
 */
enum class FVersePathGrammar
{
	Minimal,	// A restricted subset grammar for Verse plugin VersePathRoot identifiers
	Full,		// The formal grammar all user-defined paths must conform to
	Permissive,	// A relaxed superset grammar used for compiler-generated paths that users can't define

	MaxEnum		// For bounds checking only; not a valid grammar
};

/*
 * A strong path handle that holds a reference to the path record and cannot become stale except by undefined behavior.
 */
class FStrongVersePath
{
public:
	/**
	 * Constructs an invalid handle.
	 */
	constexpr FStrongVersePath() noexcept = default;

	/**
	 * Constructs a strong path handle by acquiring a reference to the path record indicated by Weak.
	 * Constructs an invalid handle if Weak is invalid or stale.
	 * 
	 * @param Weak: A weak handle to a path
	 */
	CORE_API explicit FStrongVersePath(FWeakVersePath Weak);

	/**
	 * Constructs a handle referencing indicated path.
	 * Constructs an invalid handle unless Path is a valid string representation of a Verse path.
	 * 
	 * @param Path: A UTF-8 string representation of a Verse path
	 */
	CORE_API explicit FStrongVersePath(FUtf8StringView Path, FVersePathGrammar Grammar = FVersePathGrammar::Full);

	/**
	 * Converts Path to UTF-8, then delegates to the FUtf8StringView constructor.
	 * 
	 * @param Path: A wide character string representation of a Verse path
	 * @see FStrongVersePath(FUtf8StringView)
	 */
	CORE_API explicit FStrongVersePath(FWideStringView Path, FVersePathGrammar Grammar = FVersePathGrammar::Full);

	/**
	 * Constructs a handle referencing a direct child path of Parent, with the indicated terminal nested (referenced) path (if
	 * any) and identifier.
	 * Constructs an invalid handle if Parent is an invalid handle, or if Parent or Nested is stale, or if TerminalElement is not a valid identifier,
	 * or if Parent is GlobalVersePathRootHandle and Nested is a valid handle, or if Nested is GlobalVersePathRootHandle.
	 *
	 * Examples:
	 *   FStrongVersePath(GlobalVersePathRootHandle, InvalidVersePathHandle, u8"verse.org") -> "/verse.org"
	 *   FStrongVersePath(FStrongVersePath(u8"/example.com"), FStrongVersePath(u8"/verse.org/A"), u8"B") -> "/example.com/(/verse.org/A:)B"
	 *
	 * @param Parent: A handle to the direct parent of the constructed path.
	 *   Parent may not be an invalid handle; use GlobalVersePathRootHandle as the parent to construct top-level paths, e.g., "/verse.org".
	 * @param Nested: A handle to the nested (referenced) path, if any.
	 *   Nested may be an invalid handle, in which case the resulting path will have no terminal nested (referenced) path.
	 * @param TerminalElement: A string representation of the terminal element identifier.
	 * 
	 * Note, intentionally not exported
	 */
	explicit FStrongVersePath(FWeakVersePath Parent, FWeakVersePath Nested, FUtf8StringView TerminalElement, FVersePathGrammar Grammar = FVersePathGrammar::Full);

	/**
	 * Constructs a strong path handle by acquiring an additional reference to the path referenced by Other.
	 * Constructs an invalid handle if Other is invalid.
	 */
	CORE_API FStrongVersePath(const FStrongVersePath& Other);

	/**
	 * Constructs a strong path handle by assuming control of the reference belonging to Other, if any. Other becomes an invalid handle.
	 * Constructs an invalid handle if Other is invalid.
	 */
	FStrongVersePath(FStrongVersePath&& Other) noexcept
		: Handle(Other.Release())
	{
	}

	/**
	 * Destroys a strong handle by releasing the held path reference, if any.
	 */
	~FStrongVersePath()
	{
		Reset();
	}

	/**
	 * Acquires an additional reference to the path referenced by Other, if any, and releases the previously held reference, if any.
	 */
	CORE_API FStrongVersePath& operator =(const FStrongVersePath& Other);

	/**
	 * Assumes control of the reference belonging to Other, if any, and releases the previously held reference, if any.
	 * Other becomes an invalid handle.
	 */
	FStrongVersePath& operator =(FStrongVersePath&& Other) noexcept
	{
		Reset(Other.Release());
		return *this;
	}

	/**
	 * Returns true unless the path handle is an invalid handle.
	 */
	[[nodiscard]]
	constexpr bool IsValidHandle() const noexcept
	{
		return Handle.IsValidHandle();
	}

	explicit constexpr operator bool() const noexcept
	{
		return IsValidHandle();
	}

	[[nodiscard]]
	friend constexpr bool operator ==(const FStrongVersePath&, const FStrongVersePath&) noexcept = default;

	[[nodiscard]]
	friend uint32 GetTypeHash(const FStrongVersePath& Path) noexcept
	{
		return GetTypeHash(Path.Handle);
	}

	[[nodiscard]]
	constexpr FWeakVersePath ToWeak() const noexcept
	{
		return Handle;
	}
	
	constexpr operator FWeakVersePath() const noexcept
	{
		return ToWeak();
	}

	/**
	 * Releases the held reference, if any, and becomes an invalid handle.
	 */
	void Reset()
	{
		Reset(InvalidVersePathHandle);
	}

	/*
	 * Constructs and returns the string representation of the path.
	 *
	 * @return An empty string if the path handle is invalid; otherwise, the string representation of the path.
	 */
	[[nodiscard]]
	FUtf8String ToString() const
	{
		return Handle.ToString();
	}
	
	/*
	 * Appends the string representation of the path to the provided Builder.
	 * Does nothing if the path handle is invalid.
	 *
	 * @param Builder: The StringBuilder to which the string representation of the path is appended
	 * @return Builder, the reference to the StringBuilder that was passed in
	 */
	FUtf8StringBuilderBase& ToString(FUtf8StringBuilderBase& Builder) const
	{
		return Handle.ToString(Builder);
	}

	/*
	 * Returns a handle to the parent ("up one level") of the path.
	 * Returns an invalid handle if the path handle is invalid or is a handle to the global root path "/".
	 *
	 * Examples:
	 *   "/verse.org/A/B" -> "/verse.org/A"
	 *   "/verse.org/A"   -> "/verse.org"
	 *   "/verse.org"     -> "/"
	 *   "/"              -> <invalid handle>
	 *
	 * Note that the resulting weak handle to the parent will remain fresh at least as long as a strong handle reference to
	 * the child exists. This applies recursively: all weak ancestor handles reachable from a strong descendent handle will
	 * remain fresh at least as long as a strong descendent handle reference exists.
	 */
	[[nodiscard]]
	FWeakVersePath GetParent() const
	{
		return Handle.GetParent();
	}

	/**
	 * Returns a handle to the terminal path element's nested (referenced) path if applicable.
	 * Returns an invalid handle if the path handle is invalid or if the path has no terminal nested (referenced) path.
	 *
	 * Examples:
	 *   "/example.com/(/verse.org/A:)B" -> "/verse.org/A"
	 *   "/example.com/B"                -> <invalid handle>
	 * 
	 * Note that the resulting weak handle to the nested path will remain fresh at least as long as a strong handle reference
	 * to the nesting path exists.
	 */
	[[nodiscard]]
	FWeakVersePath GetNested() const
	{
		return Handle.GetNested();
	}

	/**
	 * Returns the identifier for the last element of the path.
	 * Returns an empty string if the path handle is invalid or is a handle to the global root path "/".
	 *
	 * Examples:
	 *   "/example.com/A/B"              -> "B"
	 *   "/example.com/(/verse.org/A:)B" -> "B"
	 *   "/verse.org"                    -> "verse.org"
	 *   "/"                             -> ""
	 * 
	 * Note that the returned string view will remain valid, i.e., the underlying storage will remain live, at least as
	 * long as a strong handle reference to the path exists.
	 */
	[[nodiscard]]
	FUtf8StringView GetElementID() const
	{
		return Handle.GetElementID();
	}

	// For internal use only
	struct FInternal;
	explicit FStrongVersePath(FInternal, FWeakVersePath Handle);

private:
	constexpr FWeakVersePath Release() noexcept
	{
		FWeakVersePath Tmp = Handle;
		Handle = InvalidVersePathHandle;
		return Tmp;
	}

	CORE_API void Reset(FWeakVersePath H);

	FWeakVersePath Handle = InvalidVersePathHandle;
};

namespace Private
{
/**
 * A record in the global Verse path table. This must live in the header so its layout is available 
 * to the FWeakVersePath/FStrongVersePath natvis visualizers. Internal implementation detail: do not use it directly.
 */
struct FPathRecord
{
	struct RelaxedAtomicUint : std::atomic<uint32>
	{
		using std::atomic<uint32>::atomic;

		RelaxedAtomicUint(const RelaxedAtomicUint& Other)
			: std::atomic<uint32> { Other.load(std::memory_order_relaxed) }
		{
		}

		RelaxedAtomicUint& operator =(const RelaxedAtomicUint& Other)
		{
			this->store(Other.load(std::memory_order_relaxed));
			return *this;
		}
	};

	FWeakVersePath Handle = InvalidVersePathHandle;
	RelaxedAtomicUint RefCount { 0 };
	uint32 Hash = 0;
	int32 Length = 0;
	FWeakVersePath Parent = InvalidVersePathHandle;
	FWeakVersePath Nested = InvalidVersePathHandle;
	const FUtf8String* TerminalElement = nullptr;
};

/**
 * Keeps FPathRecord's layout in every module's debuginfo so the natvis visualizers resolve outside of Core.
 * One instance is constructed per module through UE_VISUALIZERS_HELPERS
 */
struct FVersePathTableDebugVisualizer
{
	CORE_API FVersePathTableDebugVisualizer(FClangKeepDebugInfo);

	// Page size of the table's TPagedArray<FPathRecord>
	static constexpr uint32 PageSizeInBytes = 16384;
	static constexpr uint32 RecordsPerPage = PageSizeInBytes / sizeof(FPathRecord);

	// Forces FPathRecord's layout into this type
	FPathRecord KeepRecordDebugInfo;
};
} // namespace Private
}

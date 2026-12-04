// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	EngineShowFlags.h: Show Flag Definitions.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "RenderSceneDefines.h"
#include "Misc/Launder.h"

#include <atomic>

/** for FShowFlagData, order is not important, adding new elements requires updating some editor code */
enum EShowFlagGroup
{
	SFG_Normal,				// currently one level higher in the hierarchy the the other groups
	SFG_Advanced,
	SFG_PostProcess,
	SFG_CollisionModes,
	SFG_Developer,
	SFG_Visualize,
	SFG_LightTypes,
	SFG_LightingComponents,
	SFG_LightingFeatures,
	SFG_Lumen,
	SFG_MegaLights,
	SFG_Nanite,
	SFG_Hidden,
	SFG_Transient, // Hidden, and don't serialize it
	SFG_Custom,
	SFG_Max
};

/** To customize the EngineShowFlags constructor */
enum EShowFlagInitMode
{
	ESFIM_Game,
	ESFIM_Editor,
	ESFIM_VREditing,
	ESFIM_All0
};

#if (UE_BUILD_SHIPPING && !WITH_EDITOR)
	#define UE_BUILD_OPTIMIZED_SHOWFLAGS 1
#else // (UE_BUILD_SHIPPING && !WITH_EDITOR)
	#define UE_BUILD_OPTIMIZED_SHOWFLAGS 0
#endif // (UE_BUILD_SHIPPING && !WITH_EDITOR)

enum class EShowFlagInitModes : uint8
{
	None = 0,
	Game = 1 << ESFIM_Game,
	Editor = 1 << ESFIM_Editor,
	VREditing = 1 << ESFIM_VREditing,
	All = Game | Editor | VREditing,
};
ENUM_CLASS_FLAGS(EShowFlagInitModes)

// Each value turns the flag Off or On when the FEngineShowFlags preset function with corresponding name runs
enum class EShowFlagPresetModes : uint8
{
	None = 0,
	OffWithDisableAdvancedFeatures = 1 << 0,
	OnWithEnableAdvancedFeatures = 1 << 1,
	OffWithDisableFeaturesForUnlit = 1 << 2,

	AdvancedFeature = OffWithDisableAdvancedFeatures | OnWithEnableAdvancedFeatures,
};
ENUM_CLASS_FLAGS(EShowFlagPresetModes)

struct FModularShowFlagEntry
{
	const TCHAR* Member = nullptr;
	FText DisplayName;
	void (*Set)(uint8* Storage, bool bValue) = nullptr; // Called only while the flag registers. Null for a flag fixed in this build
	bool bFixedValue = false;
	EShowFlagInitModes DefaultOn = EShowFlagInitModes::All;
	EShowFlagGroup Group = SFG_Max; // SFG_Max uses the group passed to UE_IMPLEMENT_MODULAR_SHOW_FLAGS
	EShowFlagPresetModes PresetModes = EShowFlagPresetModes::None;
};

// A module lists the show flags it owns in a macro and declares their struct in one of its headers:
//
//   #define MY_FEATURE_SHOW_FLAGS(Flag, FixedFlag)
//       Flag(Debug, NSLOCTEXT("MyFeature", "MyFeatureDebugSF", "Debug"), .DefaultOn = EShowFlagInitModes::Editor)
//       FixedFlag(1, Bounds, NSLOCTEXT("MyFeature", "MyFeatureBoundsSF", "Bounds"), .Group = SFG_Advanced, .PresetModes = EShowFlagPresetModes::AdvancedFeature)
//
//   UE_DECLARE_MODULAR_SHOW_FLAGS(FMyFeatureShowFlags, MY_FEATURE_SHOW_FLAGS)
//
// It registers them in one of its .cpp files:
//
//   UE_IMPLEMENT_MODULAR_SHOW_FLAGS(FMyFeatureShowFlags, MyFeature, SFG_Developer, MY_FEATURE_SHOW_FLAGS)
//
// When only one .cpp uses the flags, UE_DEFINE_MODULAR_SHOW_FLAGS(FMyFeatureShowFlags, MyFeature, SFG_Developer, MY_FEATURE_SHOW_FLAGS) does both there.
//
// This registers the MyFeatureDebug and MyFeatureBounds show flags. Read them with EngineShowFlags.As<FMyFeatureShowFlags>().Debug
// and write them through AsMutable. A member named Enabled is the main switch and registers as the bare prefix, MyFeature.
// FixedFlag(Value, ...) is always Value in optimized Shipping builds, like SHOWFLAG_FIXED_IN_SHIPPING. Other builds take its default from DefaultOn.
// After the display name, an entry can set the FModularShowFlagEntry fields from DefaultOn onwards, in declaration order.
// PresetModes says which preset functions, such as FEngineShowFlags::DisableAdvancedFeatures, turn the flag off or on.
// A preset changes the flags registered when it runs. A flag that registers later keeps its default.
// Pass the module's API macro to use the flags from other modules: UE_DECLARE_MODULAR_SHOW_FLAGS(FMyFeatureShowFlags, MY_FEATURE_SHOW_FLAGS, MYMODULE_API)
// Declare each flag in the lowest module that reads or writes it, Engine included.
// Code that can't include the flag's header looks it up by name with FShowFlagByName
#if PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
	#define SHOWFLAG_MODULAR_MEMBER(a, ...) uint8 a : 1; void Set##a(bool bVal) { a = bVal ? 1 : 0; }
#else // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
	#define SHOWFLAG_MODULAR_MEMBER(a, ...) bool a; void Set##a(bool bVal) { a = bVal; }
#endif // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD

// Define FModularFlagsType as the flags struct before using this macro
#define SHOWFLAG_MODULAR_ENTRY(a, InDisplayName, ...) \
	{ .Member = TEXT(#a), .DisplayName = InDisplayName, .Set = [](uint8* Storage, bool bValue) { UE_LAUNDER(reinterpret_cast<FModularFlagsType*>(Storage))->Set##a(bValue); }, __VA_ARGS__ },

#if UE_BUILD_OPTIMIZED_SHOWFLAGS
	#define SHOWFLAG_MODULAR_FIXED_MEMBER(v, a, ...) static constexpr bool a = v; void Set##a(bool bVal) {}
	#define SHOWFLAG_MODULAR_FIXED_ENTRY(v, a, InDisplayName, ...) { .Member = TEXT(#a), .DisplayName = InDisplayName, .bFixedValue = v, __VA_ARGS__ },
#else // UE_BUILD_OPTIMIZED_SHOWFLAGS
	#define SHOWFLAG_MODULAR_FIXED_MEMBER(v, a, ...) SHOWFLAG_MODULAR_MEMBER(a)
	#define SHOWFLAG_MODULAR_FIXED_ENTRY(v, a, ...) SHOWFLAG_MODULAR_ENTRY(a, __VA_ARGS__)
#endif // UE_BUILD_OPTIMIZED_SHOWFLAGS

#define SHOWFLAG_MODULAR_INDEX(a, ...) a,
#define SHOWFLAG_MODULAR_FIXED_INDEX(v, a, ...) a,

// IndexOf(EIndex::Member) is the flag's index for GetSingleFlag and SetSingleFlag
#define UE_DECLARE_MODULAR_SHOW_FLAGS(Type, List, ...) \
	struct Type \
	{ \
		List(SHOWFLAG_MODULAR_MEMBER, SHOWFLAG_MODULAR_FIXED_MEMBER) \
		enum class EIndex : uint32 { List(SHOWFLAG_MODULAR_INDEX, SHOWFLAG_MODULAR_FIXED_INDEX) }; \
		static FEngineShowFlags::EShowFlag IndexOf(EIndex Index) \
		{ \
			checkfSlow(FirstFlagIndex != MAX_uint32, TEXT("%s::IndexOf was called before the flags were registered."), TEXT(#Type)); \
			return FEngineShowFlags::EShowFlag(FirstFlagIndex + (uint32)Index); \
		} \
		static __VA_ARGS__ uint32 StorageOffset; \
		static __VA_ARGS__ uint32 FirstFlagIndex; \
	};

// Start StorageOffset invalid so Debug builds catch reads before the flags register
#define UE_IMPLEMENT_MODULAR_SHOW_FLAGS(Type, NamePrefix, Group, List) \
	uint32 Type::StorageOffset = MAX_uint32; \
	uint32 Type::FirstFlagIndex = MAX_uint32; \
	namespace Type##Registration \
	{ \
		using FModularFlagsType = Type; \
		static const FModularShowFlagEntry Entries[] = { List(SHOWFLAG_MODULAR_ENTRY, SHOWFLAG_MODULAR_FIXED_ENTRY) }; \
		[[maybe_unused]] static const bool bRegistered = (FEngineShowFlags::RegisterModularShowFlags<Type>(TEXT(#NamePrefix), Group, Entries), true); \
	}

#define UE_DEFINE_MODULAR_SHOW_FLAGS(Type, NamePrefix, Group, List) \
	UE_DECLARE_MODULAR_SHOW_FLAGS(Type, List) \
	UE_IMPLEMENT_MODULAR_SHOW_FLAGS(Type, NamePrefix, Group, List)

/**
 * ShowFlags are a set of bits (some are fixed in SHIPPING) that are stored in the ViewFamily.
 * They can be used by the artist/designer/developer to debug/profile parts of the rendering.
 * Some ShowFlags are used to customize the rendering e.g. by the SceneCaptureActor, those should not be locked in shipping and not used in inner loops (for performance)
 * They should not be used for scalability (as some might be compiled out for SHIPPING), there we use console variables.
 * ViewModes are on a higher level, they can manipulate show flags before they get used.
 */
struct FEngineShowFlags
{
	// ---------------------------------------------------------
	// Define the showflags.
	// A show flag is either an uint32:1 or static const bool (if optimized out according to UE_BUILD_OPTIMIZED_SHOWFLAGS)

#if PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) uint32 a : 1; void Set##a(bool bVal){ a = bVal ? 1:0; }
#else // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
	// broken bit field compilers will render the background black
	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) bool a; void Set##a(bool bVal){ a = bVal; }
#endif // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD

	#if UE_BUILD_OPTIMIZED_SHOWFLAGS
		#if PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
			#define SHOWFLAG_FIXED_IN_SHIPPING(v,a,...)  uint32 _padding_##a : 1; static const bool a = v; void Set##a(bool bVal){}
		#else // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
			#define SHOWFLAG_FIXED_IN_SHIPPING(v,a,...)  bool _padding_##a; static const bool a = v; void Set##a(bool bVal){}
		#endif // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
	#else // UE_BUILD_OPTIMIZED_SHOWFLAGS
		#define SHOWFLAG_FIXED_IN_SHIPPING(v,a,b,c) SHOWFLAG_ALWAYS_ACCESSIBLE(a,b,c)
	#endif // UE_BUILD_OPTIMIZED_SHOWFLAGS

	#include "ShowFlagsValues.inl"

	// ---------------------------------------------------------
	// Define an enum for all of the show flags.
	// Useful for matching against indices.
	#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) SF_##a,
	enum EShowFlag : int32
	{
		#include "ShowFlagsValues.inl"
		SF_FirstCustom, 
	};

	// Modular show flags get indices from here on. All custom flags share the 4096 indices below it
	static constexpr uint32 SF_FirstModularFlag = SF_FirstCustom + 4096;

	// A modular flag struct takes one byte per 8 flags, or one per flag where its members are bools. Registering more than fits
	// is a fatal error. Use TCustomShowFlag for a module whose number of flags isn't known up front
	static constexpr uint32 ModularFlagStorageBytes = PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD ? 256 : 512;

	// ---------------------------------------------------------

	// Strong type for custom show flag indices starting from 0 to make interface clearer
	enum class ECustomShowFlag : uint32
	{
		First = 0, // ECustomShowFlag + SF_FirstCustom -> EShowFlag

		None = 0xFFFFFFFF,
	};
	
	// NOTE: that the offset of this variable is used mark the end of the variables defined by ShowFlagsValues.inl, no other variables should be added before it.
	TBitArray<> CustomShowFlags;

	// Delegate fired when a new custom or modular show flag is registered or re-registered so other systems can iterate all show flags and update any related data
	static RENDERSCENE_API FSimpleMulticastDelegate OnCustomShowFlagRegistered;

	/** Retrieve the localized display name for a named show flag */
	static RENDERSCENE_API bool FindShowFlagDisplayName(const FString& InName, FText& OutText);

	/** this function defines the grouping in the editor. If a flag is not defined here it's assumed to be a postprocess flag */
	static RENDERSCENE_API EShowFlagGroup FindShowFlagGroup(const TCHAR* Name);

	/** this constructor defines the default view settings */
	FEngineShowFlags(EShowFlagInitMode InitMode)
	{
		Init(InitMode);
	}

	/** DO NOT USE. This constructor is for internal usage only for hot-reload purposes. */
	FEngineShowFlags()
	{
		EnsureRetrievingVTablePtrDuringCtor(TEXT("FEngineShowFlags()"));
		Init(ESFIM_Game);
	}

	static RENDERSCENE_API bool CanBeToggledInEditor(const TCHAR* Name);

	// for rendering thumbnails, cascade, material editor, static mesh editor
	// keeps bloom as material properties with HDR can be better perceived
	RENDERSCENE_API void DisableAdvancedFeatures();

	RENDERSCENE_API void EnableAdvancedFeatures();

	// Features that make sense to disable together for unlit rendering (custom render passes or unlit scene captures)
	RENDERSCENE_API void DisableFeaturesForUnlit(bool bAllowAtmosphere = false);

	bool IsVisualizeCalibrationEnabled() const
	{
		return (VisualizeCalibrationColor || VisualizeCalibrationGrayscale || VisualizeCalibrationCustom);
	}

	// ---------------------------------------------------------
	// The following methods are there for serialization, localization and in general to iterate and manipulate flags.
	// ---------------------------------------------------------
	
	/**
	 * O(1)
	 * @param bSet true:set the flag, false:clear the flag
	 */
	RENDERSCENE_API void SetSingleFlag(uint32 Index, bool bSet);

	/**
	 * O(1)
	 * @param Index you can get the index from FindIndexByName() or IterateAllFlags()
	 */
	RENDERSCENE_API bool GetSingleFlag(uint32 Index) const;

	/**
	 * Returns the show flags a module registered, as in As<FMyFeatureShowFlags>().Debug.
	 * For flags that registered after this instance was made, As() reads shared defaults until AsMutable() copies them in.
	 * Don't keep a reference from As() across an AsMutable() call on this instance
	 */
	template<typename TModularFlags>
	const TModularFlags& As() const
	{
		return *UE_LAUNDER(reinterpret_cast<const TModularFlags*>(GetModularFlagBytes(TModularFlags::StorageOffset)));
	}

	template<typename TModularFlags>
	TModularFlags& AsMutable()
	{
		return *UE_LAUNDER(reinterpret_cast<TModularFlags*>(GetMutableModularFlagBytes(TModularFlags::StorageOffset)));
	}

	/**
	 * O(1)
	 * Check if a CVar is forcing a particular flag on / off
	 * @param Index you can get the index from FindIndexByName() or IterateAllFlags()
	 * @return true if CVars are forcing flag on / off, false otherwise
	 */
	static RENDERSCENE_API bool IsForceFlagSet(uint32 Index);

	/**
	 * not optimized for speed, good for serialization and debugging
	 * @return e.g. TEXT("PostProcessingTonemapper=0,AmbientCubemap=1")
	 */
	RENDERSCENE_API FString ToString() const;

	/**
	 * More powerful than SetSingleFlag() as it allows to set/clear multiple flags
	 * not optimized but doesn't have to be
	 * Tolerates whitespace and user error, as user might manipulate the data
	 * @param In e.g. TEXT("PostProcessing,PostProcessingTonemapper=0,AmbientCubemap=1")
	 * @return true:success, false:parse error detected
	 */
	RENDERSCENE_API bool SetFromString(const TCHAR* In);
	
	/**
	 * @param Name e.g. TEXT("EyeAdaptation")
	 * @param CommaSeparatedNames leave 0 for normal purpose, is used internally for the grouping feature
	 * @return -1 if not found
	 */
	RENDERSCENE_API static int32 FindIndexByName(const TCHAR* Name, const TCHAR *CommaSeparatedNames = 0);
	
	/**
	 * @param Name e.g. TEXT("EyeAdaptation")
	 * @param CommaSeparatedNames leave 0 for normal purpose, is used internally for the grouping feature
	 * @return success
	 */
	static inline bool IsNameThere(const TCHAR* Name, const TCHAR *CommaSeparatedNames)
	{
		return FindIndexByName(Name, CommaSeparatedNames) != -1;
	}

	/**
	 * @param InIndex can be from FindIndexByName() or IterateAllFlags()
	 * @return empty string if not found, otherwise name of the flag e.g. FString("PostProcessing")
	 */
	RENDERSCENE_API static FString FindNameByIndex(uint32 InIndex);
	
	/**
	 * Allows to iterate through all flags (if you want to change or read the actual flag settings you need to pass in your own instance of FEngineShowFlags).
	 * Use this function instead of writing your own parser.
	 * implement a class with
	 *    bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
	 * which should return true to parse further
	 * 
	 */
	template <class T> static void IterateAllFlags(T& Sink)
	{
		#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,...) if( !Sink.OnEngineShowFlag((uint32)SF_##a, TEXT(UE_STRINGIZE(a))) ) { return; }
		#include "ShowFlagsValues.inl"

		// Sinks get modular show flags with the engine flags, before any custom flag
		if (!IterateModularFlags([&](uint32 Index, const FString& Name) { return Sink.OnEngineShowFlag(Index, Name); }))
		{
			return;
		}

		IterateCustomFlags([&](uint32 Index, const FString& Name) { return Sink.OnCustomShowFlag(Index, Name); });
	}

	// Used by TCustomShowFlag to register a show flag from another module 
	static RENDERSCENE_API ECustomShowFlag RegisterCustomShowFlag(const TCHAR* Name, bool DefaultEnabled, EShowFlagGroup Group, FText DisplayName);

	// Registers a module's show flags for the lifetime of the process
	template<typename TModularFlags>
	static void RegisterModularShowFlags(const TCHAR* NamePrefix, EShowFlagGroup Group, TConstArrayView<FModularShowFlagEntry> Entries)
	{
		static_assert(sizeof(TModularFlags) <= ModularFlagStorageBytes, "Modular show flags must fit in FEngineShowFlags::ModularFlagStorageBytes.");
		static_assert(alignof(TModularFlags) == 1, "Modular show flags are packed byte by byte into ModularFlagStorage.");
		static_assert(std::is_trivially_copyable_v<TModularFlags>, "Modular show flags are copied with FEngineShowFlags as bytes.");

		RegisterModularShowFlags(sizeof(TModularFlags), NamePrefix, Group, Entries, TModularFlags::StorageOffset, TModularFlags::FirstFlagIndex);
	}

	// Iterate all registered custom show flags
	static RENDERSCENE_API void IterateCustomFlags(TFunctionRef<bool(uint32, const FString&)> Functor);

	// Iterate all registered modular show flags. Returns false if Functor stopped the iteration
	static RENDERSCENE_API bool IterateModularFlags(TFunctionRef<bool(uint32, const FString&)> Functor);

	// Modular show flags have the indices SF_FirstModularFlag to SF_FirstModularFlag + GetNumModularFlags() - 1. Safe on any thread
	static RENDERSCENE_API uint32 GetNumModularFlags();

	// Registers the ShowFlag.* cvars of the engine show flags. Custom show flags register theirs in RegisterCustomShowFlag
	static RENDERSCENE_API void RegisterForceFlagConsoleVariables();

	// Applies the ShowFlag.* cvars that force flags on or off
	RENDERSCENE_API void ApplyForcedFlags();

private:
	/** Initializes the struct. */
	RENDERSCENE_API void Init(EShowFlagInitMode InitMode);

	// Set default values for custom flags on this FEngineShowFlags instance
	void InitCustomShowFlags(EShowFlagInitMode InitMode);

	// If new custom show flags have been registered, add new default entries to CustomShowFlags
	void UpdateNewCustomShowFlags();

	static RENDERSCENE_API void RegisterModularShowFlags(uint32 Size, const TCHAR* NamePrefix, EShowFlagGroup Group, TConstArrayView<FModularShowFlagEntry> Entries, uint32& OutStorageOffset, uint32& OutFirstFlagIndex);

	// Modular show flag defaults by init mode. A table rather than a function lets reads of fixed modular show flags compile away
	static RENDERSCENE_API uint8 ModularFlagDefaults[ESFIM_All0 + 1][ModularFlagStorageBytes];

	const uint8* GetModularFlagDefaults() const
	{
		return ModularFlagDefaults[InstanceInitMode];
	}

	void InitModularShowFlags(EShowFlagInitMode InInitMode);

	// Copies the defaults of modular show flags registered after Init into ModularFlagStorage
	RENDERSCENE_API void UpdateNewModularShowFlags();

	void ApplyPresetToModularFlags(EShowFlagPresetModes PresetModes);

	bool GetModularFlag(uint32 Index) const;
	void SetModularFlag(uint32 Index, bool bValue);

	const uint8* GetModularFlagBytes(uint32 StorageOffset) const
	{
		checkfSlow(StorageOffset < ModularFlagStorageBytes, TEXT("Modular show flag offset %u is past ModularFlagStorage. Were the flags registered?"), StorageOffset);

		return (StorageOffset < NumInitializedModularFlagBytes ? ModularFlagStorage : GetModularFlagDefaults()) + StorageOffset;
	}

	uint8* GetMutableModularFlagBytes(uint32 StorageOffset)
	{
		checkfSlow(StorageOffset < ModularFlagStorageBytes, TEXT("Modular show flag offset %u is past ModularFlagStorage. Were the flags registered?"), StorageOffset);

		if (StorageOffset >= NumInitializedModularFlagBytes)
		{
			UpdateNewModularShowFlags();
		}

		return ModularFlagStorage + StorageOffset;
	}

	// Keep these after CustomShowFlags so the force masks in ApplyForcedFlags don't cover them.
	// NumInitializedModularFlagBytes comes first so a read of a modular show flag starts on the cache line it checks
	uint16 NumInitializedModularFlagBytes;
	uint8 InstanceInitMode; // Flags that register late take the defaults of this EShowFlagInitMode
	uint8 ModularFlagStorage[ModularFlagStorageBytes];

	static_assert(ModularFlagStorageBytes <= MAX_uint16, "NumInitializedModularFlagBytes is a uint16.");
};

/**
 * A show flag found by name, for code that can't include the module that owns it. It looks the name up on first use,
 * and again after more flags register. A flag whose owner hasn't registered it reads false and ignores writes.
 */
class FShowFlagByName
{
public:
	explicit constexpr FShowFlagByName(const TCHAR* InName) : Name(InName) {}

	RENDERSCENE_API int32 GetIndex() const;

	bool Get(const FEngineShowFlags& Flags) const
	{
		const int32 Index = GetIndex();

		return Index != INDEX_NONE && Flags.GetSingleFlag((uint32)Index);
	}

	void Set(FEngineShowFlags& Flags, bool bValue) const
	{
		const int32 Index = GetIndex();

		if (Index != INDEX_NONE)
		{
			Flags.SetSingleFlag((uint32)Index, bValue);
		}
	}

private:
	const TCHAR* Name;
	mutable std::atomic<int32> ResolvedIndex{INDEX_NONE};
	mutable std::atomic<uint32> ResolvedRegistrationCount{MAX_uint32};
};

// Enum to control behavior of custom show flags in shipping builds
enum class EShowFlagShippingValue
{
	Dynamic,		// Allow flag to be changed dynamically
	ForceEnabled,	// Always enabled in shipping builds
	ForceDisabled,	// Always disabled in shipping builds
};

// Statically register a custom show flag to control rendering - use TCustomShowFlag::IsEnabled to get current state for a given view.
template<EShowFlagShippingValue ShippingValue = EShowFlagShippingValue::Dynamic>
struct TCustomShowFlag
{
	TCustomShowFlag(const TCHAR* Name, bool DefaultEnabled, EShowFlagGroup Group = SFG_Custom, FText DisplayName = {})
	{
#if UE_BUILD_SHIPPING
		if constexpr (ShippingValue == EShowFlagShippingValue::Dynamic)
#endif // UE_BUILD_SHIPPING
		{
			FlagIndex = FEngineShowFlags::RegisterCustomShowFlag(Name, DefaultEnabled, Group, DisplayName);
		}
	}

	bool IsEnabled(const FEngineShowFlags& ShowFlags)
	{
#if UE_BUILD_SHIPPING
		if constexpr (ShippingValue == EShowFlagShippingValue::ForceDisabled)
		{
			return false;
		}
		else if constexpr (ShippingValue == EShowFlagShippingValue::ForceEnabled)
		{
			return true;
		}
		else
#endif // UE_BUILD_SHIPPING
		{
			if (FlagIndex == FEngineShowFlags::ECustomShowFlag::None)
			{
				return false;
			}
			else
			{
				return ShowFlags.GetSingleFlag((uint32)FlagIndex + FEngineShowFlags::SF_FirstCustom);
			}
		}
	}

	bool SetEnabled(FEngineShowFlags& ShowFlags, bool bSet)
	{
#if UE_BUILD_SHIPPING
		if constexpr (ShippingValue == EShowFlagShippingValue::ForceDisabled ||
			ShippingValue == EShowFlagShippingValue::ForceEnabled)
		{
			return false;
		}
		else
#endif // UE_BUILD_SHIPPING
		{
			if (FlagIndex == FEngineShowFlags::ECustomShowFlag::None)
			{
				return false;
			}
			else
			{
				ShowFlags.SetSingleFlag((uint32)FlagIndex + FEngineShowFlags::SF_FirstCustom, bSet);
				return true;
			}
		}
	}

private:
	FEngineShowFlags::ECustomShowFlag FlagIndex = FEngineShowFlags::ECustomShowFlag::None;
};

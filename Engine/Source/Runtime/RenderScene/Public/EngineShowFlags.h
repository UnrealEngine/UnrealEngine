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

struct FModularShowFlagEntry
{
	const TCHAR* Member = nullptr;
	FText DisplayName;
	void (*Set)(uint8* Storage, bool bValue) = nullptr; // Called only while the flag registers. Null for a flag fixed in this build
	bool bFixedValue = false;
	EShowFlagInitModes DefaultOn = EShowFlagInitModes::All;
	EShowFlagGroup Group = SFG_Max; // SFG_Max uses the group passed to UE_IMPLEMENT_MODULAR_SHOW_FLAGS
};

// A module lists the show flags it owns in a macro and declares their struct in one of its headers:
//
//   #define MY_FEATURE_SHOW_FLAGS(Flag, FixedFlag)
//       Flag(Debug, NSLOCTEXT("MyFeature", "MyFeatureDebugSF", "Debug"), .DefaultOn = EShowFlagInitModes::Editor)
//       FixedFlag(1, Bounds, NSLOCTEXT("MyFeature", "MyFeatureBoundsSF", "Bounds"), .Group = SFG_Advanced)
//
//   UE_DECLARE_MODULAR_SHOW_FLAGS(FMyFeatureShowFlags, MY_FEATURE_SHOW_FLAGS)
//
// It registers them in one of its .cpp files:
//
//   UE_IMPLEMENT_MODULAR_SHOW_FLAGS(FMyFeatureShowFlags, MyFeature, SFG_Developer, MY_FEATURE_SHOW_FLAGS)
//
// This registers the MyFeatureDebug and MyFeatureBounds show flags. Read them with EngineShowFlags.As<FMyFeatureShowFlags>().Debug
// and write them through AsMutable. A member named Enabled is the main switch and registers as the bare prefix, MyFeature.
// FixedFlag(Value, ...) is always Value in optimized Shipping builds, like SHOWFLAG_FIXED_IN_SHIPPING. Other builds take its default from DefaultOn.
// After the display name, an entry can set the FModularShowFlagEntry fields from DefaultOn onwards, in declaration order.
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

#define UE_DECLARE_MODULAR_SHOW_FLAGS(Type, List, ...) \
	struct Type \
	{ \
		List(SHOWFLAG_MODULAR_MEMBER, SHOWFLAG_MODULAR_FIXED_MEMBER) \
		static __VA_ARGS__ uint32 StorageOffset; \
	};

// Start StorageOffset invalid so Debug builds catch reads before the flags register
#define UE_IMPLEMENT_MODULAR_SHOW_FLAGS(Type, NamePrefix, Group, List) \
	uint32 Type::StorageOffset = MAX_uint32; \
	namespace Type##Registration \
	{ \
		using FModularFlagsType = Type; \
		static const FModularShowFlagEntry Entries[] = { List(SHOWFLAG_MODULAR_ENTRY, SHOWFLAG_MODULAR_FIXED_ENTRY) }; \
		[[maybe_unused]] static const bool bRegistered = (FEngineShowFlags::RegisterModularShowFlags<Type>(TEXT(#NamePrefix), Group, Entries), true); \
	}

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
	static bool FindShowFlagDisplayName(const FString& InName, FText& OutText)
	{
		static TMap< FString, FText > LocNames;

		if (LocNames.Num() == 0)
		{
			#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,b,c) LocNames.Add( TEXT(UE_STRINGIZE(a)), c);
			#define SHOWFLAG_FIXED_IN_SHIPPING(v,a,b,c) LocNames.Add( TEXT(UE_STRINGIZE(a)), c);
			#include "ShowFlagsValues.inl"

			// Additional strings that don't correspond to a showflag variable:
			LocNames.Add(TEXT("BlockingVolume"), NSLOCTEXT("UnrealEd", "BlockingVolumeSF", "Blocking"));
			LocNames.Add(TEXT("CullDistanceVolume"), NSLOCTEXT("UnrealEd", "CullDistanceVolumeSF", "Cull Distance"));
			LocNames.Add(TEXT("LevelStreamingVolume"), NSLOCTEXT("UnrealEd", "LevelStreamingVolumeSF", "Level Streaming"));
			LocNames.Add(TEXT("LightmassCharacterIndirectDetailVolume"), NSLOCTEXT("UnrealEd", "LightmassCharacterIndirectDetailVolumeSF", "Lightmass Character Indirect Detail"));
			LocNames.Add(TEXT("LightmassImportanceVolume"), NSLOCTEXT("UnrealEd", "LightmassImportanceVolumeSF", "Lightmass Importance"));
			LocNames.Add(TEXT("MassiveLODOverrideVolume"), NSLOCTEXT("UnrealEd", "MassiveLODOverrideVolumeSF", "Massive LOD Override"));
			LocNames.Add(TEXT("NavMeshBoundsVolume"), NSLOCTEXT("UnrealEd", "NavMeshBoundsVolumeSF", "NavMesh Bounds"));
			LocNames.Add(TEXT("NavModifierVolume"), NSLOCTEXT("UnrealEd", "NavModifierVolumeSF", "Nav Modifier"));
			LocNames.Add(TEXT("PainCausingVolume"), NSLOCTEXT("UnrealEd", "PainCausingVolumeSF", "Pain Causing"));
			LocNames.Add(TEXT("PhysicsVolume"), NSLOCTEXT("UnrealEd", "PhysicsVolumeSF", "Physics"));
			LocNames.Add(TEXT("PostProcessVolume"), NSLOCTEXT("UnrealEd", "PostProcessVolumeSF", "Post Process"));
			LocNames.Add(TEXT("PrecomputedVisibilityOverrideVolume"), NSLOCTEXT("UnrealEd", "PrecomputedVisibilityOverrideVolumeSF", "Precomputed Visibility Override"));
			LocNames.Add(TEXT("PrecomputedVisibilityVolume"), NSLOCTEXT("UnrealEd", "PrecomputedVisibilityVolumeSF", "Precomputed Visibility"));
			LocNames.Add(TEXT("AudioVolume"), NSLOCTEXT("UnrealEd", "AudioVolumeSF", "Audio"));
			LocNames.Add(TEXT("TriggerVolume"), NSLOCTEXT("UnrealEd", "TriggerVolumeSF", "Trigger"));
			LocNames.Add(TEXT("CameraBlockingVolume"), NSLOCTEXT("UnrealEd", "CameraBlockingVolumeSF", "Camera Blocking"));
			LocNames.Add(TEXT("HierarchicalLODVolume"), NSLOCTEXT("UnrealEd", "HierarchicalLODVolumeSF", "Hierarchical LOD"));
			LocNames.Add(TEXT("KillZVolume"), NSLOCTEXT("UnrealEd", "KillZVolumeSF", "Kill Z"));
			LocNames.Add(TEXT("MeshMergeCullingVolume"), NSLOCTEXT("UnrealEd", "MeshMergeCullingVolumeSF", "Mesh Merge Culling"));
			LocNames.Add(TEXT("VolumetricLightmapDensityVolume"), NSLOCTEXT("UnrealEd", "VolumetricLightmapDensityVolumeSF", "Volumetric Lightmap Density"));
			LocNames.Add(TEXT("VisualizeAO"), NSLOCTEXT("UnrealEd", "VisualizeAOSF", "Ambient Occlusion"));
		}

		checkf(InName.Len() > 0, TEXT("FindShowFlagDisplayName was called with an empty show flag name."));
		const FText* OutName = LocNames.Find(InName);
		if (OutName)
		{
			OutText = *OutName;
			return true;
		}

		if (FindCustomShowFlagDisplayName(InName, OutText))
		{
			return true;
		}

		OutText = FText::FromString(InName);
		return false;
	}

	/** this function defines the grouping in the editor. If a flag is not defined here it's assumed to be a postprocess flag */
	static EShowFlagGroup FindShowFlagGroup(const TCHAR* Name)
	{
		int32 FlagIndex = FindIndexByName(Name);

		if (FlagIndex >= (int32)SF_FirstModularFlag)
		{
			return GetModularShowFlagGroup((uint32)FlagIndex);
		}

		if (FlagIndex >= SF_FirstCustom)
		{
			return GetCustomShowFlagGroup(ECustomShowFlag(FlagIndex - SF_FirstCustom));
		}

		switch (FlagIndex)
		{
			#define SHOWFLAG_ALWAYS_ACCESSIBLE(a,b,c) case SF_##a: return b;
			#define SHOWFLAG_FIXED_IN_SHIPPING(v,a,b,c) case SF_##a: return b;
			#include "ShowFlagsValues.inl"

			default:
				checkf(false, TEXT("Show flag %s has no group: FindIndexByName returned invalid index %d."), Name, FlagIndex);
				return SFG_PostProcess;
		}
	}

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

	static bool CanBeToggledInEditor(const TCHAR* Name)
	{
		// Order doesn't matter. All elements need to be comma separated, no spaces, last character should be no comma
		return !IsNameThere(Name,
			TEXT("Editor,LargeVertices,Selection,HitProxies,PropertyColoration,LightInfluences,LightRadius,Game"));
	}

	// for rendering thumbnails, cascade, material editor, static mesh editor
	// keeps bloom as material properties with HDR can be better perceived
	void DisableAdvancedFeatures()
	{
		SetLensFlares(false);
		SetOnScreenDebug(false);
		SetEyeAdaptation(false);
		SetColorGrading(false);
		SetCameraImperfections(false);
		SetDepthOfField(false);
		SetVignette(false);
		SetGrain(false);
		SetSeparateTranslucency(false);
		SetScreenPercentage(false);
		SetScreenSpaceReflections(false);
		SetTemporalAA(false);

		// might cause reallocation if we render rarely to it - for now off
		SetAmbientOcclusion(false);

		// Requires resources in the FScene, which get reallocated for every temporary scene if enabled
		SetIndirectLightingCache(false);

		SetLightShafts(false);
		SetPostProcessMaterial(false);
		SetHighResScreenshotMask(false);
		SetHMDDistortion(false);
		SetStereoRendering(false);
		SetDistanceFieldAO(false);
		SetVolumetricFog(false);
		SetVolumetricLightmap(false);
		SetLumenGlobalIllumination(false);
		SetLumenReflections(false);
		SetMegaLights(false);

		// Have VSM drop all persistent data each frame
		SetVirtualShadowMapPersistentData(false);

		SetShaderPrint(false);
	}

	void EnableAdvancedFeatures()
	{
		SetLensFlares(true);
		SetEyeAdaptation(true);
		SetColorGrading(true);
		SetCameraImperfections(true);
		SetDepthOfField(true);
		SetVignette(true);
		SetGrain(true);
		SetSeparateTranslucency(true);
		SetScreenSpaceReflections(true);
		SetTemporalAA(true);

		// might cause reallocation if we render rarely to it - for now off
		SetAmbientOcclusion(true);

		// Requires resources in the FScene, which get reallocated for every temporary scene if enabled
		SetIndirectLightingCache(true);

		SetLightShafts(true);
		SetPostProcessMaterial(true);
		SetDistanceFieldAO(true);
		SetLumenGlobalIllumination(false);
		SetLumenReflections(false);
		SetMegaLights(false);

		// Have VSM drop all persistent data each frame
		// TODO: Revisit some of the cases that trigger this; if they clean up the scene renderers this is not necessary
		SetVirtualShadowMapPersistentData(false);
	}

	// Features that make sense to disable together for unlit rendering (custom render passes or unlit scene captures)
	void DisableFeaturesForUnlit(bool bAllowAtmosphere = false)
	{
		SetDynamicShadows(false);		// Not supported for CRPs (shadows aren't used if lighting is disabled)
		SetLighting(false);				// Not supported for CRPs
		SetPostProcessing(false);		// Not supported for CRPs (post processing is skipped for unlit scene captures, via bResolveScene being set to false)
		SetRefraction(false);			// Not supported for CRPs (enables separate translucency, which requires post processing to run to composite it back in)

		SetLightFunctions(false);		// Needless performance cost (updates light function atlas, which is unused if lighting is disabled)
		SetUnlitRichView(false);		// Needless performance cost (expensive dynamic rendering code path, related to main view debug modes active when lighting is disabled)
		SetUnlitViewmode(false);		// Development shader feature that writes BaseColor to the emissive channel when lighting is disabled (typically only on non-shipping PC builds)

		if (!bAllowAtmosphere)
		{
			SetAtmosphere(false);		// Technically works with unlit, but costs performance, and is assumed to be undesirable by default
		}
	}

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

		RegisterModularShowFlags(sizeof(TModularFlags), NamePrefix, Group, Entries, TModularFlags::StorageOffset);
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
	void Init(EShowFlagInitMode InitMode)
	{
		if (InitMode == ESFIM_All0)
		{
			FMemory::Memset(this, 0x00, STRUCT_OFFSET(FEngineShowFlags, CustomShowFlags));
			InitCustomShowFlags(InitMode);
			InitModularShowFlags(InitMode);
			return;
		}

		// Most flags are on by default. With the following line we only need disable flags.
#if PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
		FMemory::Memset(this, 0xff, STRUCT_OFFSET(FEngineShowFlags, CustomShowFlags));
#else // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
		FMemory::Memset(this, uint8(true), STRUCT_OFFSET(FEngineShowFlags, CustomShowFlags));
#endif // PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD
		InitCustomShowFlags(InitMode);
		InitModularShowFlags(InitMode);

		// The following code sets what should be off by default.
		SetVisualizeHDR(false);
		SetVisualizeSkyLightIlluminance(false);
		SetVisualizeLocalFogVolumes(false);
		SetVisualizeAmbientLightingVolumes(false);
		SetVisualizeLocalExposure(false);
		SetVisualizeShadingModels(false);
		SetOverrideDiffuseAndSpecular(false);
		SetLightingOnlyOverride(false);
		SetReflectionOverride(false);
		SetMaterialNormal(true);
		SetMaterialAmbientOcclusion(true);
		SetVisualizeBuffer(false);
		SetVisualizeNanite(false);
		SetVisualizeLumen(false);
		SetVisualizeSubstrate(false);
		SetVisualizeGroom(false);
		SetVisualizeVirtualShadowMap(false);
		SetVisualizeVirtualTexture(false);
		SetVectorFields(false);
		SetGBufferHints(false);
		SetVisualizeColorGrading(false);
#if UE_ENABLE_DEBUG_DRAWING
		SetCompositeDebugPrimitives(true);
#else // UE_ENABLE_DEBUG_DRAWING
		SetCompositeDebugPrimitives(false);
#endif // UE_ENABLE_DEBUG_DRAWING
		SetOpaqueCompositeEditorPrimitives(false);
		SetTestImage(false);
		SetVisualizeDOF(false);
		SetVertexColors(false);
		SetPhysicalMaterialMasks(false);
		SetVisualizeMotionBlur(false);
		SetVisualizeMotionVectors(false);
		SetVisualizeReprojection(false);
		SetVisualizeTemporalUpscaler(false);
		SetVisualizeTSR(false);
		SetEditingLevelInstance(false);
		SetSelectionOutline(false);
		SetDebugAI(false);
		SetNavigation(false);
		SetLightComplexity(false);
		SetShaderComplexity(false);
		SetQuadOverdraw(false);
		SetShaderComplexityWithQuadOverdraw(false);
		SetStationaryLightOverlap(false);
		SetLightMapDensity(false);
		SetLODColoration(false);
		SetHLODColoration(false);
		SetStreamingTextureDeficit(false);
		SetStreamingTextureResidency(false);
		SetStreamingMeshLODDeficit(false);
		SetStreamingMeshLODResidency(false);
		SetVisualizeGPUSkinCache(false);
		SetVisualizeLWCComplexity(false);
		SetVisualizeShadowCasters(false);
		SetVisualizeFarShadowCasters(false);
		SetStreamingBounds(false);
		SetHISMCOcclusionBounds(false);
		SetHISMCClusterTree(false);
		SetVisualizeInstanceUpdates(false);
		SetConstraints(false);
		SetMassProperties(false);
		SetCameraFrustums(false);
		SetAudioRadius(InitMode == ESFIM_Editor);
		SetBSPSplit(false);
		SetBrushes(false);
		SetEditor(InitMode == ESFIM_Editor || InitMode == ESFIM_VREditing);
		SetLargeVertices(false);
		SetGrid(InitMode == ESFIM_Editor);
		SetMeshEdges(false);
		SetCover(false);
		SetSplines(InitMode == ESFIM_Editor);
		SetSelection(InitMode == ESFIM_Editor || InitMode == ESFIM_VREditing);
		SetModeWidgets(InitMode == ESFIM_Editor);
		SetBounds(false);
		SetHitProxies(false);
		SetLightInfluences(false);
		SetPivot(InitMode == ESFIM_Editor || InitMode == ESFIM_VREditing);
		SetShadowFrustums(false);
		SetWireframe(false);
		SetLightRadius(InitMode == ESFIM_Editor);
		SetVolumes(InitMode == ESFIM_Editor);
		SetGame(InitMode != ESFIM_Editor && InitMode != ESFIM_VREditing);
		SetActorColoration(false);
		SetCollision(false);
		SetCollisionPawn(false);
		SetCollisionVisibility(false);
		SetCameraAspectRatioBars(false);
		SetCameraSafeFrames(false);
		SetVisualizeOutOfBoundsPixels(false);
		SetHighResScreenshotMask(false);
		SetHMDDistortion(false); // only effective if a HMD is in use
		SetAlphaInvert(false);
		SetStereoMotionVectors(false);
		SetStereoRendering(false);
		SetDistanceCulledPrimitives(InitMode == ESFIM_Editor);
		SetVisualizeLightCulling(false);
		SetPrecomputedVisibilityCells(false);
		SetVisualizeVolumetricLightmap(false);
		SetVolumeLightingSamples(false);
		// we enable it manually on the editor view ports
		SetSnap(false);
		SetVisualizeMeshDistanceFields(false);
		SetVisualizeGlobalDistanceField(false);
		SetVisualizeLightingOnProbes(false);
		SetVisualizeDistanceFieldAO(false);
		SetPhysicsField(false);
		SetVisualizeSSR(false);
		SetVisualizeSSS(false);
		SetPrimitiveDistanceAccuracy(false);
		SetMeshUVDensityAccuracy(false);
		SetMaterialTextureScaleAccuracy(false);
		SetOutputMaterialTextureScales(false);
		SetRequiredTextureResolution(false);
		SetSampledTextures(false);
		SetMotionBlur(InitMode != ESFIM_Editor && InitMode != ESFIM_VREditing);
		SetBones(false);
		SetServerDrawDebug(false);
		SetScreenPercentage(InitMode != ESFIM_Editor && InitMode != ESFIM_VREditing);
		SetVREditing(InitMode == ESFIM_VREditing);
		SetOcclusionMeshes(false);
		SetDisableOcclusionQueries(false);
		SetPathTracing(false);
		SetRayTracingDebug(false);
		SetVisualizeSkyAtmosphere(false);
		SetVisualizeLightFunctionAtlas(false);
		SetVisualizeToonProfileAtlas(false);
		SetVisualizeCalibrationColor(false);
		SetVisualizeCalibrationGrayscale(false);
		SetVisualizeCalibrationCustom(false);
		SetVisualizePostProcessStack(false);
		SetVisualizeStaticShadowSkeletalMeshes(false);
		SetVirtualTexturePrimitives(false);
		SetVisualizeInstanceOcclusionQueries(false);
		SetVisualizeVolumetricCloudConservativeDensity(false);
		SetDebugDrawDistantVirtualSMLights(false);
		SetSceneCaptureCopySceneDepth(true);

		SetLumenScreenTraces(true);
		SetLumenDetailTraces(true);
		SetLumenGlobalTraces(true);
		SetLumenFarFieldTraces(true);
		SetLumenSecondaryBounces(true);
		SetLumenShortRangeAmbientOcclusion(true);

		SetClay(false);
		SetZebra(false);
		SetFrontBackFace(false);
		SetRandomColor(false);
	}

	/**
	 * Allows to iterate through all flags (if you want to change or read the actual flag settings you need to pass in your own instance of FEngineShowFlags).
	 * Use this function instead of writing your own parser.
	 * not optimized for performance
	 * implement a class with
	 *    bool OnEngineShowFlag(uint32 InIndex, const FString& InName)
	 * which should return true to parse further
	 * @param CommaSeparatedNames leave 0 for normal purpose, is used internally for the grouping feature
	 */
	template <class T> static void IterateAllFlags(T& Sink, const TCHAR *CommaSeparatedNames )
	{
		const TCHAR* p = CommaSeparatedNames;
		
		checkf(p != nullptr, TEXT("IterateAllFlags needs a comma separated list of show flag names."));

		for(uint32 Index = 0; ; ++Index)
		{
			FString Name;

			// jump over ,
			while(*p && *p != (TCHAR)',')
			{
				Name += *p++;
			}

			// , in the end of the string? or ; between multiple lines of TEXT("")
			checkf(!Name.IsEmpty(), TEXT("Show flag name list \"%s\" has an empty entry (a trailing or doubled comma)."), CommaSeparatedNames);

			if(!Sink.OnEngineShowFlag(Index, Name))
			{
				// stop iteration
				return;
			}

			if(*p == 0)
			{
				// end
				return;
			}

			// jump over ,
			++p;
		}
	}

	/** @return -1 if not found */
	static void AddNameByIndex(uint32 InIndex, FString& Out);

	// Set default values for custom flags on this FEngineShowFlags instance
	RENDERSCENE_API void InitCustomShowFlags(EShowFlagInitMode InitMode);
	// If new custom show flags have been registered, add new default entries to CustomShowFlags
	void UpdateNewCustomShowFlags();
	
	// Lookup functions for custom show flags matching engine ones
	static RENDERSCENE_API bool FindCustomShowFlagDisplayName(const FString& InName, FText& OutText);
	static bool IsRegisteredCustomShowFlag(ECustomShowFlag Index);
	static FString GetCustomShowFlagName(ECustomShowFlag Index);
	static FText GetCustomShowFlagDisplayName(ECustomShowFlag Index);
	static RENDERSCENE_API EShowFlagGroup GetCustomShowFlagGroup(ECustomShowFlag Index);
	static ECustomShowFlag FindCustomShowFlagByName(const FString& Name);

	static RENDERSCENE_API void RegisterModularShowFlags(uint32 Size, const TCHAR* NamePrefix, EShowFlagGroup Group, TConstArrayView<FModularShowFlagEntry> Entries, uint32& OutStorageOffset);
	static RENDERSCENE_API EShowFlagGroup GetModularShowFlagGroup(uint32 Index);

	// Modular show flag defaults by init mode. A table rather than a function lets reads of fixed modular show flags compile away
	static RENDERSCENE_API uint8 ModularFlagDefaults[ESFIM_All0 + 1][ModularFlagStorageBytes];

	const uint8* GetModularFlagDefaults() const
	{
		return ModularFlagDefaults[ModularFlagInitMode];
	}

	RENDERSCENE_API void InitModularShowFlags(EShowFlagInitMode InInitMode);

	// Copies the defaults of modular show flags registered after Init into ModularFlagStorage
	RENDERSCENE_API void UpdateNewModularShowFlags();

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
	uint8 ModularFlagInitMode; // Flags that register late take the defaults of this EShowFlagInitMode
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

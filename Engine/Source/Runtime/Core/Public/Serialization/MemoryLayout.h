// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Serialization/MemoryLayoutDecl.h"

// Freeze-system IMPLEMENTATION surface gateway container headers do not need at include
// time: the IMPLEMENT_*/REGISTER_* macros (used by .cpp callers and template-layout
// headers) and FPlatformTypeLayoutParameters. Declaration surface + intrinsic
// registrations live in MemoryLayoutDecl.h.
#include "Misc/DelayedAutoRegister.h"

#define INTERNAL_IMPLEMENT_TYPE_LAYOUT_COMMON(TemplatePrefix, T) \
	UE_REMOVE_OPTIONAL_PARENS(TemplatePrefix) void UE_REMOVE_OPTIONAL_PARENS(T)::InternalDestroy(void* Object, const FTypeLayoutDesc&, const FPointerTableBase* PtrTable, bool bIsFrozen) { \
		Freeze::DestroyObject(static_cast<UE_REMOVE_OPTIONAL_PARENS(T)*>(Object), PtrTable, bIsFrozen); \
	} \
	UE_REMOVE_OPTIONAL_PARENS(TemplatePrefix) FTypeLayoutDesc& UE_REMOVE_OPTIONAL_PARENS(T)::StaticGetTypeLayout() { \
		static_assert(TValidateInterfaceHelper<UE_REMOVE_OPTIONAL_PARENS(T), InterfaceType>::Value, "Invalid interface for " #T); \
		static_assert(!UE::CUObject<UE_REMOVE_OPTIONAL_PARENS(T)> && !UE::CUScriptStruct<UE_REMOVE_OPTIONAL_PARENS(T)>, "Reflected type " #T " cannot have a type layout: freezing reflected types is not supported"); \
		static FTypeLayoutDesc& StaticTypeDesc = []() -> FTypeLayoutDesc& \
		{ \
			alignas(FTypeLayoutDesc) static uint8 TypeBuffer[sizeof(FTypeLayoutDesc)] = { 0 }; \
			FTypeLayoutDesc& TypeDesc = *(FTypeLayoutDesc*)TypeBuffer; \
			TypeDesc.Name = TEXT(#T); \
			TypeDesc.WriteFrozenMemoryImageFunc = &Freeze::DefaultWriteMemoryImage; \
			TypeDesc.UnfrozenCopyFunc = &Freeze::DefaultUnfrozenCopy; \
			TypeDesc.AppendHashFunc = &Freeze::DefaultAppendHash; \
			TypeDesc.GetTargetAlignmentFunc = &Freeze::DefaultGetTargetAlignment; \
			TypeDesc.ToStringFunc = &Freeze::DefaultToString; \
			TypeDesc.DestroyFunc = &InternalDestroy; \
			TypeDesc.Size = sizeof(UE_REMOVE_OPTIONAL_PARENS(T)); \
			TypeDesc.Alignment = alignof(UE_REMOVE_OPTIONAL_PARENS(T)); \
			TypeDesc.Interface = InterfaceType; \
			TypeDesc.SizeFromFields = ~0u; \
			TypeDesc.GetDefaultObjectFunc = &TGetDefaultObjectHelper<UE_REMOVE_OPTIONAL_PARENS(T), InterfaceType>::Do; \
			InternalLinkType<1>::Initialize(TypeDesc); \
			InternalInitializeBases<UE_REMOVE_OPTIONAL_PARENS(T)>(TypeDesc); \
			FTypeLayoutDesc::Initialize(TypeDesc); \
			return TypeDesc; \
		}(); \
		return StaticTypeDesc; }

//#define INTERNAL_REGISTER_TYPE_LAYOUT(T) static const FRegisterTypeLayoutDesc ANONYMOUS_VARIABLE(RegisterTypeLayoutDesc)(UE_REMOVE_OPTIONAL_PARENS(T)::StaticGetTypeLayout())
#define INTERNAL_REGISTER_TYPE_LAYOUT(T) static const FDelayedAutoRegisterHelper ANONYMOUS_VARIABLE(DelayedAutoRegisterHelper)(EDelayedRegisterRunPhase::ShaderTypesReady, []{ FTypeLayoutDesc::Register(T::StaticGetTypeLayout()); });

#define IMPLEMENT_UNREGISTERED_TEMPLATE_TYPE_LAYOUT(TemplatePrefix, T) \
	INTERNAL_IMPLEMENT_TYPE_LAYOUT_COMMON(TemplatePrefix, T); \
	UE_REMOVE_OPTIONAL_PARENS(TemplatePrefix) const FTypeLayoutDesc& UE_REMOVE_OPTIONAL_PARENS(T)::GetTypeLayout() const { return StaticGetTypeLayout(); }

#define IMPLEMENT_TEMPLATE_TYPE_LAYOUT(TemplatePrefix, T) \
	IMPLEMENT_UNREGISTERED_TEMPLATE_TYPE_LAYOUT(TemplatePrefix, T); \
	INTERNAL_REGISTER_TYPE_LAYOUT(T)

#define IMPLEMENT_TYPE_LAYOUT(T) IMPLEMENT_TEMPLATE_TYPE_LAYOUT(, T)

#define IMPLEMENT_ABSTRACT_TYPE_LAYOUT(T) \
	INTERNAL_IMPLEMENT_TYPE_LAYOUT_COMMON(, T); \
	INTERNAL_REGISTER_TYPE_LAYOUT(T)

#define REGISTER_INLINE_TYPE_LAYOUT(T) \
	static const FDelayedAutoRegisterHelper ANONYMOUS_VARIABLE(DelayedAutoRegisterHelper)(EDelayedRegisterRunPhase::ShaderTypesReady, [] \
		{ \
			UE_REMOVE_OPTIONAL_PARENS(T)::StaticGetTypeLayout().Name = TEXT(#T); \
			FTypeLayoutDesc::Register(UE_REMOVE_OPTIONAL_PARENS(T)::StaticGetTypeLayout()); \
		} \
	);

#define IMPLEMENT_EXPORTED_INTRINSIC_TYPE_LAYOUT(T) \
		void TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::CallWriteMemoryImage(FMemoryImageWriter& Writer, const void* Object, const FTypeLayoutDesc& TypeDesc, const FTypeLayoutDesc& DerivedTypeDesc) { \
			Freeze::IntrinsicWriteMemoryImage(Writer, *static_cast<UE_REMOVE_OPTIONAL_PARENS(T) const*>(Object), TypeDesc); \
		} \
		uint32 TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::CallUnfrozenCopy(const FMemoryUnfreezeContent& Context, const void* Object, const FTypeLayoutDesc& TypeDesc, void* OutDst) { \
			return Freeze::IntrinsicUnfrozenCopy(Context, *static_cast<UE_REMOVE_OPTIONAL_PARENS(T) const*>(Object), OutDst); \
		} \
		uint32 TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::CallAppendHash(const FTypeLayoutDesc& TypeDesc, const FPlatformTypeLayoutParameters& LayoutParams, FSHA1& Hasher) { \
			return Freeze::IntrinsicAppendHash(static_cast<UE_REMOVE_OPTIONAL_PARENS(T) const*>(nullptr), TypeDesc, LayoutParams, Hasher); \
		} \
		uint32 TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::CallGetTargetAlignment(const FTypeLayoutDesc& TypeDesc, const FPlatformTypeLayoutParameters& LayoutParams) { \
			return Freeze::IntrinsicGetTargetAlignment(static_cast<UE_REMOVE_OPTIONAL_PARENS(T) const*>(nullptr), TypeDesc, LayoutParams); \
		} \
		void TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::CallToString(const void* Object, const FTypeLayoutDesc& TypeDesc, const FPlatformTypeLayoutParameters& LayoutParams, FMemoryToStringContext& OutContext) { \
			return Freeze::IntrinsicToString(*static_cast<UE_REMOVE_OPTIONAL_PARENS(T) const*>(Object), TypeDesc, LayoutParams, OutContext); \
		} \
		void TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::CallDestroy(void* Object, const FTypeLayoutDesc&, const FPointerTableBase* PtrTable, bool bIsFrozen) { \
			Freeze::DestroyObject(static_cast<UE_REMOVE_OPTIONAL_PARENS(T)*>(Object), PtrTable, bIsFrozen); \
		} \
		const FTypeLayoutDesc& TStaticGetTypeLayoutHelper<UE_REMOVE_OPTIONAL_PARENS(T)>::Do() { \
			static FTypeLayoutDesc& StaticTypeDesc = []() -> FTypeLayoutDesc& \
			{ \
				alignas(FTypeLayoutDesc) static uint8 TypeBuffer[sizeof(FTypeLayoutDesc)] = { 0 }; \
				FTypeLayoutDesc& TypeDesc = *(FTypeLayoutDesc*)TypeBuffer; \
				TypeDesc.IsIntrinsic = true; \
				TypeDesc.Name = TEXT(#T); \
				TypeDesc.WriteFrozenMemoryImageFunc = &CallWriteMemoryImage; \
				TypeDesc.UnfrozenCopyFunc = &CallUnfrozenCopy; \
				TypeDesc.AppendHashFunc = &CallAppendHash; \
				TypeDesc.GetTargetAlignmentFunc = &CallGetTargetAlignment; \
				TypeDesc.ToStringFunc = &CallToString; \
				TypeDesc.DestroyFunc = &CallDestroy; \
				TypeDesc.Size = sizeof(UE_REMOVE_OPTIONAL_PARENS(T)); \
				TypeDesc.Alignment = alignof(UE_REMOVE_OPTIONAL_PARENS(T)); \
				TypeDesc.Interface = ETypeLayoutInterface::NonVirtual; \
				TypeDesc.SizeFromFields = sizeof(UE_REMOVE_OPTIONAL_PARENS(T)); \
				return TypeDesc; \
			}(); \
			return StaticTypeDesc; }

struct FPlatformTypeLayoutParameters
{
	DECLARE_EXPORTED_TYPE_LAYOUT(FPlatformTypeLayoutParameters, CORE_API, NonVirtual);

	enum Flags
	{
		Flag_Initialized = (1 << 0),
		Flag_Is32Bit = (1 << 1),
		Flag_AlignBases = (1 << 2),
		Flag_WithEditorOnly = (1 << 3),
	};

	LAYOUT_FIELD_INITIALIZED(uint32, MaxFieldAlignment, 0xffffffff);
	LAYOUT_FIELD_INITIALIZED(uint32, Flags, 0u);

	inline bool IsInitialized() const { return (Flags & Flag_Initialized) != 0u; }
	inline bool Is32Bit() const { return (Flags & Flag_Is32Bit) != 0u; }
	inline bool HasAlignBases() const { return (Flags & Flag_AlignBases) != 0u; }
	inline bool WithEditorOnly() const { return (Flags & Flag_WithEditorOnly) != 0u; }

	// May need dedicated flag for this, if we need to support case-preserving names in non-editor builds
	inline bool WithCasePreservingFName() const { return WithEditorOnly(); }

	inline uint32 GetRawPointerSize() const { return Is32Bit() ? sizeof(uint32) : sizeof(uint64); }

	template<typename THasher>
	void UpdateHash(THasher& InHasher) const
	{
		InHasher.Update(&Flags, sizeof(Flags));
		InHasher.Update(&MaxFieldAlignment, sizeof(MaxFieldAlignment));
	}

	friend inline FArchive& operator<<(FArchive& Ar, FPlatformTypeLayoutParameters& Ref)
	{
		return Ref.Serialize(Ar);
	}

	friend inline bool operator==(const FPlatformTypeLayoutParameters& Lhs, const FPlatformTypeLayoutParameters& Rhs)
	{
		return Lhs.Flags == Rhs.Flags && Lhs.MaxFieldAlignment == Rhs.MaxFieldAlignment;
	}

	friend inline bool operator!=(const FPlatformTypeLayoutParameters& Lhs, const FPlatformTypeLayoutParameters& Rhs)
	{
		return !operator==(Lhs, Rhs);
	}

	CORE_API bool IsCurrentPlatform() const;
	CORE_API void InitializeForArchive(FArchive& Ar);

	/** Initializes for the given platform, or for current platform if TargetPlatform is nullptr */
	CORE_API void InitializeForPlatform(const ITargetPlatform* TargetPlatform);

	CORE_API void InitializeForPlatform(const FString& PlatformName, bool bHasEditorOnlyData);
	CORE_API void InitializeForCurrent();
	CORE_API void InitializeForMSVC();
	CORE_API void InitializeForClang();

	/**
	 * This is used for serializing into/from the DDC
	 */
	CORE_API FArchive& Serialize(FArchive& Ar);

	/**
	 * Allow the layout parameters to modify the given DDC key string.
	 * Since layout parameters are part of e.g. material shadermap ID, they should result in two different DDC entries for two different IDs,
	 * even if binary layouts happen to be compatible.
	 */
	CORE_API void AppendKeyString(FUtf8StringBuilderBase& KeyString) const;
	CORE_API void Append(FShaderKeyGenerator& KeyGen) const;

private:
	// Hidden friend for FShaderKeyGenerator Append function
	friend inline void Append(FShaderKeyGenerator& KeyGen, const FPlatformTypeLayoutParameters& Value)
	{
		Value.Append(KeyGen);
	}
#if WITH_EDITOR
	// Compact binary API with hidden friend operator<<
	CORE_API void Save(FCbWriter& Writer) const;
	bool TryLoad(FCbFieldView Field);
	friend inline FCbWriter& operator<<(FCbWriter& Writer, const FPlatformTypeLayoutParameters& Value)
	{
		Value.Save(Writer);
		return Writer;
	}
	friend CORE_API bool LoadFromCompactBinary(FCbFieldView Field, FPlatformTypeLayoutParameters& OutValue);
#endif
};

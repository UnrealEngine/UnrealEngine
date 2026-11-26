// Copyright Epic Games, Inc. All Rights Reserved.
//
// WARNING: This file must ONLY be included from .cpp files or module Private/ headers
//          It uses UE_MODULE_NAME that depends on current module

#pragma once

#include "NessBindMember.h"
#include "NessRegister.h"
#include "NessRegisterUE.h"
#include "NessUObjectRuntime.h"
#include "HAL/PreprocessorHelpers.h"
#include "UObject/ObjectMacros.h" // EPropertyFlags

////////////////////////////////////////////////////////////////////////////////////////////////
// How to bind enums and structs
//
// A struct S is bound via a serializer, a struct that is never instantiated and only describes how S is saved.
// It lists the members of S to save, can customize how single members are diffed, saved and loaded
// and can hook into save and load. A bind macro then creates the binding from the serializer, see NessBindMember.h.
//
//   struct FMyStructSerializer
//   {
//   UE_NESS_BEGIN_MEMBERS(FMyStruct)
//       UE_NESS_MEMBER(Name)
//       UE_NESS_CUSTOM_MEMBER(Owner, FOwnerRef)
//   UE_NESS_END_MEMBERS()
//
//       static bool Diff(Owner, const FOwner* A, const FOwner* B, FDiffScope& Op);
//       static void Save(Owner, TOut<FOwnerRef> Out, const FOwner* In, FSaveScope& Op);
//       static void Load(Owner, FOwner*& Out, TIn<FOwnerRef> In, FLoadScope& Op);
//
//       UE_NESS_FINISH_LOAD(FLoadScope& Op) { Op.Dst.RebuildCache(); }
//   };
//   UE_NESS_BIND_SPARSE_STRUCT(FMyStructSerializer);
//
// There are two ways to declare the serializer of S
//
// - Encapsulated	Free struct in the .cpp that binds S, named after S like FMyStructSerializer above.
//					S is left untouched, but only its public members can be saved.
// - Friend			Struct nested in S, which declares a public "struct FSerializer;" that the .cpp that binds S
//					defines as "struct FMyStruct::FSerializer". It can save private members too.
//
// and three ways to bind S, depending on whether S is reflected, i.e. a USTRUCT or UCLASS that already
// has a name, a default instance and a schema binding that saves its reflected super and members
//
// - UE_NESS_BIND_..._STRUCT	S is not reflected. Names S, saves the listed super and members and registers
//								a default instance that S is delta-saved from.
// - UE_NESS_REBIND_..._STRUCT	S is reflected. Replaces the schema binding, only the listed super and members are saved.
// - UE_NESS_BIND_EXTRA			S is reflected. Extends the schema binding, the reflected super and members are still saved.
//								The serializer adds what the schema binding lacks, i.e. members that are not reflected and
//								hooks. It must neither list a super nor reflected members and can be empty except for hooks.
//
// SPARSE structs save the members that differ from their baseline, DENSE structs always save all members.
// UE_NESS_BIND_EXTRA structs are sparse like the schema binding they extend.

////////////////////////////////////////////////////////////////////////////////////////////////
// Member macros, used inside a serializer to list the members of S to save
//
// Each member becomes a tag type named after the member. Custom and synthetic members need
// static Diff / Save / Load overloads in the serializer that take their tag as first parameter.
// T is the saved type. A custom member is passed to its overloads, a synthetic member only gets the scope:
//
//   static bool Diff(M, const MemberT& A, const MemberT& B, FDiffScope& Op)		static bool Diff(M, FDiffScope& Op)
//   static void Save(M, TOut<T> Out, const MemberT& In, FSaveScope& Op)			static void Save(M, TOut<T> Out, FSaveScope& Op)
//   static void Load(M, MemberT& Out, TIn<T> In, FLoadScope& Op)					static void Load(M, TIn<T> In, FLoadScope& Op)
//
// Range members take TOutRange<T> / TInRange<T> instead. Members of the same type can share an overload that takes FAnyMember as tag.
//
// Every member macro has a _WITH overload that takes a final EPropertyFlags parameter, e.g. UE_NESS_MEMBER_WITH(M, CPF_Transient)
// or UE_NESS_BITFIELD_BOOL_AT_WITH(M, Offset, CPF_Transient | CPF_DuplicateTransient). Other members get CPF_None.
//
// UE_NESS_BEGIN_MEMBERS(S)									Begin listing members of S
// UE_NESS_BEGIN_MEMBERS_WITH(S, SaveState, LoadState)		Same, with state passed between save / load hooks via FSaveScope / FLoadScope
//   UE_NESS_SUPER_MEMBER(SuperT)							Super struct, must be listed first, only for UE_NESS_[RE]BIND_..._SPARSE_STRUCT
//   UE_NESS_MEMBER(M)										Plain member saved as is
//   UE_NESS_RETYPED_MEMBER(M, T)							Member saved as another type it can be static_cast to, e.g. an integer saved as an enum
//   UE_NESS_CUSTOM_MEMBER(M, T)							Member with custom Diff / Save / Load overloads, T is a type or TMemberSpec / TDefaultRange alias
//   UE_NESS_SYNTHETIC_MEMBER(Name, T)						Custom Diff / Save / Load overloads without any underlying member
//   UE_NESS_BITFIELD_MEMBER(M)								Bitfield saved as its underlying type
//   UE_NESS_BITFIELD_BOOL(M)								Bitfield saved as bool, e.g. uint32 bFlag : 1
//   UE_NESS_SYNTHETIC_MEMBER_AT(Name, Offset, T)			Synthetic member placed at a byte offset, only for UE_NESS_BIND_EXTRA
//   UE_NESS_BITFIELD_MEMBER_AT(M, Offset)					Bitfield member placed at a byte offset, only for UE_NESS_BIND_EXTRA
//   UE_NESS_BITFIELD_BOOL_AT(M, Offset)					Bitfield bool placed at a byte offset, only for UE_NESS_BIND_EXTRA
//   UE_NESS_EDITOR_...										Same as above for WITH_EDITORONLY_DATA members, omitted in other builds and flagged CPF_EditorOnly
// UE_NESS_END_MEMBERS()									End listing members
// UE_NESS_LIST_MEMBERS(S, Members...)						Shorthand for UE_NESS_BEGIN_MEMBERS(S) UE_NESS_MEMBER(M)... UE_NESS_END_MEMBERS()
//
// Optional hooks, each followed by its function body
//
// UE_NESS_PREPARE_SAVE(const S& Src, const FSaveContext&)	Called before any member is diffed or saved, may return the SaveState
// UE_NESS_FINISH_SAVE(FSaveScope& Op)						Called after all members are saved
// UE_NESS_PREPARE_LOAD(S& Dst)								Called before any member is loaded, may return the LoadState
// UE_NESS_FINISH_LOAD(FLoadScope& Op)						Called after all saved members are loaded
//
// UE_NESS_CONSTRUCT_DEFAULT_WITH(ConstructorArgs...)		How to construct S when it lacks a default constructor, both when loading
//															new instances and for the default instance that UE_NESS_BIND_..._STRUCT registers

////////////////////////////////////////////////////////////////////////////////////////////////
// Bind macros, used at namespace scope in the namespace of the bound type
//
// They register the enum or struct during static init. It is declared and bound later,
// when Ness::UE::GStaticRegistrations is consumed.
//
// UE_NESS_BIND_FLAT_ENUM(NS, Enum, Enumerators...)					Declare enum NS::Enum
// UE_NESS_BIND_FLAG_ENUM(NS, Enum, Enumerators...)					Same for flag enum with one bit per enumerator
// UE_NESS_BIND_NESTED_FLAT_ENUM(NS, Outer, Enum, Enumerators...)	Declare enum NS::Outer::Enum, Outer must already be named
// UE_NESS_BIND_NESTED_FLAG_ENUM(NS, Outer, Enum, Enumerators...)	Same for flag enum with one bit per enumerator
//
// UE_NESS_BIND_SPARSE_STRUCT(Serializer)							Name and bind non-USTRUCT / non-UCLASS, saves members that differ from baseline
// UE_NESS_BIND_DENSE_STRUCT(Serializer)							Same, but always saves all members
// UE_NESS_BIND_NESTED_SPARSE_STRUCT(Outer, Serializer)				Name and bind non-USTRUCT nested in Outer, which must already be named
// UE_NESS_BIND_NESTED_DENSE_STRUCT(Outer, Serializer)				Same, but always saves all members
// UE_NESS_BIND_NAMED_SPARSE_STRUCT(Serializer)						Bind non-USTRUCT / non-UCLASS that already has a NameStruct(TUEId<T>) overload, e.g. one that returns a pre-indexed id
// UE_NESS_BIND_NAMED_DENSE_STRUCT(Serializer)						Same, but always saves all members
// UE_NESS_REBIND_SPARSE_STRUCT(Serializer)							Replace schema binding of USTRUCT / UCLASS, saves members that differ from baseline
// UE_NESS_REBIND_DENSE_STRUCT(Serializer)							Same, but always saves all members
// UE_NESS_BIND_EXTRA(Serializer)									Extend schema binding of USTRUCT / UCLASS, saves reflected and listed members that differ from baseline
//
// USTRUCT, UCLASS and UENUM types keep their reflected names. Other enums and structs are named
// after UE_MODULE_NAME or their outer type by a NameEnum(TUEId<E>) / NameStruct(TUEId<T>) overload
// that the macro defines. Structs are named after the type passed to UE_NESS_BEGIN_MEMBERS, without scope and
// F / T prefix like UHT names USTRUCTs, e.g. NS::FOuter::FInner is named Inner. Enums keep their full name like UENUMs do.
//
// Types that are used as members by serializers in other .cpp files must declare that overload in their header,
// in the namespace of the type:
//
//   Ness::FStructId NameStruct(TUEId<FMyStruct>);
//   Ness::FEnumId NameEnum(TUEId<EMyEnum>);
//
// Types that are only used in the same .cpp need no declaration, but must be bound before
// the serializers that use them as members.

////////////////////////////////////////////////////////////////////////////////////////////////
// Member placement in UE_NESS_BIND_EXTRA structs
//
// The listed members are saved interlaced with the reflected members, see TInterlacedMemberwiseBinding.
// Members with a member pointer are placed among the reflected members by offset, others after the member they follow,
// or last / first if they are listed last / first. Members with an offset must be listed in rising or equal offset order.
// Use UE_NESS_FINISH_LOAD for members that depend on other members when loaded.
//
// Synthetic and bitfield members lack a member pointer. The _AT macros place them like a member at Offset instead,
// e.g. offsetof(S, Other) to place them where Other is or offsetof(S, Other) + sizeof(Other) to place them right after it.
// Other can be any non-bitfield member of S, listed or not, that exists in all builds that the placed member exists in.
//
// UE_NESS_EDITOR_ members are compiled out in some builds, which mustn't change how the other members are placed
// since data saved by one build is loaded by the other. Members with an offset are safe, their offset keeps
// their order among the reflected members. Members without offset are checked statically and must be
// given an offset or listed first, last or after a member with an offset that exists in all builds if they'd move.

////////////////////////////////////////////////////////////////////////////////////////////////
// Member macro implementation

// Only CPF_EditorOnly in Flags_ is used for now
#define _UE_NESS_INDEX_MEMBER(M)			static M MemberAt(::Ness::TMemberIndex<__COUNTER__ - kBaseCount>);
#define _UE_NESS_NAME_MEMBER(M, FLAGS)		static constexpr char Name_[] = #M; static constexpr ::EPropertyFlags Flags_ = FLAGS;
#define _UE_NESS_POINT_MEMBER(M)			static constexpr auto Pointer_ = &this_t::M; static constexpr ::int64 Offset_ = offsetof(this_t, M); static constexpr ::int64 Size_ = std::is_empty_v<decltype(this_t::M)> ? 0 : sizeof(this_t::M); // -V568
#define _UE_NESS_PLACE_MEMBER(OFFSET)		static constexpr ::int64 Offset_ = OFFSET;
#define _UE_NESS_LIST_MEMBER(N, NS, S, M)	UE_NESS_MEMBER(M)
#define _UE_NESS_LIST_MEMBERS(N, S, ...)	UE_NESS_BEGIN_MEMBERS(S) __VA_OPT__(_NESS_EXPAND(_NESS_REFLECT_THINGS(N, _UE_NESS_LIST_MEMBER, , S, __VA_ARGS__))) UE_NESS_END_MEMBERS()

#define _UE_NESS_REGULAR_MEMBER(M, T, FLAGS)			struct M : ::Ness::TRegularMember<T, FRuntime>		{ _UE_NESS_NAME_MEMBER(M, FLAGS) _UE_NESS_POINT_MEMBER(M) };	_UE_NESS_INDEX_MEMBER(M)
#define _UE_NESS_SPECIAL_MEMBER(M, T, PLACE, FLAGS)		struct M : ::Ness::TSpecialMember<T>				{ _UE_NESS_NAME_MEMBER(M, FLAGS) PLACE };						_UE_NESS_INDEX_MEMBER(M)
#define _UE_NESS_BITFIELD_MEMBER(M, T, PLACE, FLAGS) 	_UE_NESS_SPECIAL_MEMBER(M, T, PLACE, FLAGS) \
														static bool Diff(M, FDiffScope& Op)								{ return Op.A.M != Op.B.M; } \
														static void Save(M, ::Ness::TOut<T> Out, FSaveScope& Op)		{ Out = static_cast<T>(Op.Src.M); } \
														static void Load(M, ::Ness::TIn<T> In, FLoadScope& Op)			{ Op.Dst.M = In.Load(); }

#define UE_NESS_BEGIN_MEMBERS_WITH(S, SAVESTATE, LOADSTATE) \
	using this_t = S; 	static constexpr char TypeName_[] = #S; \
	using FDiffScope = ::Ness::TDiffScope<this_t>; \
	using FSaveScope = ::Ness::TSaveScope<this_t, SAVESTATE>; \
	using FLoadScope = ::Ness::TLoadScope<this_t, LOADSTATE>; \
	using FRuntime = ::Ness::UE::FDefaultRuntime; \
	using FAnyMember = ::Ness::FAnyMember; \
	using FDynamicStruct = ::Ness::FDynamicStruct; \
	template<class ItemT> using TDefaultRange = ::Ness::UE::TDefaultRange<ItemT>; \
	template<class SavedT> using TOut = ::Ness::TOut<SavedT>; \
	template<class SavedT> using TIn = ::Ness::TIn<SavedT>; \
	template<class SavedT, ::uint8 N = 1> using TOutRange = ::Ness::TOutRange<SavedT, N>; \
	template<class SavedT, ::uint8 N = 1> using TInRange = ::Ness::TInRange<SavedT, N>; \
	template<class SavedT, ::uint8 N = 1> using TFiller = ::Ness::TFiller<SavedT, N>; \
	static constexpr ::uint64 kBaseCount = __COUNTER__ + 1;

#define UE_NESS_BEGIN_MEMBERS(S)										UE_NESS_BEGIN_MEMBERS_WITH(S, ::Ness::FNoState, ::Ness::FNoState)
#define UE_NESS_SUPER_MEMBER(SUPER)										struct Super_ : ::Ness::TSuperMember<SUPER, FRuntime> {}; _UE_NESS_INDEX_MEMBER(Super_)
#define UE_NESS_MEMBER_WITH(M, FLAGS)									_UE_NESS_REGULAR_MEMBER(M, decltype(this_t::M), FLAGS)
#define UE_NESS_RETYPED_MEMBER_WITH(M, T, FLAGS)						_UE_NESS_REGULAR_MEMBER(M, T, FLAGS)
#define UE_NESS_CUSTOM_MEMBER_WITH(M, T, FLAGS)							_UE_NESS_SPECIAL_MEMBER(M, T, _UE_NESS_POINT_MEMBER(M), FLAGS)
#define UE_NESS_SYNTHETIC_MEMBER_WITH(M, T, FLAGS)						_UE_NESS_SPECIAL_MEMBER(M, T, , FLAGS)
#define UE_NESS_BITFIELD_MEMBER_WITH(M, FLAGS)							_UE_NESS_BITFIELD_MEMBER(M, decltype(this_t::M), , FLAGS)
#define UE_NESS_BITFIELD_BOOL_WITH(M, FLAGS)							_UE_NESS_BITFIELD_MEMBER(M, bool, , FLAGS)
#define UE_NESS_SYNTHETIC_MEMBER_AT_WITH(M, OFFSET, T, FLAGS)			_UE_NESS_SPECIAL_MEMBER(M, T, _UE_NESS_PLACE_MEMBER(OFFSET), FLAGS)
#define UE_NESS_BITFIELD_MEMBER_AT_WITH(M, OFFSET, FLAGS)				_UE_NESS_BITFIELD_MEMBER(M, decltype(this_t::M), _UE_NESS_PLACE_MEMBER(OFFSET), FLAGS)
#define UE_NESS_BITFIELD_BOOL_AT_WITH(M, OFFSET, FLAGS)					_UE_NESS_BITFIELD_MEMBER(M, bool, _UE_NESS_PLACE_MEMBER(OFFSET), FLAGS)

#define UE_NESS_MEMBER(M)												UE_NESS_MEMBER_WITH(M, ::CPF_None)
#define UE_NESS_RETYPED_MEMBER(M, T)									UE_NESS_RETYPED_MEMBER_WITH(M, T, ::CPF_None)
#define UE_NESS_CUSTOM_MEMBER(M, T)										UE_NESS_CUSTOM_MEMBER_WITH(M, T, ::CPF_None)
#define UE_NESS_SYNTHETIC_MEMBER(M, T)									UE_NESS_SYNTHETIC_MEMBER_WITH(M, T, ::CPF_None)
#define UE_NESS_BITFIELD_MEMBER(M)										UE_NESS_BITFIELD_MEMBER_WITH(M, ::CPF_None)
#define UE_NESS_BITFIELD_BOOL(M)										UE_NESS_BITFIELD_BOOL_WITH(M, ::CPF_None)
#define UE_NESS_SYNTHETIC_MEMBER_AT(M, OFFSET, T)						UE_NESS_SYNTHETIC_MEMBER_AT_WITH(M, OFFSET, T, ::CPF_None)
#define UE_NESS_BITFIELD_MEMBER_AT(M, OFFSET)							UE_NESS_BITFIELD_MEMBER_AT_WITH(M, OFFSET, ::CPF_None)
#define UE_NESS_BITFIELD_BOOL_AT(M, OFFSET)								UE_NESS_BITFIELD_BOOL_AT_WITH(M, OFFSET, ::CPF_None)
#define UE_NESS_END_MEMBERS()											static constexpr uint16 kMemberCount = __COUNTER__ - kBaseCount; template <uint16 I> using TMemberAt = decltype(MemberAt(::Ness::TMemberIndex<I>{}));

#define UE_NESS_LIST_MEMBERS(S, ...)									_UE_NESS_LIST_MEMBERS(_NESS_NUM_ARGS(__VA_ARGS__), S, __VA_ARGS__)
#define UE_NESS_PREPARE_SAVE(...)										static auto PrepareSave(__VA_ARGS__)
#define UE_NESS_FINISH_SAVE(...)										static void FinishSave(__VA_ARGS__)
#define UE_NESS_PREPARE_LOAD(...)										static auto PrepareLoad(__VA_ARGS__)
#define UE_NESS_FINISH_LOAD(...)										static void FinishLoad(__VA_ARGS__)
#define UE_NESS_CONSTRUCT_DEFAULT_WITH(...)								static void ConstructDefault(void* Dst) { ::new (Dst) this_t(__VA_ARGS__); }

#if WITH_EDITORONLY_DATA
#define UE_NESS_EDITOR_MEMBER_WITH(M, FLAGS)							UE_NESS_MEMBER_WITH(M, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_RETYPED_MEMBER_WITH(M, T, FLAGS)					UE_NESS_RETYPED_MEMBER_WITH(M, T, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_CUSTOM_MEMBER_WITH(M, T, FLAGS)					UE_NESS_CUSTOM_MEMBER_WITH(M, T, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_SYNTHETIC_MEMBER_WITH(M, T, FLAGS)				UE_NESS_SYNTHETIC_MEMBER_WITH(M, T, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_BITFIELD_MEMBER_WITH(M, FLAGS)					UE_NESS_BITFIELD_MEMBER_WITH(M, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_BITFIELD_BOOL_WITH(M, FLAGS)						UE_NESS_BITFIELD_BOOL_WITH(M, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_SYNTHETIC_MEMBER_AT_WITH(M, OFFSET, T, FLAGS)	UE_NESS_SYNTHETIC_MEMBER_AT_WITH(M, OFFSET, T, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_BITFIELD_MEMBER_AT_WITH(M, OFFSET, FLAGS)		UE_NESS_BITFIELD_MEMBER_AT_WITH(M, OFFSET, (FLAGS) | ::CPF_EditorOnly)
#define UE_NESS_EDITOR_BITFIELD_BOOL_AT_WITH(M, OFFSET, FLAGS)			UE_NESS_BITFIELD_BOOL_AT_WITH(M, OFFSET, (FLAGS) | ::CPF_EditorOnly)
#else
#define UE_NESS_EDITOR_MEMBER_WITH(M, FLAGS)
#define UE_NESS_EDITOR_RETYPED_MEMBER_WITH(M, T, FLAGS)
#define UE_NESS_EDITOR_CUSTOM_MEMBER_WITH(M, T, FLAGS)
#define UE_NESS_EDITOR_SYNTHETIC_MEMBER_WITH(M, T, FLAGS)
#define UE_NESS_EDITOR_BITFIELD_MEMBER_WITH(M, FLAGS)
#define UE_NESS_EDITOR_BITFIELD_BOOL_WITH(M, FLAGS)
#define UE_NESS_EDITOR_SYNTHETIC_MEMBER_AT_WITH(M, OFFSET, T, FLAGS)
#define UE_NESS_EDITOR_BITFIELD_MEMBER_AT_WITH(M, OFFSET, FLAGS)
#define UE_NESS_EDITOR_BITFIELD_BOOL_AT_WITH(M, OFFSET, FLAGS)
#endif

#define UE_NESS_EDITOR_MEMBER(M)										UE_NESS_EDITOR_MEMBER_WITH(M, ::CPF_None)
#define UE_NESS_EDITOR_RETYPED_MEMBER(M, T)								UE_NESS_EDITOR_RETYPED_MEMBER_WITH(M, T, ::CPF_None)
#define UE_NESS_EDITOR_CUSTOM_MEMBER(M, T)								UE_NESS_EDITOR_CUSTOM_MEMBER_WITH(M, T, ::CPF_None)
#define UE_NESS_EDITOR_SYNTHETIC_MEMBER(M, T)							UE_NESS_EDITOR_SYNTHETIC_MEMBER_WITH(M, T, ::CPF_None)
#define UE_NESS_EDITOR_BITFIELD_MEMBER(M)								UE_NESS_EDITOR_BITFIELD_MEMBER_WITH(M, ::CPF_None)
#define UE_NESS_EDITOR_BITFIELD_BOOL(M)									UE_NESS_EDITOR_BITFIELD_BOOL_WITH(M, ::CPF_None)
#define UE_NESS_EDITOR_SYNTHETIC_MEMBER_AT(M, OFFSET, T)				UE_NESS_EDITOR_SYNTHETIC_MEMBER_AT_WITH(M, OFFSET, T, ::CPF_None)
#define UE_NESS_EDITOR_BITFIELD_MEMBER_AT(M, OFFSET)					UE_NESS_EDITOR_BITFIELD_MEMBER_AT_WITH(M, OFFSET, ::CPF_None)
#define UE_NESS_EDITOR_BITFIELD_BOOL_AT(M, OFFSET)						UE_NESS_EDITOR_BITFIELD_BOOL_AT_WITH(M, OFFSET, ::CPF_None)

////////////////////////////////////////////////////////////////////////////////////////////////
// Bind macro implementation

#define _UE_NESS_MODULE_TYPE(NAME)			::Ness::UE::Macro::IndexModuleType("/Script/" UE_MODULE_NAME, NAME)
#define _UE_NESS_STRUCT_NAME(SERIALIZER)	::Ness::UE::Macro::StripTypePrefix(SERIALIZER::TypeName_)
#define _UE_NESS_NESTED_TYPE(OUTER, NAME)	::Ness::UE::Macro::IndexNestedType(::Ness::GetStructId<::Ness::UE::FIds, OUTER>(), NAME)

#define _UE_NESS_BIND_ENUM(ID, MODE, E, TYPE, VALID, ...) \
	::Ness::FEnumId NameEnum(::TUEId<E>) { static const ::Ness::FEnumId Id = ::Ness::UE::FIds::IndexEnum(TYPE); return Id; } \
	struct ID \
	{ \
		using Type = E; \
		using enum E; \
		inline static constexpr std::string_view AllNames = #__VA_ARGS__; \
		inline static constexpr auto Names = ::Ness::Private::ParseArgs<AllNames>; \
		static constexpr E Constants[] = { __VA_ARGS__ }; \
		static ::Ness::FEnumId Declare() { return ::Ness::UE::Macro::DeclareEnum(NameEnum(::TUEId<E>{}), ::Ness::EEnumMode::MODE, Names, Constants); } \
		inline static ::Ness::UE::Macro::FEnumRegistration Registration{&Declare}; \
	}; \
	static_assert(VALID, "Flag enum " #E " must use one bit per enumerator")

#define _UE_NESS_NAME_STRUCT(SERIALIZER, TYPE)						static_assert(!::Ness::UE::Macro::Reflected<SERIALIZER::this_t>, "USTRUCT and UCLASS types are already named, use UE_NESS_REBIND_[SPARSE|DENSE]_STRUCT"); \
																	::Ness::FStructId NameStruct(::TUEId<SERIALIZER::this_t>) { static const ::Ness::FStructId Id = ::Ness::UE::FIds::IndexStruct(TYPE); return Id; }

#define _UE_NESS_CHECK_NAMED(SERIALIZER) 							static_assert(!::Ness::UE::Macro::Reflected<SERIALIZER::this_t>, "USTRUCT and UCLASS types are already named, use UE_NESS_REBIND_[SPARSE|DENSE]_STRUCT"); 	static_assert(::Ness::TaggedStruct<::Ness::UE::FIds, SERIALIZER::this_t>, "Missing NameStruct(TUEId<T>) overload, declare one before this or use UE_NESS_BIND_[NESTED_][SPARSE|DENSE]_STRUCT to name the struct");
#define _UE_NESS_CHECK_REBIND(SERIALIZER)							static_assert(::Ness::UE::Macro::Reflected<SERIALIZER::this_t>, "Only USTRUCT and UCLASS types can be rebound, use UE_NESS_BIND_[NESTED_][SPARSE|DENSE]_STRUCT");
#define _UE_NESS_BIND_STRUCT(BINDING, SERIALIZER, DEFAULT)			static ::Ness::UE::Macro::TMemberwiseRegistration<::Ness::BINDING<SERIALIZER>, DEFAULT> UE_JOIN(GNessStruct, __COUNTER__)

#define UE_NESS_BIND_FLAT_ENUM(NS, E, ...)							_UE_NESS_BIND_ENUM(E##_NessEnum, Flat, NS :: E, _UE_NESS_MODULE_TYPE(#E), true, __VA_ARGS__)
#define UE_NESS_BIND_FLAG_ENUM(NS, E, ...)							_UE_NESS_BIND_ENUM(E##_NessEnum, Flag, NS :: E, _UE_NESS_MODULE_TYPE(#E), ::Ness::Private::ValidateEnumFlags<E##_NessEnum>(), __VA_ARGS__)
#define UE_NESS_BIND_NESTED_FLAT_ENUM(NS, OUTER, E, ...)			_UE_NESS_BIND_ENUM(OUTER##_##E##_NessEnum, Flat, NS :: OUTER :: E, _UE_NESS_NESTED_TYPE(NS :: OUTER, #E), true, __VA_ARGS__)
#define UE_NESS_BIND_NESTED_FLAG_ENUM(NS, OUTER, E, ...)			_UE_NESS_BIND_ENUM(OUTER##_##E##_NessEnum, Flag, NS :: OUTER :: E, _UE_NESS_NESTED_TYPE(NS :: OUTER, #E), ::Ness::Private::ValidateEnumFlags<OUTER##_##E##_NessEnum>(), __VA_ARGS__)

#define UE_NESS_BIND_SPARSE_STRUCT(SERIALIZER)						_UE_NESS_NAME_STRUCT(SERIALIZER, _UE_NESS_MODULE_TYPE(_UE_NESS_STRUCT_NAME(SERIALIZER)))		_UE_NESS_BIND_STRUCT(TSparseMemberwiseBinding, SERIALIZER, true)
#define UE_NESS_BIND_DENSE_STRUCT(SERIALIZER)						_UE_NESS_NAME_STRUCT(SERIALIZER, _UE_NESS_MODULE_TYPE(_UE_NESS_STRUCT_NAME(SERIALIZER)))		_UE_NESS_BIND_STRUCT(TDenseMemberwiseBinding, SERIALIZER, true)
#define UE_NESS_BIND_NESTED_SPARSE_STRUCT(OUTER, SERIALIZER)		_UE_NESS_NAME_STRUCT(SERIALIZER, _UE_NESS_NESTED_TYPE(OUTER, _UE_NESS_STRUCT_NAME(SERIALIZER)))	_UE_NESS_BIND_STRUCT(TSparseMemberwiseBinding, SERIALIZER, true)
#define UE_NESS_BIND_NESTED_DENSE_STRUCT(OUTER, SERIALIZER)			_UE_NESS_NAME_STRUCT(SERIALIZER, _UE_NESS_NESTED_TYPE(OUTER, _UE_NESS_STRUCT_NAME(SERIALIZER)))	_UE_NESS_BIND_STRUCT(TDenseMemberwiseBinding, SERIALIZER, true)
#define UE_NESS_BIND_NAMED_SPARSE_STRUCT(SERIALIZER)				_UE_NESS_CHECK_NAMED(SERIALIZER)	_UE_NESS_BIND_STRUCT(TSparseMemberwiseBinding, SERIALIZER, true)
#define UE_NESS_BIND_NAMED_DENSE_STRUCT(SERIALIZER)					_UE_NESS_CHECK_NAMED(SERIALIZER)	_UE_NESS_BIND_STRUCT(TDenseMemberwiseBinding, SERIALIZER, true)
#define UE_NESS_REBIND_SPARSE_STRUCT(SERIALIZER)					_UE_NESS_CHECK_REBIND(SERIALIZER) _UE_NESS_BIND_STRUCT(TSparseMemberwiseBinding, SERIALIZER, false)
#define UE_NESS_REBIND_DENSE_STRUCT(SERIALIZER)						_UE_NESS_CHECK_REBIND(SERIALIZER) _UE_NESS_BIND_STRUCT(TDenseMemberwiseBinding, SERIALIZER, false)
#define UE_NESS_BIND_EXTRA(SERIALIZER)								_UE_NESS_CHECK_REBIND(SERIALIZER)	static_assert(::Ness::UE::Macro::HasStableEditorPlacements<SERIALIZER>(), \
																										"A synthetic or bitfield member would be placed differently when editor-only members are compiled out, " \
																										"give it an offset or list it first, last or after a member with an offset that exists in all builds"); \
																										static ::Ness::UE::Macro::TInterlacedRegistration<::Ness::TInterlacedMemberwiseBinding<SERIALIZER>> UE_JOIN(GNessStruct, __COUNTER__)

////////////////////////////////////////////////////////////////////////////////////////////////
// Types and private helpers that the macros above expand to

#define UE_API NESSUOBJECT_API
namespace Ness::UE
{
// Spec of a custom or synthetic range member with the default allocator's max size, e.g. a TArray
template<class T>
using TDefaultRange = TMemberSpec<T, DefaultRangeMax>;

} // namespace Ness::UE

namespace Ness::UE::Macro // Private UE_NESS_BIND_ macro APIs
{
	// Bind a dense or sparse memberwise binding, which replaces the schema binding if the type is reflected
	template<class Binding, bool bBindDefault>
	FBindId BindMemberwiseStruct(TOptional<Binding>& Out)
	{
		if constexpr (Reflected<typename Binding::Type>)
		{
			CheckSchemaBound(FSplitStructId(IndexStruct<FIds, typename Binding::Type>()).BindId);
		}
		return BindMemberwise<Binding, FDefaultRuntime, bBindDefault>(Out);
	}

	// Bind an interlaced memberwise binding, which extends the schema binding of a reflected type
	template<class Binding>
	FBindId BindInterlacedStruct(TOptional<Binding>& Out)
	{
		CheckSchemaBound(FSplitStructId(IndexStruct<FIds, typename Binding::Type>()).BindId);
		return BindInterlaced<Binding, FDefaultRuntime>(Out);
	}

#if IS_MONOLITHIC // Code is never unloaded
	template<class Binding, bool bBindDefault>
	using TMemberwiseRegistration = TResidentStructRegistration<Binding, FDefaultRuntime, &BindMemberwiseStruct<Binding, bBindDefault>>;
	template<class Binding>
	using TInterlacedRegistration = TResidentStructRegistration<Binding, FDefaultRuntime, &BindInterlacedStruct<Binding>>;
	using FEnumRegistration = TResidentEnumRegistration<FDefaultRuntime>;
#else
	template<class Binding, bool bBindDefault>
	using TMemberwiseRegistration = TUnloadableStructRegistration<Binding, FDefaultRuntime, &BindMemberwiseStruct<Binding, bBindDefault>, bBindDefault>;
	template<class Binding>
	using TInterlacedRegistration = TUnloadableStructRegistration<Binding, FDefaultRuntime, &BindInterlacedStruct<Binding>, /* bBindDefault */ false>;
	using FEnumRegistration = TUnloadableEnumRegistration<FDefaultRuntime>;
#endif

	// Whether UE_NESS_BIND_EXTRA members without offset are placed the same when editor-only members are compiled out
	//
	// They join the nearest preceding member with offset, which might be editor-only, and are only placed last
	// if no member with offset follows, which changes if all that follow are editor-only
	template<class Serializer>
	consteval bool HasStableEditorPlacements()
	{
		constexpr SIZE_T N = Serializer::kMemberCount;
		const auto& Placements = MemberPlacements<Serializer>;
		const std::array<bool, N> EditorOnly = []<uint16... Is>(TIntegerSequence<uint16, Is...>)
		{
			return std::array<bool, N>{ EnumHasAnyFlags(Serializer::template TMemberAt<Is>::Flags_, CPF_EditorOnly)... };
		}(MakeMemberIndexSequence<N>{});

		if constexpr (N > 0) // Serializers can lack members and only have hooks
		{
			for (SIZE_T Idx = 0; Idx < N; ++Idx)
			{
				if (Placements[Idx].bHasOffset || EditorOnly[Idx])
				{
					continue;
				}

				bool bTrailing = true;
				bool bTrailingWithoutEditorOnly = true;
				for (SIZE_T NextIdx = Idx + 1; NextIdx < N; ++NextIdx)
				{
					bTrailing &= !Placements[NextIdx].bHasOffset;
					bTrailingWithoutEditorOnly &= !Placements[NextIdx].bHasOffset || EditorOnly[NextIdx];
				}
				if (bTrailing != bTrailingWithoutEditorOnly)
				{
					return false;
				}

				for (SIZE_T PrevIdx = Idx; !bTrailing && PrevIdx-- > 0; )
				{
					if (Placements[PrevIdx].bHasOffset)
					{
						if (EditorOnly[PrevIdx])
						{
							return false;
						}
						break;
					}
				}
			}
		}
		return true;
	}
} // namespace Ness::UE::Macro
#undef UE_API

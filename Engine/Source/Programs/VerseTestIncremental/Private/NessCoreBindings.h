// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Hand-written Ness bindings for the core types that cannot be reflected with NESS_REFLECT_STRUCT.
// Everything else should go through reflection.
//
// Ness binds these by itself when a reflected struct has one as a direct member.

#include "IO/IoHash.h"
#include "Misc/AssertionMacros.h"
#include "NessBind.h"
#include "NessBindCtti.h"
#include "NessBindUECore.h"
#include "NessBuild.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "NessSpecify.h"

#include "uLang/Common/Text/UTF8String.h"

// FIoHash: one member, a range of the 20 bytes.
struct FIoHashNessBinding : Ness::ICustomBinding
{
	using Type = FIoHash;
	const Ness::FMemberId MemberIds[1];

	static constexpr uint64 NumBytes = sizeof(FIoHash::ByteArray);

	template <class Ids>
	FIoHashNessBinding(Ness::TCustomSpecifier<Ids, 1>& Spec)
		: MemberIds{Ids::IndexMember("Bytes")}
	{
		Spec.Members[0] = Ness::FMemberSpec(Ness::ESizeType::U8, Ness::FMemberSpec(Ness::SpecU8));
	}

	void Save(Ness::FMemberBuilder& Dst, const FIoHash& Src, const FIoHash* Default, const Ness::FSaveContext& Context) const
	{
		const uint8* Bytes = Src.GetBytes();
		Dst.AddRange(MemberIds[0], Ness::BuildLeafRange(Context.Scratch, Ness::ESizeType::U8, Bytes, NumBytes));
	}

	void Load(FIoHash& Dst, Ness::FStructLoadView Src, Ness::ECustomLoadMethod Method) const
	{
		const Ness::FLeafRangeLoadView Bytes = Ness::FMemberLoader(Src).GrabRange().AsLeaves();
		check(Bytes.Num() == NumBytes);

		int32 Index = 0;
		for (const uint8 Byte : Bytes.As<uint8>())
		{
			Dst.GetBytes()[Index++] = Byte;
		}
	}

	static bool Diff(const FIoHash& A, const FIoHash& B, const Ness::FBindContext&) { return A != B; }
};

// uLang::CUTF8String: one member, a range of the UTF-8 code units, with no terminator.
struct FULangStringNessBinding : Ness::ICustomBinding
{
	using Type = uLang::CUTF8String;
	const Ness::FMemberId MemberIds[1];

	template <class Ids>
	FULangStringNessBinding(Ness::TCustomSpecifier<Ids, 1>& Spec)
		: MemberIds{Ids::IndexMember("Text")}
	{
		Spec.Members[0] = Ness::FMemberSpec(Ness::ESizeType::S32, Ness::FMemberSpec(Ness::SpecUtf8));
	}

	void Save(Ness::FMemberBuilder& Dst, const uLang::CUTF8String& Src, const uLang::CUTF8String* Default, const Ness::FSaveContext& Context) const
	{
		const UTF8CHAR* Text = reinterpret_cast<const UTF8CHAR*>(Src.AsCString());
		Dst.AddRange(MemberIds[0], Ness::BuildLeafRange(Context.Scratch, Ness::ESizeType::S32, Text, static_cast<uint64>(Src.ByteLen())));
	}

	void Load(uLang::CUTF8String& Dst, Ness::FStructLoadView Src, Ness::ECustomLoadMethod Method) const
	{
		const auto Text = Ness::FMemberLoader(Src).GrabRange().AsLeaves().As<UTF8CHAR>();
		Dst = uLang::CUTF8String(uLang::CUTF8StringView(reinterpret_cast<const char*>(Text.begin()), static_cast<size_t>(Text.Num())));
	}

	static bool Diff(const uLang::CUTF8String& A, const uLang::CUTF8String& B, const Ness::FBindContext&) { return A != B; }
};

namespace Ness
{
template <> struct TTypename<FIoHash> { inline static constexpr std::string_view DeclName = "IoHash"; };
template <> struct TOccupancyOf<FIoHash> : FRequireAll {};
template <> struct TCustomBind<FIoHash> { using Type = FIoHashNessBinding; };

template <> struct TTypename<uLang::CUTF8String> { inline static constexpr std::string_view DeclName = "ULangString"; };
template <> struct TOccupancyOf<uLang::CUTF8String> : FRequireAll {};
template <> struct TCustomBind<uLang::CUTF8String> { using Type = FULangStringNessBinding; };
} // namespace Ness

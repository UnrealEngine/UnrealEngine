// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IO/IoHash.h"
#include "Misc/AssertionMacros.h"
#include "NessBind.h"
#include "NessBindCtti.h"
#include "NessBindUECore.h"
#include "NessBuild.h"
#include "NessLoadMember.h"
#include "NessSave.h"
#include "NessSpecify.h"

// Ness binding for FIoHash: one member, a range of the 20 bytes.
// Ness binds it by itself when a reflected struct has an FIoHash member.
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

namespace Ness
{
template <> struct TTypename<FIoHash> { inline static constexpr std::string_view DeclName = "IoHash"; };
template <> struct TOccupancyOf<FIoHash> : FRequireAll {};
template <> struct TCustomBind<FIoHash> { using Type = FIoHashNessBinding; };
} // namespace Ness

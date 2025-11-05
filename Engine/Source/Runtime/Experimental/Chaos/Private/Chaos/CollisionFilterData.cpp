// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/CollisionFilterData.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/Collision/CollisionFilter.h"

namespace Chaos::Filter
{
	constexpr uint8 NumFlagsBits = 21;
	constexpr uint8 NumCollisionChannelBits = 5;
	constexpr uint8 NumMaskFilterBits = 6;
	static_assert(NumFlagsBits + NumMaskFilterBits + NumCollisionChannelBits == 32);

	constexpr uint32 CollisionChannelBitsOffset = NumFlagsBits;
	constexpr uint32 MaskFilterBitsOffset = CollisionChannelBitsOffset + NumCollisionChannelBits;

	constexpr uint32 FilterFlagsMask = (1 << NumFlagsBits) - 1;
	constexpr uint32 CollisionChannelMask = ((1 << NumCollisionChannelBits) - 1) << CollisionChannelBitsOffset;
	constexpr uint32 MaskFilterMask = ((1 << NumMaskFilterBits) - 1) << MaskFilterBitsOffset;

	// Note: The full mask is currently limited to 32 bits during the transition period
	constexpr uint64 FullChannelMask = 0xFFFFFFFF;

	constexpr uint32 LegacyQueryFlagsMask = (uint32)(EFilterFlags::SimpleCollision | EFilterFlags::ComplexCollision);
	constexpr uint32 LegacySimFlagsMask = (uint32)(EFilterFlags::All) & ~LegacyQueryFlagsMask;

	uint32 GetFlags(uint32 Word3)
	{
		const uint32 FilterFlags = (Word3 & FilterFlagsMask);
		return FilterFlags;
	}

	void SetFlags(uint32& Word3, uint32 Flags)
	{
		const uint32 Word3Cleared = Word3 & ~FilterFlagsMask;
		Word3 = Word3Cleared | (Flags & FilterFlagsMask);
	}

	void SetFlags(EFilterFlags& CurrentFlags, const EFilterFlags InFilterFlags, bool bEnabled)
	{
		if (bEnabled)
		{
			EnumAddFlags(CurrentFlags, InFilterFlags);
		}
		else
		{
			EnumRemoveFlags(CurrentFlags, InFilterFlags);
		}
	}

	bool HasFlag(uint32 Word3, EFilterFlags InFlag)
	{
		const uint32 FilterFlags = GetFlags(Word3);
		return FilterFlags & static_cast<uint32>(InFlag);
	}

	uint8 GetCollisionChannelIndex(uint32 Word3)
	{
		const uint32 ChannelIndex = (Word3 & CollisionChannelMask) >> CollisionChannelBitsOffset;
		return (uint8)ChannelIndex;
	}

	uint64 GetCollisionChannelMask64(uint32 Word3)
	{
		return (uint64)1 << (uint64)GetCollisionChannelIndex(Word3);
	}

	void SetCollisionChannel(uint32& Word3, uint32 Value)
	{
		const uint32 Word3Cleared = Word3 & ~CollisionChannelMask;
		const uint32 NewCollisionChannelBits = CollisionChannelMask & (Value << CollisionChannelBitsOffset);
		Word3 = Word3Cleared | NewCollisionChannelBits;
	}

	uint8 GetMaskFilter(uint32 Word3)
	{
		return Word3 >> (32u - NumMaskFilterBits);
	}

	void SetMaskFilter(uint32& Word3, uint8 InMaskFilter)
	{
		// Mask the input to make sure there's no bit overflows
		constexpr uint32 InFilterMask = (1 << NumMaskFilterBits) - 1;
		const uint32 MaskFilter = uint32(InMaskFilter) & InFilterMask;

		static_assert(NumMaskFilterBits <= 8, "Only up to 8 extra filter bits are supported.");
		// Clear the old mask filter bits
		Word3 &= ~MaskFilterMask;
		// Set the new mask filter bits
		Word3 |= MaskFilter << MaskFilterBitsOffset;
	}

	FInstanceData::FInstanceData(const uint32 OwnerId, const uint32 ComponentId)
		: OwnerId(OwnerId)
		, ComponentId(ComponentId)
	{
	}

	bool FInstanceData::IsValid() const
	{
		return OwnerId != 0 || ComponentId != 0 || BodyIndex != 0;
	}

	uint32 FInstanceData::GetActorId() const
	{
		return GetOwnerId();
	}

	void FInstanceData::SetActorId(const uint32 InActorId)
	{
		SetOwnerId(InActorId);
	}

	uint32 FInstanceData::GetOwnerId() const
	{
		return OwnerId;
	}

	void FInstanceData::SetOwnerId(const uint32 InOwnerId)
	{
		OwnerId = InOwnerId;
	}

	uint32 FInstanceData::GetComponentId() const
	{
		return ComponentId;
	}

	void FInstanceData::SetComponentId(const uint32 InComponentId)
	{
		ComponentId = InComponentId;
	}

	FString FInstanceData::ToString() const
	{
		return FString::Format(TEXT("OwnerId(%d) ComponentId(%d)"), { GetOwnerId(), GetComponentId() });
	}

	bool FShapeFilterData::IsValid() const
	{
		return QueryBlockChannels != 0 || QueryOverlapChannels != 0 || SimBlockChannels != 0 || Word3 != 0 || SimWord3 != 0;
	}

	bool FShapeFilterData::IsSimValid() const
	{
		return SimBlockChannels != 0 || SimWord3 != 0;
	}

	EFilterFlags FShapeFilterData::GetFlags() const
	{
		return (EFilterFlags)Chaos::Filter::GetFlags(Word3);
	}

	void FShapeFilterData::SetFlags(EFilterFlags InFlags)
	{
		Chaos::Filter::SetFlags(Word3, (uint32)InFlags);
		Chaos::Filter::SetFlags(SimWord3, (uint32)InFlags);
	}

	bool FShapeFilterData::HasFlag(EFilterFlags InFlag) const
	{
		return Chaos::Filter::HasFlag(Word3, InFlag);
	}

	uint8 FShapeFilterData::GetMaskFilter() const
	{
		return Chaos::Filter::GetMaskFilter(Word3);
	}

	void FShapeFilterData::SetMaskFilter(uint8 MaskFilter)
	{
		Chaos::Filter::SetMaskFilter(Word3, MaskFilter);
		Chaos::Filter::SetMaskFilter(SimWord3, MaskFilter);
	}

	uint8 FShapeFilterData::GetCollisionChannelIndex() const
	{
		return Chaos::Filter::GetCollisionChannelIndex(Word3);
	}

	uint64 FShapeFilterData::GetCollisionChannelMask() const
	{
		return Chaos::Filter::GetCollisionChannelMask64(Word3);
	}

	bool FShapeFilterData::IsCollisionChannelSet(const uint32 ChannelIndex) const
	{
		if (ChannelIndex < 64)
		{
			const uint64 Mask = 1LLU << ChannelIndex;
			return GetCollisionChannelMask() & Mask;
		}
		return false;
	}

	uint64 FShapeFilterData::GetQueryBlockChannels() const
	{
		return QueryBlockChannels;
	}

	uint64 FShapeFilterData::GetQueryOverlapChannels() const
	{
		return QueryOverlapChannels;
	}

	uint64 FShapeFilterData::GetSimBlockChannels() const
	{
		return SimBlockChannels;
	}

	ENarrowFilterResult FShapeFilterData::NarrowFilter(const FShapeFilterData& OtherShape) const
	{
		const uint64 ChannelMask0 = GetCollisionChannelMask();
		const uint64 ChannelMask1 = OtherShape.GetCollisionChannelMask();
		const uint64 BlockMask0 = GetSimBlockChannels();
		const uint64 BlockMask1 = OtherShape.GetSimBlockChannels();

		const bool bBlocking = (ChannelMask0 & BlockMask1) && (ChannelMask1 & BlockMask0);
		return bBlocking ? ENarrowFilterResult::Block : ENarrowFilterResult::None;
	}

	FString FShapeFilterData::ToString() const
	{
		return FString::Format(TEXT("SimBlock(%x) QueryBlock(%x) QueryOverlap(%x) CollisionChannel(%x) MaskFilter(%x) Flags(%x)"), { GetSimBlockChannels(), GetQueryBlockChannels(), GetQueryOverlapChannels(), GetCollisionChannelIndex(), GetMaskFilter(), (uint8)GetFlags() });
	}

	uint32 FShapeFilterData::GetLegacyWord3() const
	{
		return Word3;
	}

	void FShapeUnionFilterData::Combine(const FShapeFilterData& ShapeFilter, bool bQueryEnabled, bool bSimEnabled)
	{
		if (bQueryEnabled)
		{
			QueryBlockChannels |= ShapeFilter.QueryBlockChannels;
			QueryOverlapChannels |= ShapeFilter.QueryOverlapChannels;
			QueryChannelMask |= (uint32)ShapeFilter.GetCollisionChannelMask();
		}
		if (bSimEnabled)
		{
			SimBlockChannels |= ShapeFilter.SimBlockChannels;
			SimChannelMask |= (uint32)ShapeFilter.GetCollisionChannelMask();
		}
	}

	EBroadFilterResult FShapeUnionFilterData::BroadFilter(const FShapeUnionFilterData& OtherFilter) const
	{
		const uint64 ChannelMask0 = SimChannelMask;
		const uint64 ChannelMask1 = OtherFilter.SimChannelMask;
		const uint64 BlockMask0 = SimBlockChannels;
		const uint64 BlockMask1 = OtherFilter.SimBlockChannels;

		const bool bCanCollide = (ChannelMask0 & BlockMask1) && (ChannelMask1 & BlockMask0);
		return bCanCollide ? EBroadFilterResult::Accept : EBroadFilterResult::Reject;
	}

	EBroadFilterResult FShapeUnionFilterData::BroadFilter(const FQueryFilterData& QueryFilter) const
	{
		if (QueryFilter.GetQueryType() == FQueryFilterData::EQueryType::Channel)
		{
			const uint64 QueryFilterChannelMask = QueryFilter.GetCollisionChannelMask();
			const uint64 CombinedMask = QueryBlockChannels | QueryOverlapChannels;
			const bool bIsHit = QueryFilterChannelMask & CombinedMask;
			return bIsHit ? EBroadFilterResult::Accept : EBroadFilterResult::Reject;
		}
		return EBroadFilterResult::Accept;
	}

	bool FQueryFilterData::IsValid() const
	{
		return Word0 != 0 || Word1 != 0 || Word2 != 0 || Word3 != 0;
	}

	FQueryFilterData::EQueryType FQueryFilterData::GetQueryType() const
	{
		return (Word0 & 0x1) != 0 ? EQueryType::Channel : EQueryType::ObjectType;
	}

	EFilterFlags FQueryFilterData::GetFlags() const
	{
		return (EFilterFlags)Chaos::Filter::GetFlags(Word3);
	}

	void FQueryFilterData::SetFlags(EFilterFlags InFlags)
	{
		Chaos::Filter::SetFlags(Word3, (uint32)InFlags);
	}

	bool FQueryFilterData::HasFlag(EFilterFlags InFlag) const
	{
		return Chaos::Filter::HasFlag(Word3, InFlag);
	}

	uint8 FQueryFilterData::GetIgnoreMask() const
	{
		return GetMaskFilter(Word3);
	}

	uint8 FQueryFilterData::GetCollisionChannelIndex() const
	{
		return Chaos::Filter::GetCollisionChannelIndex(Word3);
	}

	uint64 FQueryFilterData::GetCollisionChannelMask() const
	{
		return Chaos::Filter::GetCollisionChannelMask64(Word3);
	}

	bool FQueryFilterData::IsCollisionChannelSet(const uint32 ChannelIndex) const
	{
		if (ChannelIndex < 64)
		{
			const uint64 Mask = 1LLU << ChannelIndex;
			return GetCollisionChannelMask() & Mask;
		}
		return false;
	}

	uint64 FQueryFilterData::GetBlockChannels() const
	{
		return Word1;
	}

	uint64 FQueryFilterData::GetOverlapChannels() const
	{
		return Word2;
	}

	uint64 FQueryFilterData::GetObjectTypesToQueryMask() const
	{
		return Word1;
	}

	bool FQueryFilterData::IsMultiQuery() const
	{
		const uint32 MultiTrace = GetCollisionChannelIndex();
		return MultiTrace != 0;
	}

	ENarrowFilterResult FQueryFilterData::NarrowFilter(const FShapeFilterData& ShapeFilter) const
	{
		return NarrowFilter(ShapeFilter, false);
	}

	ENarrowFilterResult FQueryFilterData::NarrowFilter(const FShapeFilterData& ShapeFilter, bool bSimFilter) const
	{
		const FMaskFilter QuerierMaskFilter = GetIgnoreMask();
		const FMaskFilter ShapeMaskFilter = ShapeFilter.GetMaskFilter();

		// Check if the ignore masks say to skip
		if ((QuerierMaskFilter & ShapeMaskFilter) != 0)
		{
			return ENarrowFilterResult::None;
		}

		if (GetQueryType() == FQueryFilterData::EQueryType::ObjectType)
		{
			return ObjectTypeNarrowFilter(ShapeFilter);
		}
		else
		{
			return ChannelTypeNarrowFilter(ShapeFilter, bSimFilter);
		}
	}

	CHAOS_API FString FQueryFilterData::ToString() const
	{
		if (GetQueryType() == EQueryType::Channel)
		{
			return FString::Format(TEXT("Type(Channel) Block(%x) Overlap(%x) ChannelIndex(%x) IgnoreMask(%d) Flags(%x)"), { GetBlockChannels(), GetOverlapChannels(), GetCollisionChannelIndex(), GetIgnoreMask(), (uint8)GetFlags() });
		}
		else
		{
			return FString::Format(TEXT("Type(Object) IsMulti(%d) ObjectTypes(%x) IgnoreMask(%d) Flags(%x)"), { IsMultiQuery(), GetObjectTypesToQueryMask(), GetIgnoreMask(), (uint8)GetFlags() });
		}
	}

	void FQueryFilterData::SetMaskChannelAndFlags(const uint8 IgnoreMask, const uint8 ChannelIndex, const EFilterFlags FilterFlags)
	{
		Word3 = ((uint32)IgnoreMask << MaskFilterBitsOffset) | ((uint32)ChannelIndex << CollisionChannelBitsOffset) | (uint32)FilterFlags;
	}

	ENarrowFilterResult FQueryFilterData::ChannelTypeNarrowFilter(const FShapeFilterData& ShapeFilter, bool bSimBlock) const
	{
		const uint64 QueryChannelMask = GetCollisionChannelMask();
		const uint64 QueryBlockChannels = GetBlockChannels();
		const uint64 QueryOverlapChannels = GetOverlapChannels();

		const uint64 ShapeChannelMask = ShapeFilter.GetCollisionChannelMask();
		const uint64 ShapeBlockChannels = bSimBlock ? ShapeFilter.GetSimBlockChannels() : ShapeFilter.GetQueryBlockChannels();
		const uint64 ShapeOverlapChannels = ShapeFilter.GetQueryOverlapChannels();

		ENarrowFilterResult QuerierHitType = ENarrowFilterResult::None;
		ENarrowFilterResult ShapeHitType = ENarrowFilterResult::None;

		// Check query type vs. shape masks
		if ((QueryChannelMask & ShapeBlockChannels) != 0)
		{
			QuerierHitType = ENarrowFilterResult::Block;
		}
		else if ((QueryChannelMask & ShapeOverlapChannels) != 0)
		{
			QuerierHitType = ENarrowFilterResult::Overlap;
		}

		// Check shape type vs. query masks
		if ((ShapeChannelMask & QueryBlockChannels) != 0)
		{
			ShapeHitType = ENarrowFilterResult::Block;
		}
		else if ((ShapeChannelMask & QueryOverlapChannels) != 0)
		{
			ShapeHitType = ENarrowFilterResult::Overlap;
		}

		// Combine the results by taking the min
		return FMath::Min(QuerierHitType, ShapeHitType);
	}

	ENarrowFilterResult FQueryFilterData::ObjectTypeNarrowFilter(const FShapeFilterData& ShapeFilter) const
	{
		const uint64 QueryObjectTypesMask = GetObjectTypesToQueryMask();
		const uint64 ShapeChannelMask = ShapeFilter.GetCollisionChannelMask();
		// do I belong to one of objects of interest?
		if (ShapeChannelMask & QueryObjectTypesMask)
		{
			return ENarrowFilterResult::Block;
		}
		return ENarrowFilterResult::None;
	}

	FCombinedShapeFilterData::FCombinedShapeFilterData(const FShapeFilterData& InShapeFilter, const FInstanceData& InInstanceData)
		: ShapeFilterData(InShapeFilter)
		, InstanceData(InInstanceData)
	{
	}

	const FInstanceData& FCombinedShapeFilterData::GetInstanceData() const
	{
		return InstanceData;
	}

	void FCombinedShapeFilterData::SetInstanceData(const FInstanceData& InData)
	{
		InstanceData = InData;
	}

	const FShapeFilterData& FCombinedShapeFilterData::GetShapeFilterData() const
	{
		return ShapeFilterData;
	}

	void FCombinedShapeFilterData::SetShapeFilterData(const FShapeFilterData& InData)
	{
		ShapeFilterData = InData;
	}

	bool FCombinedShapeFilterData::IsValid() const
	{
		return ShapeFilterData.IsValid() || InstanceData.IsValid();
	}

	bool FCombinedShapeFilterData::IsSimValid() const
	{
		FCollisionFilterData SimFilter = FShapeFilterBuilder::GetLegacyShapeSimFilter(*this);
		return SimFilter.Word0 != 0 || SimFilter.Word1 != 0 || SimFilter.Word2 != 0 || SimFilter.Word3 != 0;
	}

	FShapeFilterBuilder::FShapeFilterBuilder(const FShapeFilterData& InFilterData)
		: ShapeFilterData(InFilterData)
	{
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetCollisionChannelIndex(const uint8 ChannelIndex)
	{
		SetCollisionChannel(ShapeFilterData.Word3, (uint32)ChannelIndex);
		ShapeFilterData.SimWord3 = ShapeFilterData.Word3;
		return *this;
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetBlockChannelMask(const uint64 BlockMask)
	{
		ShapeFilterData.SimBlockChannels = (uint32)BlockMask;
		ShapeFilterData.QueryBlockChannels = (uint32)BlockMask;
		return *this;
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetBlockChannelMasks(const uint64 SimBlockMask, const uint64 QueryBlockMask)
	{
		ShapeFilterData.SimBlockChannels = (uint32)SimBlockMask;
		ShapeFilterData.QueryBlockChannels = (uint32)QueryBlockMask;
		return *this;
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetOverlapChannelMask(const uint64 OverlapMask)
	{
		ShapeFilterData.QueryOverlapChannels = (uint32)OverlapMask;
		return *this;
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetMaskFilter(const uint8 InMaskFilter = 0)
	{
		ShapeFilterData.SetMaskFilter(InMaskFilter);
		ShapeFilterData.SimWord3 = ShapeFilterData.Word3;
		return *this;
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetFilterFlags(const EFilterFlags InFilterFlags)
	{
		ShapeFilterData.SetFlags(InFilterFlags);
		ShapeFilterData.SimWord3 = ShapeFilterData.Word3;
		return *this;
	}

	FShapeFilterBuilder& FShapeFilterBuilder::SetFilterFlags(const EFilterFlags InFilterFlags, bool bEnabled)
	{
		EFilterFlags NewFlags = ShapeFilterData.GetFlags();
		SetFlags(NewFlags, InFilterFlags, bEnabled);
		return SetFilterFlags(NewFlags);
	}

	FShapeFilterData FShapeFilterBuilder::Build() const
	{
		return ShapeFilterData;
	}

	FShapeFilterData FShapeFilterBuilder::BuildBlockAll(const EFilterFlags InFilterFlags)
	{
		FShapeFilterBuilder Builder;
		Builder.SetBlockChannelMask(FullChannelMask);
		Builder.SetFilterFlags(InFilterFlags);
		return Builder.Build();
	}

	FShapeFilterData FShapeFilterBuilder::BuildSimBlockAll(const EFilterFlags InFilterFlags)
	{
		FShapeFilterBuilder Builder;
		Builder.SetBlockChannelMasks(FullChannelMask, 0);
		Builder.SetFilterFlags(InFilterFlags);
		return Builder.Build();
	}

	FShapeFilterData FShapeFilterBuilder::BuildLegacyShapeFilter(const uint8 InChannelIndex, const uint32 InQueryOverlapChannels, const uint32 InQueryBlockChannels, const uint32 InSimBlockChannels, const uint8 InMaskFilter, const EFilterFlags InFilterFlags)
	{
		// (Mask Filter 6 bits) | (Channel Index 5 bits) | (Flags 21 bits)
		FShapeFilterData Result;
		Result.QueryBlockChannels = InQueryBlockChannels;
		Result.QueryOverlapChannels = InQueryOverlapChannels;
		Result.SimBlockChannels = InSimBlockChannels;
		Filter::SetFlags(Result.Word3, (uint32)InFilterFlags);
		Filter::SetCollisionChannel(Result.Word3, (uint32)InChannelIndex);
		Filter::SetMaskFilter(Result.Word3, InMaskFilter);
		Result.SimWord3 = Result.Word3;
		return Result;
	}

	FShapeFilterData FShapeFilterBuilder::BuildLegacyBlockAllSimShapeFilter(const uint8 InChannelIndex, const uint8 InMaskFilter, const EFilterFlags InFilterFlags)
	{
		return BuildLegacyShapeFilter(InChannelIndex, 0, 0, (uint32)-1, InMaskFilter, InFilterFlags);
	}

	FShapeFilterData FShapeFilterBuilder::BuildFromLegacyQueryFilter(const FCollisionFilterData& QueryFilter)
	{
		FShapeFilterData Result;
		Result.QueryBlockChannels = QueryFilter.Word1;
		Result.QueryOverlapChannels = QueryFilter.Word2;
		Result.Word3 = QueryFilter.Word3;
		Result.SimWord3 = QueryFilter.Word3;
		return Result;
	}

	FShapeFilterData FShapeFilterBuilder::BuildFromLegacySimFilter(const FCollisionFilterData& SimFilter)
	{
		FShapeFilterData Result;
		Result.SimBlockChannels = SimFilter.Word1;
		Result.Word3 = SimFilter.Word3;
		Result.SimWord3 = SimFilter.Word3;
		return Result;
	}

	FCombinedShapeFilterData FShapeFilterBuilder::BuildFromLegacyShapeFilter(const FCollisionFilterData& QueryFilterData, const FCollisionFilterData& SimFilterData)
	{
		// This is often called with logic like: (bComplex ? SimpleFilter : ComplexFilter, SimFilter).
		// In this case, the sim filter won't match because of the simple/complex flags.
		// Word3 should be separate apart from these flags though, so simply pretend we're setting a new query filter.
		// Do a basic ensure that the filter mask and collision channels are the same, if not this is a bug.
		if (QueryFilterData.Word3 != 0 && SimFilterData.Word3 != 0)
		{
			const uint32 SimFilterMask = SimFilterData.Word3 & MaskFilterMask;
			const uint32 SimCollisionChannel = SimFilterData.Word3 & CollisionChannelMask;
			const uint32 QueryFilterMask = QueryFilterData.Word3 & MaskFilterMask;
			const uint32 QueryCollisionChannel = QueryFilterData.Word3 & CollisionChannelMask;
			ensure(SimFilterMask == QueryFilterMask);
			ensure(SimCollisionChannel == QueryCollisionChannel);
		}
		const uint32 Word3 = GetWord3FromNewQueryFilter(QueryFilterData.Word3, SimFilterData.Word3);


		FCombinedShapeFilterData CombinedShapeFilterData;
		CombinedShapeFilterData.InstanceData.OwnerId = QueryFilterData.Word0;
		CombinedShapeFilterData.InstanceData.ComponentId = SimFilterData.Word2;
		CombinedShapeFilterData.InstanceData.BodyIndex = SimFilterData.Word0;

		CombinedShapeFilterData.ShapeFilterData.QueryBlockChannels = QueryFilterData.Word1;
		CombinedShapeFilterData.ShapeFilterData.QueryOverlapChannels = QueryFilterData.Word2;
		CombinedShapeFilterData.ShapeFilterData.Word3 = Word3;
		CombinedShapeFilterData.ShapeFilterData.SimBlockChannels = SimFilterData.Word1;
		CombinedShapeFilterData.ShapeFilterData.SimWord3 = Word3;

		return CombinedShapeFilterData;
	}

	void FShapeFilterBuilder::SetLegacyShapeQueryFilter(FCombinedShapeFilterData& CombinedShapeFilterData, const FCollisionFilterData& QueryFilterData)
	{
		FCollisionFilterData SimFilterData = GetLegacyShapeSimFilter(CombinedShapeFilterData);
		const uint32 Word3 = GetWord3FromNewQueryFilter(QueryFilterData.Word3, SimFilterData.Word3);
		BuildFromLegacyShapeFilter(QueryFilterData, SimFilterData, Word3, CombinedShapeFilterData);
	}

	void FShapeFilterBuilder::SetLegacyShapeSimFilter(FCombinedShapeFilterData& CombinedShapeFilterData, const FCollisionFilterData& SimFilterData)
	{
		const FCollisionFilterData QueryFilterData = GetLegacyShapeQueryFilter(CombinedShapeFilterData);
		const uint32 Word3 = GetWord3FromNewSimFilter(SimFilterData.Word3, QueryFilterData.Word3);
		BuildFromLegacyShapeFilter(QueryFilterData, SimFilterData, Word3, CombinedShapeFilterData);
	}

	void FShapeFilterBuilder::GetLegacyShapeFilter(const FCombinedShapeFilterData& CombinedShapeFilterData, FCollisionFilterData& OutQueryFilterData, FCollisionFilterData& OutSimFilterData)
	{
		// Grab whichever word3 is valid (temporary safeguard for legacy).
		const FShapeFilterData& ShapeFilterData = CombinedShapeFilterData.ShapeFilterData;
		const uint32 Word3 = ShapeFilterData.Word3 != 0 ? ShapeFilterData.Word3 : ShapeFilterData.SimWord3;
		// We expect the word3's to always be equal in the transition period before removal of SimWord3.
		ensure(ShapeFilterData.Word3 == ShapeFilterData.SimWord3);

		OutQueryFilterData.Word0 = CombinedShapeFilterData.InstanceData.OwnerId;
		OutSimFilterData.Word2 = CombinedShapeFilterData.InstanceData.ComponentId;
		OutSimFilterData.Word0 = CombinedShapeFilterData.InstanceData.BodyIndex;

		OutQueryFilterData.Word1 = CombinedShapeFilterData.ShapeFilterData.QueryBlockChannels;
		OutQueryFilterData.Word2 = CombinedShapeFilterData.ShapeFilterData.QueryOverlapChannels;
		OutQueryFilterData.Word3 = Word3;
		OutSimFilterData.Word1 = CombinedShapeFilterData.ShapeFilterData.SimBlockChannels;
		OutSimFilterData.Word3 = Word3;
	}

	FCollisionFilterData FShapeFilterBuilder::GetLegacyShapeQueryFilter(const FCombinedShapeFilterData& CombinedShapeFilterData)
	{
		FCollisionFilterData QueryFilter, SimFilter;
		GetLegacyShapeFilter(CombinedShapeFilterData, QueryFilter, SimFilter);
		return QueryFilter;
	}

	FCollisionFilterData FShapeFilterBuilder::GetLegacyShapeSimFilter(const FCombinedShapeFilterData& CombinedShapeFilterData)
	{
		FCollisionFilterData QueryFilter, SimFilter;
		GetLegacyShapeFilter(CombinedShapeFilterData, QueryFilter, SimFilter);
		return SimFilter;
	}

	uint32 FShapeFilterBuilder::GetWord3FromNewSimFilter(const uint32 SimWord3, const uint32 QueryWord3)
	{
		// If the sim's word3 isn't set, this is likely legacy setting an empty sim word or an ordering issue, so we just use the query word3.
		// Otherwise, the new word3 is the sim's word3 with a few bits stolen from the flag of the query word3 (simple/complex only affect queries currently).
		if (SimWord3 != 0)
		{
			const uint32 MaskFilter = SimWord3 & MaskFilterMask;
			const uint32 ChannelIndex = SimWord3 & CollisionChannelMask;
			const uint32 Flags = (SimWord3 & LegacySimFlagsMask) | (QueryWord3 & LegacyQueryFlagsMask);
			return MaskFilter | ChannelIndex | Flags;
		}
		return QueryWord3;
	}

	uint32 FShapeFilterBuilder::GetWord3FromNewQueryFilter(const uint32 QueryWord3, const uint32 SimWord3)
	{
		if (QueryWord3 != 0)
		{
			const uint32 MaskFilter = QueryWord3 & MaskFilterMask;
			const uint32 ChannelIndex = QueryWord3 & CollisionChannelMask;
			const uint32 Flags = (SimWord3 & LegacySimFlagsMask) | (QueryWord3 & LegacyQueryFlagsMask);
			return MaskFilter | ChannelIndex | Flags;
		}
		return SimWord3;
	}

	void FShapeFilterBuilder::BuildFromLegacyShapeFilter(const FCollisionFilterData& QueryFilterData, const FCollisionFilterData& SimFilterData, const uint32 Word3, FCombinedShapeFilterData& OutCombinedShapeFilterData)
	{
		OutCombinedShapeFilterData.InstanceData.OwnerId = QueryFilterData.Word0;
		OutCombinedShapeFilterData.InstanceData.ComponentId = SimFilterData.Word2;
		OutCombinedShapeFilterData.InstanceData.BodyIndex = SimFilterData.Word0;

		OutCombinedShapeFilterData.ShapeFilterData.QueryBlockChannels = QueryFilterData.Word1;
		OutCombinedShapeFilterData.ShapeFilterData.QueryOverlapChannels = QueryFilterData.Word2;
		OutCombinedShapeFilterData.ShapeFilterData.Word3 = Word3;
		OutCombinedShapeFilterData.ShapeFilterData.SimBlockChannels = SimFilterData.Word1;
		OutCombinedShapeFilterData.ShapeFilterData.SimWord3 = Word3;
	}

	FQueryFilterData FQueryFilterBuilder::CreateLegacyObjectTypeFilter(const uint32 ObjectTypesToQuery, const bool bMultiTrace, const uint8 IgnoreMask, const EFilterFlags FilterFlags)
	{
		const uint8 MultiTraceValue = bMultiTrace ? 0x1 : 0x0;
		FQueryFilterData Result;
		Result.Word0 = 0x0;
		Result.Word1 = ObjectTypesToQuery;
		Result.Word2 = 0;
		Result.SetMaskChannelAndFlags(IgnoreMask, MultiTraceValue, FilterFlags);
		return Result;
	}

	FQueryFilterData FQueryFilterBuilder::CreateLegacyTraceFilter(const uint8 ChannelIndex, const uint32 BlockChannelMask, const uint32 OverlapChannelMask, const uint8 IgnoreMask, const EFilterFlags FilterFlags)
	{
		FQueryFilterData Result;
		Result.Word0 = 0x1;
		Result.Word1 = BlockChannelMask;
		Result.Word2 = OverlapChannelMask;
		Result.SetMaskChannelAndFlags(IgnoreMask, ChannelIndex, FilterFlags);
		return Result;
	}

	FQueryFilterData FQueryFilterBuilder::BuildFromLegacyQueryFilter(const FCollisionFilterData& QueryFilterData)
	{
		FQueryFilterData Result;
		Result.Word0 = QueryFilterData.Word0;
		Result.Word1 = QueryFilterData.Word1;
		Result.Word2 = QueryFilterData.Word2;
		Result.Word3 = QueryFilterData.Word3;
		return Result;
	}

	FCollisionFilterData FQueryFilterBuilder::GetLegacyQueryFilter(const FQueryFilterData& QueryFilterData)
	{
		FCollisionFilterData Result;
		Result.Word0 = QueryFilterData.Word0;
		Result.Word1 = QueryFilterData.Word1;
		Result.Word2 = QueryFilterData.Word2;
		Result.Word3 = QueryFilterData.Word3;
		return Result;
	}

	FQueryObjectFilterBuilder::FQueryObjectFilterBuilder()
	{
		QueryFilterData.Word0 = 0;
	}

	FQueryObjectFilterBuilder::FQueryObjectFilterBuilder(const FQueryFilterData& InFilter)
		: QueryFilterData(InFilter)
	{
		QueryFilterData.Word0 = 0;
	}

	FQueryObjectFilterBuilder& FQueryObjectFilterBuilder::SetObjectTypes(uint64 ObjectTypes)
	{
		QueryFilterData.Word1 = (uint32)ObjectTypes;
		return *this;
	}

	FQueryObjectFilterBuilder& FQueryObjectFilterBuilder::SetMultiQuery(bool bMultiQuery)
	{
		const uint32 MultiQueryValue = bMultiQuery ? 0x1 : 0x0;
		SetCollisionChannel(QueryFilterData.Word3, MultiQueryValue);
		return *this;
	}

	FQueryObjectFilterBuilder& FQueryObjectFilterBuilder::SetMaskFilter(const uint8 InMaskFilter)
	{
		Filter::SetMaskFilter(QueryFilterData.Word3, InMaskFilter);
		return *this;
	}

	FQueryObjectFilterBuilder& FQueryObjectFilterBuilder::SetFilterFlags(const EFilterFlags InFilterFlags)
	{
		QueryFilterData.SetFlags(InFilterFlags);
		return *this;
	}

	FQueryObjectFilterBuilder& FQueryObjectFilterBuilder::SetFilterFlags(const EFilterFlags InFilterFlags, bool bEnabled)
	{
		EFilterFlags NewFlags = QueryFilterData.GetFlags();
		SetFlags(NewFlags, InFilterFlags, bEnabled);
		return SetFilterFlags(NewFlags);
	}

	FQueryFilterData FQueryObjectFilterBuilder::Build() const
	{
		return QueryFilterData;
	}

	FQueryFilterData FQueryObjectFilterBuilder::BuildBlockAll()
	{
		FQueryObjectFilterBuilder Builder;
		Builder.SetObjectTypes(FullChannelMask);
		return Builder.Build();
	}

	FQueryTraceFilterBuilder::FQueryTraceFilterBuilder()
	{
		QueryFilterData.Word0 = 1;
	}

	FQueryTraceFilterBuilder::FQueryTraceFilterBuilder(const FQueryFilterData& InFilter)
		: QueryFilterData(InFilter)
	{
		QueryFilterData.Word0 = 1;
	}

	FQueryTraceFilterBuilder& FQueryTraceFilterBuilder::SetCollisionChannelIndex(const uint8 CollisionChannelIndex)
	{
		SetCollisionChannel(QueryFilterData.Word3, (uint32)CollisionChannelIndex);
		return *this;
	}

	FQueryTraceFilterBuilder& FQueryTraceFilterBuilder::SetBlockChannelMask(const uint64 BlockChannelMask)
	{
		QueryFilterData.Word1 = (uint32)BlockChannelMask;
		return *this;
	}

	FQueryTraceFilterBuilder& FQueryTraceFilterBuilder::SetOverlapChannelMask(const uint64 OverlapChannelMask)
	{
		QueryFilterData.Word2 = (uint32)OverlapChannelMask;
		return *this;
	}

	FQueryTraceFilterBuilder& FQueryTraceFilterBuilder::SetMaskFilter(const uint8 InMaskFilter)
	{
		Filter::SetMaskFilter(QueryFilterData.Word3, InMaskFilter);
		return *this;
	}

	FQueryTraceFilterBuilder& FQueryTraceFilterBuilder::SetFilterFlags(const EFilterFlags InFilterFlags)
	{
		QueryFilterData.SetFlags(InFilterFlags);
		return *this;
	}

	FQueryTraceFilterBuilder& FQueryTraceFilterBuilder::SetFilterFlags(const EFilterFlags InFilterFlags, bool bEnabled)
	{
		EFilterFlags NewFlags = QueryFilterData.GetFlags();
		SetFlags(NewFlags, InFilterFlags, bEnabled);
		return SetFilterFlags(NewFlags);
	}

	FQueryFilterData FQueryTraceFilterBuilder::Build() const
	{
		return QueryFilterData;
	}

	FQueryFilterData FQueryTraceFilterBuilder::BuildOverlapAll(const EFilterFlags InFilterFlags)
	{
		Chaos::Filter::FQueryTraceFilterBuilder Builder;
		Builder.SetOverlapChannelMask(FullChannelMask);
		Builder.SetFilterFlags(InFilterFlags);
		return Builder.Build();
	}
} // namespace Chaos::Filter

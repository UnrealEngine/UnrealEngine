// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBindContainerHelper.h"

class FProperty;

namespace Ness::UE
{

template<uint32 ItemSize>
struct TTrivialOptionalBinding : IItemRangeBinding
{
	TTrivialOptionalBinding();

	virtual void ReadItems(FSaveRangeContext& Ctx) const override;
	virtual void MakeItems(FLoadRangeContext& Ctx) const override;
};

class FOptionalBindings
{
	TTrivialOptionalBinding<1> Trivial1;
	TTrivialOptionalBinding<2> Trivial2;
	TTrivialOptionalBinding<4> Trivial4;
	TTrivialOptionalBinding<8> Trivial8;
	TTrivialOptionalBinding<12> Trivial12;
	TTrivialOptionalBinding<16> Trivial16;
	TTrivialOptionalBinding<24> Trivial24;
	TTrivialOptionalBinding<32> Trivial32;

	// Cached bindings shared per value shape, released when the last bound property unbinds
	TMap<FParameterBinding, TUniquePtr<FRefCountedItemRangeBinding>>	Bindings;

	IItemRangeBinding* BindNew(FProperty* Inner, bool& bOutAllocated);

public:
	~FOptionalBindings();

	FRangeBinding Bind(FProperty* Inner, FMemberBinding Key);
	void Unbind(FRangeMemberBinding Member, FProperty* Inner);
};

} // namespace Ness::UE

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessDeclare.h"
#include "Containers/Map.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"

class FMulticastSparseDelegateProperty;

namespace UE::Ness
{

struct FRefCountedCustomBinding;

class FSparseDelegateBindings
{
	FStructDeclarationPtr Declaration;

	// Bind names are parametric over the owner, each binding lives and dies with its single owner
	TMap<FBindId, TUniquePtr<FRefCountedCustomBinding>> Bindings;

public:
	FSparseDelegateBindings();
	~FSparseDelegateBindings();

	FBindId Bind(FBindId Owner, FMulticastSparseDelegateProperty* Property);
	void Unbind(FBindId Id);
};

} // namespace UE::Ness

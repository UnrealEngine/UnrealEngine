// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBindContainerHelper.h"

class FMulticastSparseDelegateProperty;

namespace UE::Ness
{

class FSparseDelegateBindings
{
	FStructDeclarationPtr Declaration;

	// Bind names are parametric over the owner, each binding lives and dies with its single owner
	TMap<FBindId, FRefCountedCustomBinding*> Bindings;

public:
	FSparseDelegateBindings();
	~FSparseDelegateBindings();

	FBindId Bind(FBindId Owner, FMulticastSparseDelegateProperty* Property);
	void Unbind(FBindId Id);
};

} // namespace UE::Ness

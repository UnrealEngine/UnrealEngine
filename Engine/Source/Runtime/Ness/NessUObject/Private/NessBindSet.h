// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessTypes.h"
#include "Containers/Map.h"

namespace UE::Ness { enum class EPropertyKind : uint8; }
namespace UE::Ness { struct FBothStructId; }
namespace UE::Ness { struct FMemberBinding; }
namespace UE::Ness { struct FRefCountedCustomBinding; }

class FSetProperty;

namespace UE::Ness
{

class FSetBindings
{
	// Cached bindings shared per element shape, released when the last bound property unbinds
	TMap<FBindId, FRefCountedCustomBinding*>	Bindings;

	template<EPropertyKind ItemKind>
	FRefCountedCustomBinding* BindNew(FSetProperty* Property, FMemberBinding Elem, FBothStructId Both);

	FRefCountedCustomBinding* DeltaBindNew(FSetProperty* Property, FMemberBinding Elem, FBothStructId Both);

public:
	~FSetBindings();

	FBindId	Bind(FSetProperty* Property, FMemberBinding Elem);
	void	Unbind(FBindId Id, FSetProperty* Property);
};

} // namespace UE::Ness

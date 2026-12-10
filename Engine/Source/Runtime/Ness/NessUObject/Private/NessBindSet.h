// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessTypes.h"
#include "Containers/Map.h"
#include "Templates/UniquePtr.h"

class FSetProperty;

namespace Ness::UE
{

enum class EPropertyKind : uint8;
} // namespace Ness::UE
namespace Ness
{
struct FSplitStructId;
struct FMemberBinding;
} // namespace Ness
namespace Ness::UE
{
struct FRefCountedCustomBinding;

class FSetBindings
{
	// Cached bindings shared per element shape, released when the last bound property unbinds
	TMap<FBindId, TUniquePtr<FRefCountedCustomBinding>>	Bindings;

	template<EPropertyKind ItemKind>
	FRefCountedCustomBinding* BindNew(FSetProperty* Property, FMemberBinding Elem, FSplitStructId Both);

	FRefCountedCustomBinding* DeltaBindNew(FSetProperty* Property, FMemberBinding Elem, FSplitStructId Both);

public:
	~FSetBindings();

	FBindId	Bind(FSetProperty* Property, FMemberBinding Elem);
	void	Unbind(FBindId Id, FSetProperty* Property);
};

} // namespace Ness::UE

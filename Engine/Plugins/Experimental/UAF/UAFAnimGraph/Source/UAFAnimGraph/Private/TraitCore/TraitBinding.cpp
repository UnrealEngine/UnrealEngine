// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TraitCore/TraitBinding.h"

#include "TraitCore/ITraitInterface.h"

namespace UE::UAF
{
	FTraitInterfaceUID FTraitBinding::GetInterfaceUID() const
	{
		return InterfaceThisOffset != -1 ? GetInterfaceTyped<ITraitInterface>()->GetInterfaceUID() : FTraitInterfaceUID();
	}

	bool FTraitBinding::AsInterfaceImpl(FTraitInterfaceUID InterfaceUID, FTraitBinding& OutBinding) const
	{
		if (!IsValid())
		{
			return false;
		}

		if (const ITraitInterface* NewInterface = TraitImpl->GetTraitInterface(InterfaceUID))
		{
			const int32 NewInterfaceThisOffset = reinterpret_cast<const uint8*>(NewInterface) - reinterpret_cast<const uint8*>(TraitImpl);

			OutBinding = FTraitBinding(Stack, TraitImpl, TraitIndex, NewInterfaceThisOffset);
			return true;
		}

		return false;
	}

	bool FTraitBinding::HasInterfaceImpl(FTraitInterfaceUID InterfaceUID) const
	{
		if (!IsValid())
		{
			return false;
		}

		return TraitImpl->GetTraitInterface(InterfaceUID) != nullptr;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/ReferenceValueType.h"
#include "UObject/Object.h"

namespace UE
{
	// Returns the outermost object that the value was instanced with: starting at its outer, climbs while each object's archetype is
	// inside its outer's archetype (e.g. up to a prefab or placed instance). Returns NULL if the value is outered directly to a package.
	static const UObject* FindReferenceValueScope(const UObject* Value)
	{
		const UObject* Scope = Value->GetOuter();
		while (Scope)
		{
			const UObject* ScopeOuter = Scope->GetOuter();
			const UObject* ScopeArchetype = Scope->GetArchetype();
			const UObject* ScopeOuterArchetype = ScopeOuter ? ScopeOuter->GetArchetype() : nullptr;
			if (!ScopeArchetype || !ScopeOuterArchetype || !ScopeArchetype->IsInOuter(ScopeOuterArchetype))
			{
				break;
			}
			Scope = ScopeOuter;
		}
		return Scope && Scope->GetOuter() ? Scope : nullptr;
	}

	EReferenceValueType GetReferenceValueType(TNotNull<const UObject*> Holder, TNotNull<const UObject*> Value)
	{
		// A reference to the holder stays within its instancing scope.
		if (Value == Holder)
		{
			return EReferenceValueType::Internal;
		}

		// The holder exists within the referenced object's outer chain.
		if (Value->IsInOuter(Holder))
		{
			return EReferenceValueType::Owned;
		}

		// The holder exists within the referenced object's instancing scope.
		if (const UObject* ValueScope = FindReferenceValueScope(Value))
		{
			if (Holder == ValueScope || Holder->IsInOuter(ValueScope))
			{
				return EReferenceValueType::Internal;
			}
		}

		// The holder exists outside the referenced object's instancing scope.
		return EReferenceValueType::External;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraph/Scripting/SceneGraphScriptingVerseAccess.h"

#include "SceneGraph/Scripting/SceneGraphScriptingOverrides.h"
#include "UObject/OverridableManager.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

namespace UE::SceneGraphScripting
{
	/** The keyword FormatAccessSpecifier emits for a level, or null for a level added after this table was written. */
	static const TCHAR* GetVerseAccessLevelKeyword(const EVerseAccessLevel InLevel)
	{
		switch (InLevel)
		{
		case EVerseAccessLevel::Public: return TEXT("public");
		case EVerseAccessLevel::Internal: return TEXT("internal");
		case EVerseAccessLevel::Protected: return TEXT("protected");
		case EVerseAccessLevel::Private: return TEXT("private");
		case EVerseAccessLevel::Scoped: return TEXT("scoped");
		case EVerseAccessLevel::EpicInternal: return TEXT("epic_internal");
		default: return nullptr;
		}
	}

	/**
	 * The specifier text Verse sees, built the way the asset-reflection digest builds it
	 * (EntityFrameworkAssetTypes.cpp, FormatAccessSpecifier -- static there, so mirrored here): the level keyword in
	 * angle brackets, and for scoped the module paths sorted so the text is stable across runs.
	 */
	FSceneGraphVerseAccess DescribeVerseAccess(const FVerseAccessSpecifier& InSpec)
	{
		FSceneGraphVerseAccess Access;

		if (InSpec.GetAccess().IsSet() == false)
		{
			return Access;
		}

		const EVerseAccessLevel Level = InSpec.GetAccess().GetValue();

		Access.bSet = true;
		// Same keyword table as the digest, so the text matches what Verse compiles against by construction. The enum's
		// UMETA display names happen to be the same keywords; they are only the fallback for a level this table predates.
		const TCHAR* Keyword = GetVerseAccessLevelKeyword(Level);
		Access.Level = Keyword ? FString(Keyword) : StaticEnum<EVerseAccessLevel>()->GetDisplayNameTextByValue(static_cast<int64>(Level)).ToString();

		const TConstArrayView<FString> Scopes = InSpec.GetAccessScopes();
		Access.Scopes.Append(Scopes.GetData(), Scopes.Num());

		if (Level == EVerseAccessLevel::Scoped)
		{
			TArray<FString> SortedScopes = Access.Scopes;
			SortedScopes.Sort();
			Access.Specifier = SortedScopes.IsEmpty() ? FString() : FString::Printf(TEXT("<scoped{%s}>"), *FString::Join(SortedScopes, TEXT(",")));
		}
		else
		{
			Access.Specifier = FString::Printf(TEXT("<%s>"), *Access.Level);
		}

		return Access;
	}

	/**
	 * Declaration is answered the way VerseFieldsAPI.cpp answers it (WasSubobjectAddedHere): an override record that
	 * says Added, or no record at all, which is treated as declared here on purpose so a field nothing else claims is not locked.
	 */
	void DescribeFieldAccess(const UObject* InObject, FSceneGraphVerseAccess& OutAccess, bool& bOutDeclaredHere,
		FSceneGraphFieldAccessInfo& OutInfo)
	{
		OutAccess = FSceneGraphVerseAccess();
		bOutDeclaredHere = true;
		OutInfo = FSceneGraphFieldAccessInfo();

		const UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(InObject);
		if (Subobject == nullptr)
		{
			return;
		}

		OutAccess = DescribeVerseAccess(UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Subobject));

		if (FOverridableManager* Manager = FOverridableManager::TryGet())
		{
			if (const FOverriddenPropertySet* Overrides = Manager->GetOverriddenProperties(InObject))
			{
				bOutDeclaredHere = Overrides->WasAdded();
			}
		}

		if (!bOutDeclaredHere)
		{
			const FProperty* AccessProperty = InObject->GetClass()->FindPropertyByName(TEXT("VerseAccessibility"));
			const UObject* Archetype = InObject->GetArchetype();
			if (AccessProperty && IsValid(Archetype) && !Archetype->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				OutInfo.bHasInvalidLocalAccessOverride = !AccessProperty->Identical_InContainer(InObject, Archetype);
				if (const FOverriddenPropertySet* Overrides = GetUsableOverrides(InObject))
				{
					for (const FOverriddenPropertyNode& Node : Overrides->GetRootOverriddenPropertyNode().GetSubPropertyNodes())
					{
						// A whole-object replacement alone does not prove an access edit.
						if (Node.GetNodeID() == FOverriddenPropertyNodeID(AccessProperty) && Node.GetOperation() != EOverriddenPropertyOperation::None)
						{
							OutInfo.bHasInvalidLocalAccessOverride = true;
						}
					}
				}
			}
		}

		TSet<const UObject*> Seen;
		for (const UBaseVerseSubobject* Current = Subobject; IsValid(Current) && !Seen.Contains(Current);
			Current = Cast<UBaseVerseSubobject>(Current->GetArchetype()))
		{
			if (Current->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				break;
			}
			Seen.Add(Current);
			const FOverriddenPropertySet* Overrides = GetUsableOverrides(Current);
			if (!Overrides || Overrides->WasAdded())
			{
				OutInfo.bResolved = true;
				OutInfo.DeclaringObjectPath = Current->GetPathName();
				OutInfo.DeclaringOwnerPath = Current->GetOuter() ? Current->GetOuter()->GetPathName() : FString();
				const FVerseAccessSpecifier Spec = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Current);
				OutInfo.EffectiveReadAccess = DescribeVerseAccess(Spec.GetAccess().IsSet() ? Spec : FVerseAccessSpecifier(EVerseAccessLevel::Public));
				return;
			}
		}
	}
}

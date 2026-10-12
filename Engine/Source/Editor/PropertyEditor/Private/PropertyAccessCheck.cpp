// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyAccessCheck.h"

#include "EditConditionEvaluator.h"
#include "PropertyPermissionList.h"
#include "UObject/Object.h"
#include "UObject/UnrealType.h"

#if WITH_EDITOR
#include "HAL/IConsoleManager.h"

// Compatibility switch, not a security boundary - script can set it. Registered here so every
// editor-scripting entry point can share one opt-in; the gate functions below never read it.
static TAutoConsoleVariable<bool> CVarEnforceEditorPropertyAccess(
	TEXT("Editor.Scripting.EnforceEditorPropertyAccess"),
	false,
	TEXT("When true, editor scripting property access (the Python 'unreal' bindings, and future "
		"Blueprint / UKismetSystemLibrary editor-property access) also enforces the property editor's "
		"edit gates rather than only the property flags. Default false preserves the historical "
		"flags-only behavior. Entry points opt in individually, so this does not cover callers that "
		"always enforce (the AI toolset registry) or that never consult it."),
	ECVF_Default);
#endif // WITH_EDITOR

namespace UE::PropertyEditor
{
	namespace
	{
		/** Names the reason behind a denying property-flags result. */
		EPropertyAccessDenial DecodeFlagsDenial(EPropertyAccessResultFlags Access)
		{
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::ReadOnly))
			{
				return EPropertyAccessDenial::ReadOnly;
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::CannotEditTemplate))
			{
				return EPropertyAccessDenial::CannotEditTemplate;
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::CannotEditInstance))
			{
				return EPropertyAccessDenial::CannotEditInstance;
			}
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::AccessProtected))
			{
				return EPropertyAccessDenial::AccessProtected;
			}
			return EPropertyAccessDenial::UndecodedFlags;
		}
	}

	FPropertyAccessResult CheckCanSetProperty(const FCanSetPropertyContext& Context)
	{
		FPropertyAccessResult Result;
		const FProperty* Property = Context.Property;
		if (!Property)
		{
			return Result;
		}

		const bool bOwnerIsTemplate = Context.OwnerIsTemplateOverride.IsSet()
			? Context.OwnerIsTemplateOverride.GetValue()
			: (Context.OwnerObject && PropertyAccessUtil::IsObjectTemplate(Context.OwnerObject));

		if (!Context.bIgnorePropertyFlags)
		{
			const EPropertyAccessResultFlags Access =
				PropertyAccessUtil::CanSetPropertyValue(Property, Context.ReadOnlyFlags, bOwnerIsTemplate);
			Result.AccessFlags = Access;
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::PermissionDenied))
			{
				Result.Denial = DecodeFlagsDenial(Access);
				return Result;
			}
		}

#if WITH_EDITOR
		if (Context.OwnerObject && !Context.OwnerObject->CanEditChange(Property))
		{
			Result.Denial = EPropertyAccessDenial::CannotEditChange;
			return Result;
		}

		if (Context.OwnerStruct && Context.ContainerMemory)
		{
			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const bool bEditable = EditConditionEvaluator::IsPropertyEditable(
				Property, Context.OwnerStruct, Context.ContainerMemory);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			if (!bEditable)
			{
				Result.Denial = EPropertyAccessDenial::DisabledByEditCondition;
				Result.Detail = Property->GetMetaData(TEXT("EditCondition"));
				return Result;
			}
		}

		if (Context.OwnerStruct
			&& !FPropertyEditorPermissionList::Get().DoesPropertyPassFilter(Context.OwnerStruct, Property->GetFName()))
		{
			Result.Denial = EPropertyAccessDenial::PermissionListFiltered;
			return Result;
		}
#endif // WITH_EDITOR

		return Result;
	}

	FPropertyAccessResult CheckCanSetProperty(const UObject* OwnerObject, const FProperty* Property, uint64 ReadOnlyFlags)
	{
		FCanSetPropertyContext Context;
		Context.Property = Property;
		Context.OwnerObject = OwnerObject;
		Context.OwnerStruct = OwnerObject ? OwnerObject->GetClass() : nullptr;
		Context.ContainerMemory = OwnerObject;
		Context.ReadOnlyFlags = ReadOnlyFlags;
		return CheckCanSetProperty(Context);
	}

	FPropertyAccessResult CheckCanGetProperty(const UStruct* OwnerStruct, const FProperty* Property, const bool bIgnorePropertyFlags)
	{
		FPropertyAccessResult Result;
		if (!Property)
		{
			return Result;
		}

		if (!bIgnorePropertyFlags)
		{
			const EPropertyAccessResultFlags Access = PropertyAccessUtil::CanGetPropertyValue(Property);
			Result.AccessFlags = Access;
			if (EnumHasAnyFlags(Access, EPropertyAccessResultFlags::PermissionDenied))
			{
				Result.Denial = DecodeFlagsDenial(Access);
				return Result;
			}
		}

#if WITH_EDITOR
		if (OwnerStruct
			&& !FPropertyEditorPermissionList::Get().DoesPropertyPassFilter(OwnerStruct, Property->GetFName()))
		{
			Result.Denial = EPropertyAccessDenial::PermissionListFiltered;
			return Result;
		}
#endif // WITH_EDITOR

		return Result;
	}

	FPropertyAccessResult CheckCanGetProperty(const UObject* OwnerObject, const FProperty* Property)
	{
		return CheckCanGetProperty(OwnerObject ? OwnerObject->GetClass() : nullptr, Property);
	}

	bool ShouldEnforceEditorPropertyAccess()
	{
#if WITH_EDITOR
		return CVarEnforceEditorPropertyAccess.GetValueOnAnyThread();
#else
		return false;
#endif
	}
}

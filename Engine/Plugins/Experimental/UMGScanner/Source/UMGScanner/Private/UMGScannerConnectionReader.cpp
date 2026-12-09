// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGScannerConnectionReader.h"

#include "Components/Widget.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/ComponentDelegateBinding.h"
#include "Misc/PackageName.h"
#include "UMGScannerActionListBuilder.h"
#include "UMGScannerExtensions.h"
#include "UMGScannerRegistry.h"
#include "UObject/UnrealType.h"

namespace UE::UMGScanner
{
namespace
{
	/**
	 * Whether FunctionName is the event function the Blueprint compiler generated for a component's delegate bound in the designer.
	 * The generated class records each such binding, so this is an exact lookup, not a match on the function's name.
	 */
	bool IsDesignerBoundEvent(const UObject& Object, FName FunctionName)
	{
		for (const UClass* Class = Object.GetClass(); Class; Class = Class->GetSuperClass())
		{
			const UBlueprintGeneratedClass* BlueprintClass = Cast<UBlueprintGeneratedClass>(Class);
			if (!BlueprintClass)
			{
				continue;
			}
			for (const UDynamicBlueprintBinding* Binding : BlueprintClass->DynamicBindingObjects)
			{
				const UComponentDelegateBinding* ComponentBinding = Cast<UComponentDelegateBinding>(Binding);
				if (ComponentBinding
					&& ComponentBinding->ComponentDelegateBindings.ContainsByPredicate([FunctionName](const FBlueprintComponentDelegateBinding& Entry)
				{
					return Entry.FunctionNameToBind == FunctionName;
				}))
				{
					return true;
				}
			}
		}
		return false;
	}

	/** Widget's multicast delegate named DelegateName, or null when it has none. */
	const FMulticastScriptDelegate* FindMulticastDelegate(const UWidget& Widget, FName DelegateName)
	{
		const FMulticastDelegateProperty* DelegateProperty = FindFProperty<FMulticastDelegateProperty>(Widget.GetClass(), DelegateName);
		return DelegateProperty ? DelegateProperty->GetMulticastDelegate(DelegateProperty->ContainerPtrToValuePtr<void>(&Widget)) : nullptr;
	}

	/** The {Object, FunctionName} pairs bound to a dynamic multicast delegate, as handlers. */
	TArray<FUMGScannerHandlerInfo> ReadDelegateHandlers(const FMulticastScriptDelegate& Delegate)
	{
		TArray<FUMGScannerHandlerInfo> Handlers;
		for (const FBoundFunction& Listener : ReadDelegateListeners(Delegate))
		{
			Handlers.Add(MakeHandlerInfo(*Listener.Object, Listener.FunctionName));
		}
		return Handlers;
	}
}

TArray<FBoundFunction> ReadDelegateListeners(const FMulticastScriptDelegate& Delegate)
{
	TArray<FBoundFunction> Listeners;
	if (!Delegate.IsBound())
	{
		return Listeners;
	}

	// The delegate's function names are only public through ToString, which lists "ObjectPath.Function" per binding in the order a
	// broadcast runs them, and "<Unbound>" for a binding whose object is gone.
	TMap<FString, const UObject*> ObjectOfPath;
	for (const UObject* Object : Delegate.GetAllObjects())
	{
		ObjectOfPath.Add(Object->GetPathName(), Object);
	}
	TArray<FString> Bindings;
	Delegate.ToString<UObject>().LeftChop(1).RightChop(1).ParseIntoArray(Bindings, TEXT(", "));
	for (const FString& Binding : Bindings)
	{
		FString Path;
		FString FunctionName;
		if (Binding.Split(TEXT("."), &Path, &FunctionName, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			if (const UObject* const* Object = ObjectOfPath.Find(Path))
			{
				Listeners.Add({ *Object, FName(FunctionName) });
			}
		}
	}
	return Listeners;
}

TOptional<TArray<FBoundFunction>> ReadActionFunctions(const UWidget& Widget, const FName ActionName)
{
	const TOptional<FWidgetAction> Action = FindListedAction(Widget, ActionName);
	if (!Action)
	{
		return {};
	}
	TArray<FBoundFunction> Functions;
	// A common button's Blueprint override runs before the click broadcasts, so the named handler comes first.
	if (Action->HandlerObject)
	{
		Functions.Add({ Action->HandlerObject, Action->HandlerFunction });
	}
	if (const FMulticastScriptDelegate* Delegate = FindMulticastDelegate(Widget, Action->FiredDelegate))
	{
		Functions.Append(ReadDelegateListeners(*Delegate));
	}
	return Functions;
}

FUMGScannerHandlerInfo MakeHandlerInfo(const UObject& Object, const FName FunctionName)
{
	FUMGScannerHandlerInfo Handler;
	Handler.ObjectClass = FPackageName::GetShortName(Object.GetClass()->GetPathName());
	Handler.ObjectName = Object.GetFName();
	if (!FunctionName.IsNone() && !IsDesignerBoundEvent(Object, FunctionName))
	{
		Handler.FunctionName = FunctionName;
	}
	return Handler;
}

TArray<FUMGScannerHandlerInfo> ReadDelegateListeners(const UWidget& Widget, const FName DelegateName)
{
	const FMulticastScriptDelegate* Delegate = FindMulticastDelegate(Widget, DelegateName);
	return Delegate ? ReadDelegateHandlers(*Delegate) : TArray<FUMGScannerHandlerInfo>();
}

TArray<FUMGScannerConnection> ReadWidgetConnections(const UWidget& Widget, FScanContext& Context)
{
	TArray<FUMGScannerConnection> Connections;
	for (TFieldIterator<FMulticastDelegateProperty> It(Widget.GetClass()); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_BlueprintAssignable))
		{
			continue;
		}
		const FMulticastScriptDelegate* Delegate = It->GetMulticastDelegate(It->ContainerPtrToValuePtr<void>(&Widget));
		if (!Delegate)
		{
			continue;
		}
		for (const FUMGScannerHandlerInfo& Handler : ReadDelegateHandlers(*Delegate))
		{
			FUMGScannerConnection& Connection = Connections.AddDefaulted_GetRef();
			Connection.Kind = EUMGScannerConnectionKind::Delegate;
			Connection.Name = It->GetFName();
			Connection.Handler = Handler;
		}
	}

	TArray<FUMGScannerConnection> Added;
	Private::ForEachScanExtension([&Widget, &Context, &Added](const FScanExtension& Extension)
	{
		if (Extension.ReadConnections)
		{
			Extension.ReadConnections(Widget, Context, Added);
		}
	});

	// An event binding is the delegate binding that reports it: the same delegate bound to the same function, named by the mechanism that bound it.
	auto IsSameBinding = [](const FUMGScannerConnection& A, const FUMGScannerConnection& B)
	{
		return A.Name == B.Name && A.Handler.IsSet() && B.Handler.IsSet() && A.Handler->FunctionName.IsSet()
			&& A.Handler->FunctionName == B.Handler->FunctionName && A.Handler->ObjectName == B.Handler->ObjectName;
	};
	for (const FUMGScannerConnection& Event : Added)
	{
		if (Event.Kind == EUMGScannerConnectionKind::EventBinding)
		{
			Connections.RemoveAll([&Event, &IsSameBinding](const FUMGScannerConnection& Connection)
			{
				return Connection.Kind == EUMGScannerConnectionKind::Delegate && IsSameBinding(Connection, Event);
			});
		}
	}
	Connections.Append(MoveTemp(Added));
	return Connections;
}
}

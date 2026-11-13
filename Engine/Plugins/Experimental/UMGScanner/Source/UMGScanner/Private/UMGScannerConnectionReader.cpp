// Copyright Epic Games, Inc. All Rights Reserved.

#include "UMGScannerConnectionReader.h"

#include "Components/Widget.h"
#include "Containers/Set.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/ComponentDelegateBinding.h"
#include "Misc/PackageName.h"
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

	/** The {Object, FunctionName} pairs bound to a dynamic multicast delegate, read through its public API only. */
	TArray<FUMGScannerHandlerInfo> ReadDelegateHandlers(const FMulticastScriptDelegate& Delegate, FConnectionCache& Cache)
	{
		TArray<FUMGScannerHandlerInfo> Handlers;
		if (!Delegate.IsBound())
		{
			return Handlers;
		}

		// The delegate lists its bound objects but not their function names, so ask it which of each object's functions it holds.
		TSet<const UObject*> Visited;
		for (const UObject* Object : Delegate.GetAllObjects())
		{
			if (Visited.Contains(Object))
			{
				continue;
			}
			Visited.Add(Object);

			const UClass* Class = Object->GetClass();
			TArray<FName>* FunctionNames = Cache.Functions.Find(Class);
			if (!FunctionNames)
			{
				FunctionNames = &Cache.Functions.Add(Class);
				// An override and the function it overrides share a name, so the iterator yields it once per class that declares it.
				for (TFieldIterator<UFunction> It(Class); It; ++It)
				{
					FunctionNames->AddUnique(It->GetFName());
				}
			}

			for (const FName FunctionName : *FunctionNames)
			{
				if (Delegate.Contains(Object, FunctionName))
				{
					Handlers.Add(MakeHandlerInfo(*Object, FunctionName));
				}
			}
		}
		return Handlers;
	}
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

TArray<FUMGScannerHandlerInfo> ReadDelegateListeners(const UWidget& Widget, const FName DelegateName, FConnectionCache& Cache)
{
	const FMulticastDelegateProperty* DelegateProperty = DelegateName.IsNone()
		? nullptr
		: CastField<FMulticastDelegateProperty>(Widget.GetClass()->FindPropertyByName(DelegateName));
	const FMulticastScriptDelegate* Delegate = DelegateProperty
		? DelegateProperty->GetMulticastDelegate(DelegateProperty->ContainerPtrToValuePtr<void>(&Widget))
		: nullptr;
	return Delegate ? ReadDelegateHandlers(*Delegate, Cache) : TArray<FUMGScannerHandlerInfo>();
}

TArray<FUMGScannerConnection> ReadWidgetConnections(const UWidget& Widget, FScanContext& Context, FConnectionCache& Cache)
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
		for (const FUMGScannerHandlerInfo& Handler : ReadDelegateHandlers(*Delegate, Cache))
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

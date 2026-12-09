// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bindings/MVVMCompiledBindingLibrary.h"
#include "Blueprint/UserWidget.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Extensions/UserWidgetExtension.h"
#include "Modules/ModuleManager.h"
#include "Templates/ValueOrError.h"
#include "UMGScannerExtensions.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/UnrealType.h"
#include "View/MVVMView.h"
#include "View/MVVMViewClass.h"

namespace UE::UMGScanner::MVVM
{
namespace
{
	/** An MVVM event of a user widget, with the object its path ends on. */
	struct FEventConnection
	{
		const UObject* Target = nullptr;
		FUMGScannerConnection Connection;
	};

	/** Each user widget's events, read once per scan. */
	struct FMVVMScanState : FScanState
	{
		TMap<const UUserWidget*, TArray<FEventConnection>> EventsOfUserWidget;
	};

	/** The object and field that a compiled path ends on. */
	struct FFieldTarget
	{
		const UObject* Container = nullptr;
		FName Field;
	};

	/**
	 * Where the compiled path ends, when it is a plain property chain from the user widget: the field itself, or a field of
	 * the object that one of the user widget's properties holds (the widget variable). Nothing is evaluated. The library's
	 * own evaluation calls ProcessEvent for function hops, and exposes no hops, so the path is read as the names it prints.
	 * Only OnX (a delegate of the user widget) and WidgetVar.OnX resolve. A path whose first hop is not an object property of
	 * the user widget (a function, a view model), or a path of three hops or more, is skipped and its event is not reported.
	 */
	TOptional<FFieldTarget> ResolveFieldPath(
		const FMVVMCompiledBindingLibrary& Library,
		const UUserWidget& UserWidget,
		const FMVVMVCompiledFieldPath& Path)
	{
		if (!Path.IsValid())
		{
			return {};
		}

		const TValueOrError<FString, FString> PathString = Library.FieldPathToString(Path, false);
		if (!PathString.HasValue())
		{
			return {};
		}
		TArray<FString> Hops;
		PathString.GetValue().ParseIntoArray(Hops, TEXT("."));

		if (Hops.Num() == 1)
		{
			return FFieldTarget{ &UserWidget, FName(*Hops[0]) };
		}
		if (Hops.Num() != 2)
		{
			return {};
		}

		const UClass* Class = UserWidget.GetClass();
		const FName HopName(*Hops[0]);
		const FObjectPropertyBase* HopProperty = CastField<FObjectPropertyBase>(Class->FindPropertyByName(HopName));
		if (!HopProperty || Class->FindFunctionByName(HopName))
		{
			return {};
		}
		// The raw container read skips any property getter.
		return FFieldTarget{ HopProperty->GetObjectPropertyValue_InContainer(&UserWidget), FName(*Hops[1]) };
	}

	/**
	 * MVVM events of a user widget that are bound now, from its compiled view class, each with the object it targets.
	 * Field bindings are left out: one into a widget carries data to it, not something acting on it runs.
	 */
	const TArray<FEventConnection>& ReadUserWidgetEvents(const UUserWidget& UserWidget, FMVVMScanState& State)
	{
		if (const TArray<FEventConnection>* Found = State.EventsOfUserWidget.Find(&UserWidget))
		{
			return *Found;
		}

		TArray<FEventConnection> Result;
		for (const UUserWidgetExtension* Extension : UserWidget.GetExtensions(UMVVMView::StaticClass()))
		{
			const UMVVMView* View = Cast<UMVVMView>(Extension);
			const UMVVMViewClass* ViewClass = View ? View->GetViewClass() : nullptr;
			if (!ViewClass)
			{
				continue;
			}

			const FMVVMCompiledBindingLibrary& Library = ViewClass->GetBindingLibrary();
			if (!Library.IsLoaded())
			{
				continue;
			}

			for (const FMVVMViewClass_Event& Event : ViewClass->GetEvents())
			{
				// The path's last hop is the delegate; the handler is the generated function on the user widget, whose body is bytecode.
				const TOptional<FFieldTarget> Target = ResolveFieldPath(Library, UserWidget, Event.GetMulticastDelegatePath());
				if (!Target || !Target->Container)
				{
					continue;
				}

				// Listed only while the view has the function bound, as the core lists a delegate's current listeners.
				const FMulticastDelegateProperty* DelegateProperty =
					CastField<FMulticastDelegateProperty>(Target->Container->GetClass()->FindPropertyByName(Target->Field));
				const FMulticastScriptDelegate* Delegate = DelegateProperty
					? DelegateProperty->GetMulticastDelegate(DelegateProperty->ContainerPtrToValuePtr<void>(Target->Container))
					: nullptr;
				if (!Delegate || !Delegate->Contains(&UserWidget, Event.GetUserWidgetFunctionName()))
				{
					continue;
				}

				FEventConnection& Entry = Result.AddDefaulted_GetRef();
				Entry.Target = Target->Container;
				Entry.Connection.Kind = EUMGScannerConnectionKind::EventBinding;
				Entry.Connection.Name = Target->Field;
				Entry.Connection.Handler = MakeHandlerInfo(UserWidget, Event.GetUserWidgetFunctionName());
			}
		}
		return State.EventsOfUserWidget.Add(&UserWidget, MoveTemp(Result));
	}

	/** MVVM events that target Widget, from the compiled view class of its owning user widget (and of the widget itself if it is one). */
	void ReadEvents(const UWidget& Widget, FScanContext& Context, TArray<FUMGScannerConnection>& OutConnections)
	{
		TArray<const UUserWidget*, TInlineAllocator<2>> UserWidgets;
		if (const UUserWidget* Self = Cast<UUserWidget>(&Widget))
		{
			UserWidgets.Add(Self);
		}
		if (const UUserWidget* Outer = Widget.GetTypedOuter<UUserWidget>())
		{
			UserWidgets.AddUnique(Outer);
		}

		FMVVMScanState& State = Context.GetOrAdd<FMVVMScanState>();
		for (const UUserWidget* UserWidget : UserWidgets)
		{
			for (const FEventConnection& Entry : ReadUserWidgetEvents(*UserWidget, State))
			{
				if (Entry.Target == &Widget)
				{
					OutConnections.Add(Entry.Connection);
				}
			}
		}
	}
}
}

class FUMGScannerMVVMModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::UMGScanner::FScanExtension Events;
		Events.ReadConnections = &UE::UMGScanner::MVVM::ReadEvents;
		Handle = UE::UMGScanner::RegisterScanExtension(MoveTemp(Events));
	}

	virtual void ShutdownModule() override
	{
		UE::UMGScanner::UnregisterScannerExtension(Handle);
		Handle = UE::UMGScanner::FScannerExtensionHandle();
	}

private:
	UE::UMGScanner::FScannerExtensionHandle Handle;
};

IMPLEMENT_MODULE(FUMGScannerMVVMModule, UMGScannerMVVM);

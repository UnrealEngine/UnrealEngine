// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UMGScannerActionTypes.h"
#include "UMGScannerConnectionTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

#include <type_traits>

class UClass;
class UObject;
class UWidget;

/**
 * How a module tells UMGScanner what its widgets offer. The scanner walks the widget tree and knows only UMG's own structure
 * (panels, user widgets, named slots, IWidgetContainer); everything a widget offers comes from contributors and scan extensions.
 *
 * A widget contributor speaks for one widget class and its subclasses: the contributor of the most-derived registered class runs,
 * so the one on UWidget is the default for every widget no closer class claims. A scan extension runs on every widget, after its
 * contributor, for systems that cut across classes (input bindings, view models).
 *
 * Register from StartupModule and keep the handle. Unregister in ShutdownModule: the registry calls back into the registering
 * module's code. Game thread only.
 */
namespace UE::UMGScanner
{
	/**
	 * Lets other widgets name a keyed action: the address of the object that defines it, such as an input binding or the input action it
	 * runs. Only compared, never dereferenced.
	 */
	using FActionKey = const void*;

	/** One action a widget offers, as its contributor describes it. */
	struct FWidgetAction
	{
		/** The engine's name for it: the widget function or delegate the interaction runs, or an input binding's action name. */
		FName Name;

		/** For value entry, the widget's current value under the setter parameter's name (see MakeArgument). */
		TOptional<FInstancedPropertyBag> Argument;

		/** The name the game shows for the action, such as an input binding's display name. */
		TOptional<FText> Label;

		/** Key presses that run the action, each already marked available or not. */
		TArray<FUMGScannerActionTrigger> Triggers;

		/**
		 * Replaces the widget's availability, for an action that runs whether or not its widget can be reached
		 * (an input binding the input system processes). A merged widget press can still make the action available.
		 */
		TOptional<bool> bAvailable;

		/** The widget's dynamic multicast delegate that the action broadcasts. Its first listener is the action's handler. */
		FName FiredDelegate;

		/**
		 * The handler when FiredDelegate has none or no listener: an input binding's bound object,
		 * or the widget for a Blueprint override the action calls.
		 * HandlerFunction is None when the function can't be read, such as a native lambda's.
		 */
		const UObject* HandlerObject = nullptr;
		FName HandlerFunction;

		/** Native listeners that reflection can't name, so Handler doesn't show them. */
		bool bHasNativeListeners = false;

		/** Lets other widgets name this action (AddTriggerFor, SameAs). Alias is a second name for it, such as the input action of a binding. */
		FActionKey Key = nullptr;
		FActionKey Alias = nullptr;

		/**
		 * When the list has the keyed action SameAs, this action is that one: it folds into it as one more press of this widget (a button whose click
		 * runs its own input binding). Otherwise it stays as described.
		 */
		FActionKey SameAs = nullptr;
	};

	/** Base of the per-scan state an extension keeps in FScanContext. */
	struct FScanState
	{
		virtual ~FScanState() = default;
	};

	/** One GetActions call: its root, and the state extensions keep across its widgets. */
	class FScanContext
	{
	public:
		explicit FScanContext(const UWidget& InRoot)
			: Root(InRoot)
		{
		}

		const UWidget& GetRoot() const
		{
			return Root;
		}

		/**
		 * Widget's availability: its own visibility and enabled state, its ancestors', the active page of a switcher above it, and the states its
		 * contributor and the scan extensions report. Works for any widget, inside the scan or not.
		 */
		UMGSCANNER_API FUMGScannerActionAvailability ReadAvailability(const UWidget& Widget);

		/** The calling extension's state for this scan, created on first use. StateType derives from FScanState. */
		template <typename StateType>
		StateType& GetOrAdd()
		{
			// One key per type; only the module that defines StateType asks for it, so a static per module image is enough.
			// Not const: the linker may fold identical constants, which would give two types one key.
			static uint8 TypeKey = 0;
			TUniquePtr<FScanState>& State = States.FindOrAdd(&TypeKey);
			if (!State)
			{
				State = MakeUnique<StateType>();
			}
			return static_cast<StateType&>(*State);
		}

	private:
		const UWidget& Root;
		TMap<const void*, TUniquePtr<FScanState>> States;
	};

	/** What a contributor or an extension says about one widget during a scan. */
	class FWidgetScan
	{
	public:
		FWidgetScan(const UWidget& InWidget, FScanContext& InContext)
			: Widget(InWidget)
			, Context(InContext)
		{
		}

		const UWidget& GetWidget() const
		{
			return Widget;
		}

		FScanContext& GetContext() const
		{
			return Context;
		}

		/** FScanContext::ReadAvailability for this widget, read once. */
		const FUMGScannerActionAvailability& GetAvailability()
		{
			if (!Availability)
			{
				Availability = Context.ReadAvailability(Widget);
			}
			return *Availability;
		}

		void AddAction(FWidgetAction Action)
		{
			Actions.Add(MoveTemp(Action));
		}

		/**
		 * Pressing this widget runs the keyed action Key (or the action whose Alias it is), wherever its owner is in the list.
		 * With bIgnoreInsideOwner,
		 * a widget inside the owner is part of it rather than another trigger, as an icon showing the key on the button that owns the binding.
		 */
		void AddTriggerFor(const FActionKey Key, const bool bIgnoreInsideOwner)
		{
			TriggersFor.Add({ Key, bIgnoreInsideOwner });
		}

		/** The number of items a list holds, when some have no widget to list. */
		void SetItemCount(const int32 Count)
		{
			ItemCount = Count;
		}

		/** Replaces SWidget::SupportsKeyboardFocus, for a widget whose Slate widget doesn't say whether navigation reaches it. */
		void SetSupportsKeyboardFocus(const bool bSupportsFocus)
		{
			bSupportsKeyboardFocus = bSupportsFocus;
		}

		struct FTriggerFor
		{
			FActionKey Key = nullptr;
			bool bIgnoreInsideOwner = false;
		};

		/** What was said, read by the scanner after the contributor and the extensions ran. */
		TArray<FWidgetAction> Actions;
		TArray<FTriggerFor> TriggersFor;
		TOptional<int32> ItemCount;
		TOptional<bool> bSupportsKeyboardFocus;

	private:
		const UWidget& Widget;
		FScanContext& Context;
		TOptional<FUMGScannerActionAvailability> Availability;
	};

	/** Reads the engine states that bear on a widget's actions, such as a button's IsInteractionEnabled. */
	using FReadStatesFunction = TFunction<void(const UWidget& Widget, FScanContext& Context, TArray<FUMGScannerWidgetState>& OutStates)>;

	/** What one widget class and its subclasses offer. Every member is optional. */
	struct FWidgetContributor
	{
		/** Adds the widget's actions, item count or focus. Runs on every widget the scan visits, so it reads cheap accessors only. */
		TFunction<void(FWidgetScan& Scan)> Scan;

		FReadStatesFunction ReadStates;

		/** The text the widget itself shows, such as a text block's. Unbound for widgets that show no text of their own. */
		TFunction<FText(const UWidget& Widget)> ReadText;

		/** The widget is labelled by the texts under it, in tree order, as a button is. */
		bool bLabelledByTexts = false;

		/** The texts under the widget don't label its ancestors: the widget is labelled on its own, or its text is a value, as a rotator's is. */
		bool bExcludedFromParentLabel = false;
	};

	/** Something that applies to every widget, whatever its class, such as an input system's bindings. Every member is optional. */
	struct FScanExtension
	{
		/** Runs on every widget the scan visits, after the widget's contributor. */
		TFunction<void(FWidgetScan& Scan)> Scan;

		FReadStatesFunction ReadStates;

		/**
		 * Adds what is wired to a listed widget beyond its Blueprint-assignable delegates.
		 * An EventBinding connection replaces the Delegate connection
		 * of the same name and function.
		 */
		TFunction<void(const UWidget& Widget, FScanContext& Context, TArray<FUMGScannerConnection>& OutConnections)> ReadConnections;
	};

	/** Identifies a registered contributor or extension. */
	struct FScannerExtensionHandle
	{
		int32 Id = INDEX_NONE;

		bool IsValid() const
		{
			return Id != INDEX_NONE;
		}
	};

	/**
	 * Registers the contributor for WidgetClass and the subclasses no closer contributor claims.
	 * A class takes one contributor; a second registration is logged and refused.
	 */
	UE_INTERNAL UMGSCANNER_API FScannerExtensionHandle RegisterWidgetContributor(const UClass& WidgetClass, FWidgetContributor Contributor);

	/** Registers an extension that runs on every widget. Additive: extensions run in registration order. */
	UE_INTERNAL UMGSCANNER_API FScannerExtensionHandle RegisterScanExtension(FScanExtension Extension);

	/** Removes a contributor or an extension. No-op for an unset or already-removed handle. */
	UE_INTERNAL UMGSCANNER_API void UnregisterScannerExtension(FScannerExtensionHandle Handle);

	/**
	 * The widget that contains Widget: its panel, the list or dynamic entry box that holds it as an entry, or the user widget whose tree it roots.
	 * Null for a root. UWidget::GetParent stops at panels, so this is the parent chain the scanner uses for ancestors.
	 */
	UMGSCANNER_API const UWidget* GetParentWidget(const UWidget& Widget);

	/**
	 * Object's function as a handler.
	 * FunctionName is left unset for None and for the event function the Blueprint compiler generates for a designer-bound delegate.
	 */
	UMGSCANNER_API FUMGScannerHandlerInfo MakeHandlerInfo(const UObject& Object, FName FunctionName);

	namespace Private
	{
		/** MakeArgument's untyped half: copies Value as FunctionName's first parameter, if that parameter is a PropertyClass property. */
		UMGSCANNER_API TOptional<FInstancedPropertyBag> MakeArgument(
			const UClass& Class,
			FName FunctionName,
			const FFieldClass& PropertyClass,
			const void* Value);
	}

	/**
	 * A bag holding Value under the name and type of FunctionName's first parameter, for a value-entry action. Unset when Class has no such function
	 * or the parameter isn't of ValueType.
	 */
	template <typename ValueType>
	TOptional<FInstancedPropertyBag> MakeArgument(const UClass& Class, const FName FunctionName, const ValueType& Value)
	{
		const FFieldClass* PropertyClass = nullptr;
		if constexpr (std::is_same_v<ValueType, bool>)
		{
			PropertyClass = FBoolProperty::StaticClass();
		}
		else if constexpr (std::is_same_v<ValueType, int32>)
		{
			PropertyClass = FIntProperty::StaticClass();
		}
		else if constexpr (std::is_same_v<ValueType, float>)
		{
			PropertyClass = FFloatProperty::StaticClass();
		}
		else if constexpr (std::is_same_v<ValueType, double>)
		{
			PropertyClass = FDoubleProperty::StaticClass();
		}
		else if constexpr (std::is_same_v<ValueType, FName>)
		{
			PropertyClass = FNameProperty::StaticClass();
		}
		else if constexpr (std::is_same_v<ValueType, FString>)
		{
			PropertyClass = FStrProperty::StaticClass();
		}
		else if constexpr (std::is_same_v<ValueType, FText>)
		{
			PropertyClass = FTextProperty::StaticClass();
		}
		else
		{
			static_assert(sizeof(ValueType) == 0, "MakeArgument: add the property class for this value type.");
		}
		return Private::MakeArgument(Class, FunctionName, *PropertyClass, &Value);
	}
}

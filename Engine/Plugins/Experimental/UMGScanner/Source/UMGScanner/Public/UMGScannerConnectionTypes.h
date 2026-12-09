// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

#include "UMGScannerConnectionTypes.generated.h"

/** Which mechanism a connection uses. */
UENUM(BlueprintType)
enum class EUMGScannerConnectionKind : uint8
{
	/** An MVVM event: a delegate of the widget bound in the View Bindings panel to a generated function on the user widget. */
	EventBinding,
	/** A dynamic multicast delegate with listeners, or an input binding the widget registered. */
	Delegate,
};

/** Identifies a bound function, as a delegate records it: the bound object and the function's name. */
USTRUCT(BlueprintType)
struct FUMGScannerHandlerInfo
{
	GENERATED_BODY()

	/** The class of the bound object, as its path after the last '/', for example "WBP_Foo.WBP_Foo_C". */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FString ObjectClass;

	/** The object's GetFName(). */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FName ObjectName;

	/**
	 * Unset for native lambda bindings and input binding handlers, whose function can't be read, and for the event function
	 * the Blueprint compiler generates for a component's delegate bound in the designer.
	 * That function's generated name only repeats the component and the delegate, which are the widget and the connection's Name.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FName> FunctionName;
};

/** Something wired to a widget: an event or delegate and what it runs. */
USTRUCT(BlueprintType)
struct FUMGScannerConnection
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	EUMGScannerConnectionKind Kind = EUMGScannerConnectionKind::Delegate;

	/** The delegate, or the input binding's action name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FName Name;

	/** What the connection runs, as far as it can be read. Unset for an input binding without an object. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FUMGScannerHandlerInfo> Handler;
};

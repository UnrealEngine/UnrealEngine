// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/EnumAsByte.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealNames.h"
#include "Engine/EngineBaseTypes.h"
#include "Delegates/Delegate.h"
#include "Delegates/DelegateAccessHandler.h"
#include "Delegates/DelegateCombinations.h"
#include "UObject/ScriptDelegates.h"
#include "UObject/WeakObjectPtr.h"
#include "InputCoreTypes.h"
#include "Delegates/DelegateBase.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/MemoryOps.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"

#include "InputActionUnifiedDelegate.generated.h"

class UObject;

/** Base class for the different binding types. */
struct FInputBinding
{
	/** Whether the binding should consume the input or allow it to pass to another component */
	uint8 bConsumeInput:1;

	/** Whether the binding should execute while paused */
	uint8 bExecuteWhenPaused:1;

	FInputBinding()
		: bConsumeInput(true)
		, bExecuteWhenPaused(false)
	{}
};

/** Delegate signature for action events. */
DECLARE_DELEGATE( FInputActionHandlerSignature );
DECLARE_DELEGATE_OneParam( FInputActionHandlerWithKeySignature, FKey );
UDELEGATE()
DECLARE_DYNAMIC_DELEGATE_OneParam( FInputActionHandlerDynamicSignature, FKey, Key );

struct FInputActionUnifiedDelegate
{
	FInputActionUnifiedDelegate() : BoundDelegateType(EBoundDelegate::Unbound) {};
	FInputActionUnifiedDelegate(FInputActionHandlerSignature D) : FuncDelegate(MakeShared<FInputActionHandlerSignature>(MoveTemp(D))), BoundDelegateType(EBoundDelegate::Delegate) {};
	FInputActionUnifiedDelegate(FInputActionHandlerWithKeySignature D) : FuncDelegateWithKey(MakeShared<FInputActionHandlerWithKeySignature>(MoveTemp(D))), BoundDelegateType(EBoundDelegate::DelegateWithKey) {};
	FInputActionUnifiedDelegate(FInputActionHandlerDynamicSignature D) : FuncDynDelegate(MakeShared<FInputActionHandlerDynamicSignature>(MoveTemp(D))), BoundDelegateType(EBoundDelegate::DynamicDelegate) {};

	/** Returns if either the native or dynamic delegate is bound */
	inline bool IsBound() const
	{
		switch (BoundDelegateType)
		{
		case EBoundDelegate::Delegate:
			return FuncDelegate->IsBound();

		case EBoundDelegate::DelegateWithKey:
			return FuncDelegateWithKey->IsBound();

		case EBoundDelegate::DynamicDelegate:
			return FuncDynDelegate->IsBound();
		}

		return false;
	}

	/** Returns if either the native or dynamic delegate is bound to an object */
	inline bool IsBoundToObject(FDelegateUserObjectConst Object) const
	{
		switch (BoundDelegateType)
		{
		case EBoundDelegate::Delegate:
			return (FuncDelegate->IsBound() && FuncDelegate->IsBoundToObject(Object));

		case EBoundDelegate::DelegateWithKey:
			return (FuncDelegateWithKey->IsBound() && FuncDelegateWithKey->IsBoundToObject(Object));

		case EBoundDelegate::DynamicDelegate:
			return (FuncDynDelegate->IsBound() && FuncDynDelegate->IsBoundToObject(Object));
		}

		return false;
	}

	/** Returns the UObject bound to either the native or dynamic delegate (if either is a UFunction or UObject delegate) */
	inline const UObject* GetUObject() const
	{
		switch (BoundDelegateType)
		{
		case EBoundDelegate::Delegate:
			return FuncDelegate->GetUObject();

		case EBoundDelegate::DelegateWithKey:
			return FuncDelegateWithKey->GetUObject();

		case EBoundDelegate::DynamicDelegate:
			return FuncDynDelegate->GetUObject();
		}

		return nullptr;
	}

	/** Returns the object bound to either the native or dynamic delegate as a raw, untyped pointer. If you're looking for a bound UObject, prefer GetUObject(). */
	inline const void* GetObject() const
	{
		switch (BoundDelegateType)
		{
		case EBoundDelegate::Delegate:
			return FuncDelegate->GetObjectForTimerManager();

		case EBoundDelegate::DelegateWithKey:
			return FuncDelegateWithKey->GetObjectForTimerManager();

		case EBoundDelegate::DynamicDelegate:
			return FuncDynDelegate->GetUObject();
		}

		return nullptr;
	}

	/** Binds a native delegate and unbinds any bound dynamic delegate */
	template< class UserClass >
	inline void BindDelegate(UserClass* Object, typename FInputActionHandlerSignature::template TMethodPtr< UserClass > Func)
	{
		Unbind();
		BoundDelegateType = EBoundDelegate::Delegate;
		FuncDelegate = MakeShared<FInputActionHandlerSignature>(FInputActionHandlerSignature::CreateUObject(Object, Func));
	}

	template< class UserClass >
	inline void BindDelegate(UserClass* Object, typename FInputActionHandlerWithKeySignature::template TMethodPtr< UserClass > Func)
	{
		Unbind();
		BoundDelegateType = EBoundDelegate::DelegateWithKey;
		FuncDelegateWithKey = MakeShared<FInputActionHandlerWithKeySignature>(FInputActionHandlerWithKeySignature::CreateUObject(Object, Func));
	}

	template< class DelegateType, class UserClass, typename... VarTypes >
	inline void BindDelegate(UserClass* Object, typename DelegateType::template TMethodPtr< UserClass > Func, VarTypes... Vars)
	{
		Unbind();
		BoundDelegateType = EBoundDelegate::Delegate;
		FuncDelegate = MakeShared<FInputActionHandlerSignature>(FInputActionHandlerSignature::CreateUObject(Object, Func, Vars...));
	}

	/** Binds a dynamic delegate and unbinds any bound native delegate */
	inline void BindDelegate(UObject* Object, const FName FuncName)
	{
		Unbind();
		BoundDelegateType = EBoundDelegate::DynamicDelegate;
		FuncDynDelegate = MakeShared<FInputActionHandlerDynamicSignature>();
		FuncDynDelegate->BindUFunction(Object, FuncName);
	}

	/** Returns a reference to the native delegate and unbinds any bound dynamic delegate */
	FInputActionHandlerSignature& GetDelegateForManualSet()
	{
		Unbind();
		BoundDelegateType = EBoundDelegate::Delegate;
		FuncDelegate = MakeShared<FInputActionHandlerSignature>();
		return *FuncDelegate;
	}

	/** Returns a reference to the native delegate and unbinds any bound dynamic delegate */
	FInputActionHandlerWithKeySignature& GetDelegateWithKeyForManualSet()
	{
		Unbind();
		BoundDelegateType = EBoundDelegate::DelegateWithKey;
		FuncDelegateWithKey = MakeShared<FInputActionHandlerWithKeySignature>();
		return *FuncDelegateWithKey;
	}

	/** Unbinds any bound delegates */
	inline void Unbind()
	{
		switch(BoundDelegateType)
		{
		case EBoundDelegate::Delegate:
			FuncDelegate->Unbind();
			break;

		case EBoundDelegate::DelegateWithKey:
			FuncDelegateWithKey->Unbind();
			break;

		case EBoundDelegate::DynamicDelegate:
			FuncDynDelegate->Unbind();
			break;
		}
		BoundDelegateType = EBoundDelegate::Unbound;
	}

	/** Execute function for the action unified delegate. */
	inline void Execute(const FKey Key) const
	{
		switch(BoundDelegateType)
		{
		case EBoundDelegate::Delegate:
			if (FuncDelegate->IsBound())
			{
				FuncDelegate->Execute();
			}
			break;

		case EBoundDelegate::DelegateWithKey:
			if (FuncDelegateWithKey->IsBound())
			{
				FuncDelegateWithKey->Execute(Key);
			}
			break;

		case EBoundDelegate::DynamicDelegate:
			if (FuncDynDelegate->IsBound())
			{
				FuncDynDelegate->Execute(Key);
			}
			break;
		}
	}
private:
	/** Holds the delegate to call. */
	TSharedPtr<FInputActionHandlerSignature> FuncDelegate;
	/** Holds the delegate that wants to know the key to call. */
	TSharedPtr<FInputActionHandlerWithKeySignature> FuncDelegateWithKey;
	/** Holds the dynamic delegate to call. */
	TSharedPtr<FInputActionHandlerDynamicSignature> FuncDynDelegate;

	enum class EBoundDelegate : uint8
	{
		Unbound,
		Delegate,
		DelegateWithKey,
		DynamicDelegate
	};

	EBoundDelegate BoundDelegateType;
};

/** Binds a delegate to an action. */
struct FInputActionBinding : public FInputBinding
{
private:
	/** Whether the binding is part of a paired (both pressed and released events bound) action */
	uint8 bPaired:1;

public:
	/** Key event to bind it to, e.g. pressed, released, double click */
	TEnumAsByte<EInputEvent> KeyEvent;

private:
	/** Friendly name of action, e.g "jump" */
	FName ActionName;

	/** The handle for this binding action */
	int32 Handle;

public:
	/** The delegate bound to the action */
	FInputActionUnifiedDelegate ActionDelegate;

	FInputActionBinding()
		: FInputBinding()
		, bPaired(false)
		, KeyEvent(EInputEvent::IE_Pressed)
		, ActionName(NAME_None)
		, Handle(INDEX_NONE)
	{ }

	FInputActionBinding(const FName InActionName, const  EInputEvent InKeyEvent)
		: FInputBinding()
		, bPaired(false)
		, KeyEvent(InKeyEvent)
		, ActionName(InActionName)
		, Handle(INDEX_NONE)
	{ }

	FName GetActionName() const { return ActionName; }
	bool IsPaired() const { return bPaired; }
	int32 GetHandle() const { return Handle; }

	bool operator==(const FInputActionBinding& Rhs)
	{
		return (IsValid() && GetHandle() == Rhs.GetHandle());
	}

	/** Indicates GenerateNewHandle was called */
	bool IsValid() { return (Handle != INDEX_NONE); }

	void GenerateNewHandle();

	friend class UInputComponent;
};

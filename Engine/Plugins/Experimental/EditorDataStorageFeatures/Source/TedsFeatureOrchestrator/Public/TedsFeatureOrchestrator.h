// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "TSignal.h"
#include "TedsFeatureOrchestratorTabs.h"
#include "TedsFeatureOrchestratorSpaces.h"
#include "TedsFeatureOrchestratorMenus.h"
#include "Concepts/UObject.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include <type_traits>

#define UE_API TEDSFEATUREORCHESTRATOR_API

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

class IFeatureContext;

/** An entity that determines relevancy of a feature set and provides activation systems for them. */
class IFeatureFactory
{
public:
	virtual ~IFeatureFactory() = default;
	
	/** The user-facing name of this factory */
	virtual FText GetDisplayName() const = 0;
	
	/**
	 * Determine availability based on given context. Use signals provided by the context to make availability reactive.
	 */
	virtual bool IsAvailable(const IFeatureContext& Context) const = 0;
	
	/** Register features so that they can be summoned by users & spaces. Do not activate the features. */
	virtual void MakeAvailable(IFeatureContext& Context) const = 0;
	
	/** De-register features so that they are no longer accessible. */
	virtual void RemoveAvailability(IFeatureContext& Context) const = 0;
	
	
	/**
	 * Determine whether this feature set is particularly relevant to the current context.
	 * Implicitly gated behind `IsAvailable()`.
	 */
	virtual bool IsContextuallyRelevant(const IFeatureContext& Context) const { return false; }
	
	/** Turn on the appropriate features based on contextual relevancy. */
	virtual void ShowContextually(IFeatureContext& Context) const {}
	
	/** Hide features turned on from `ShowContextually`. */
	virtual void HideContextually(IFeatureContext& Context) const {}
};

template<typename Type>
struct TContextTraits
{
	static_assert(UE::CUObject<Type> || TIsIInterface<Type>::Value);

	static UClass* StaticKey()
	{
		if constexpr (TIsIInterface<Type>::Value)
		{
			return Type::UClassType::StaticClass();
		}
		else
		{
			return Type::StaticClass();
		}
	}
};

class IContextSignal
{
public:
	virtual ~IContextSignal() = default;
	virtual void OnContextChanged(const TArray<TObjectPtr<UObject>>& ContextObjects) = 0;
};

template<typename ContextType>
class TContextSignal
	: public Signals::TSignal<ContextType>
	, public IContextSignal
{
public:
	virtual void OnContextChanged(const TArray<TObjectPtr<UObject>>& ContextObjects) override
	{
		for (const TObjectPtr<UObject>& Object : ContextObjects)
		{
			if (ContextType* Target = Cast<ContextType>(Object))
			{
				if (this->Peek() != Target)
				{
					this->SetValue(MoveTemp(Target));
				}
				return;
			}
		}
		
		if (this->Peek() != nullptr)
		{
			this->SetValue(nullptr);
		}
	}
};

/** Holds the signals handed out by `IFeatureContext::GetContext<T>()`, keyed by the class of `T`. */
class IContextSignalRegistry
{
public:
	virtual ~IContextSignalRegistry() = default;

	/** @returns the signal registered for `TypeKey`, or nullptr if there is none. */
	virtual TSharedPtr<IContextSignal> FindContextSignal(UClass* TypeKey) const = 0;

	/** Register a signal for `TypeKey`. The registry seeds it with the current context and keeps it updated. */
	virtual void AddContextSignal(UClass* TypeKey, const TSharedRef<IContextSignal>& Signal) = 0;
};

/**
 * The context a feature factory is evaluated against.
 * Const access is what factories receive: it allows reading and subscribing to context, but not changing which objects are in it.
 */
class IFeatureContext
{
public:
	virtual ~IFeatureContext() = default;
	
	virtual ICoreProvider* GetStorage() const = 0;
	
	/** The row holding all context for this instance */
	virtual RowHandle GetContextRow() const = 0;
	
	/** The editing target for this instance */
	virtual RowHandle GetTargetRow() const = 0;
	
	/** Add a new object to the context */
	virtual void AddContextObject(UObject* InObject) = 0;
	
	/** Remove an object from the context. @returns true if the object was in the context and removed. */
	virtual bool RemoveContextObject(UObject* InObject) = 0;

	/** Make a tab available to the layout this instance hosts. Does not open it. */
	virtual void RegisterTab(FTabRegistration Registration) = 0;

	/** Remove a tab from the layout, closing it if it is open. */
	virtual void UnregisterTab(FName TabId) = 0;

	/**
	 * Open a registered tab, or bring it to the front if it is already open.
	 * The tab may not appear until the orchestrator next updates its layout.
	 */
	virtual void OpenTab(FName TabId) = 0;

	/** Close a tab if it is open, or cancel a pending request to open it. */
	virtual void CloseTab(FName TabId) = 0;

	/** @returns true if the tab is open, or will be opened when the orchestrator next updates its layout. */
	virtual bool IsTabOpen(FName TabId) const = 0;

	/**
	 * The scope row of this instance in the Editor Scope Tree, under the scope it was built in. Read what its host published
	 * for it with `GetStorage()->GetScopeData<T>(GetScopeRow())`.
	 */
	virtual RowHandle GetScopeRow() const = 0;

	/** Offer a Feature Space for the user to pick. @see FFeatureSpaceDefinition */
	virtual void RegisterFeatureSpace(FFeatureSpaceDefinition Definition) = 0;

	/**
	 * Withdraw a Feature Space. If it is the active one, its built-in or customization takes over if it has one, and the
	 * best space available otherwise.
	 */
	virtual void UnregisterFeatureSpace(FName SpaceId, EFeatureSpaceLocation Location = EFeatureSpaceLocation::BuiltIn) = 0;

	/**
	 * Add ToolMenus sections to one of the menus this instance presents: its menu bar, shown in the window of the document
	 * tab hosting it while it is the instance visible there, a toolbar its host draws, or a submenu of either.
	 * @see FMenuContribution
	 */
	virtual void RegisterMenuContribution(FMenuContribution Contribution) = 0;

	/** Withdraw a menu contribution. */
	virtual void UnregisterMenuContribution(FName ContributionId) = 0;

	template<typename ContextType>
	Signals::TSignal<ContextType>::FPtr GetContext() const
	{
		IContextSignalRegistry& Registry = GetSignalRegistry();
		UClass* TypeKey = TContextTraits<ContextType>::StaticKey();

		if (TSharedPtr<IContextSignal> Signal = Registry.FindContextSignal(TypeKey))
		{
			return StaticCastSharedPtr<TContextSignal<ContextType>>(Signal);
		}
		
		const TSharedRef<TContextSignal<ContextType>> Signal = MakeShared<TContextSignal<ContextType>>();
		Registry.AddContextSignal(TypeKey, Signal);
		return Signal;
	}
	
protected:
	/** The registry backing `GetContext<T>()`. It is owned outside of the context, so lazily adding signals doesn't modify the context itself. */
	virtual IContextSignalRegistry& GetSignalRegistry() const = 0;
};

/**
 * Make a factory available to every orchestrator opened from now on.
 * @returns the factory's row, or InvalidRowHandle if TEDS isn't set up yet. In that case the factory is added once it is.
 */
UE_API RowHandle RegisterFeatureFactory(const TSharedPtr<IFeatureFactory>& Factory);

/** Remove a factory added with `RegisterFeatureFactory`. Orchestrators that are already open keep using it until they close. */
UE_API void UnregisterFeatureFactory(const TSharedPtr<IFeatureFactory>& Factory);

}

#undef UE_API